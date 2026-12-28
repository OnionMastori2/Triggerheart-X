/* ta.c - PowerVR TA parameter stream parser (README §5.5).
 *
 * Input: 32-byte blocks as written to the TA FIFO. Parameters are 32 or 64 bytes;
 * a 64-byte one arrives as two blocks. Parameter control word (word 0):
 *   31-29 para type: 0 end of list, 1 user tile clip, 2 object list set,
 *         4 polygon/modifier global, 5 sprite global, 7 vertex
 *   28    end of strip (vertex)
 *   26-24 list type: 0 opaque, 1 opaque modvol, 2 translucent, 3 trans modvol, 4 punch-through
 *   7 shadow, 6 volume (two volumes), 5-4 colour type (0 packed, 1 float,
 *   2 intensity, 3 intensity with the previous face colour), 3 texture, 2 offset,
 *   1 Gouraud, 0 16-bit UV
 */
#if !defined(_XBOX)
#include <stdio.h>
#include <stdlib.h>
#endif
#include <string.h>
#include "ta.h"
#include <xmmintrin.h>            /* arithmetic by intrinsics: see runtime/sh4rt.h */

void sh4_holly_event(int bit);           /* runtime: raise a Holly interrupt event */

static TaFrame s_frame;

static int s_list = -1;                  /* current list type, -1 = none open */
static uint32_t s_pcw, s_isp, s_tsp, s_tcw;
static int s_vtype = -1;                 /* vertex parameter type for the current global */
static int s_sprite;
static float s_face[4] = { 1, 1, 1, 1 }, s_faceoff[4];   /* intensity colours (A R G B) */
static int s_face_new = 1;               /* changed since ta_shade last looked */
static uint32_t s_sprite_base, s_sprite_off;
static int s_strip = -1;                 /* index of the open strip, -1 = none */
static uint32_t s_pend[16];              /* first half of a 64-byte parameter */
static int s_pending;                    /* 0, or 1 when waiting for the second half */

static float f32(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }
static uint32_t uv16(uint32_t bits16) { return bits16 << 16; }       /* the top half of a float */

/* times 255, rounded, as a byte */
static uint32_t byte255(__m128 x)
{
    int i = _mm_cvttss_si32(_mm_add_ss(x, _mm_set_ss(0.5f)));
    if ((unsigned)i <= 255u) return (uint32_t)i;
    if (i == (int)0x80000000) return _mm_comigt_ss(x, _mm_setzero_ps()) ? 255u : 0u;      /* huge, or not a number */
    return i < 0 ? 0u : 255u;
}
static uint32_t byte1(float x) { return byte255(_mm_mul_ss(_mm_load_ss(&x), _mm_set_ss(255.0f))); }
static uint32_t argbf(float a, float r, float g, float b)
{
    return (byte1(a) << 24) | (byte1(r) << 16) | (byte1(g) << 8) | byte1(b);
}
static uint32_t intensity(const float *face, float i)
{
    __m128 k = _mm_mul_ss(_mm_load_ss(&i), _mm_set_ss(255.0f));
    return (byte1(face[0]) << 24) | (byte255(_mm_mul_ss(_mm_load_ss(&face[1]), k)) << 16) |
           (byte255(_mm_mul_ss(_mm_load_ss(&face[2]), k)) << 8) | byte255(_mm_mul_ss(_mm_load_ss(&face[3]), k));
}

void ta_frame_reset(void)
{
    s_frame.nverts = s_frame.nstrips = s_frame.nmodtri = 0;
    s_frame.blocks = s_frame.globals = s_frame.vertices = s_frame.dropped = s_frame.unsupported = s_frame.lists_ended = 0;
    memset(s_frame.strips_per_list, 0, sizeof s_frame.strips_per_list);
    s_list = -1; s_strip = -1; s_pending = 0; s_vtype = -1;
}

const TaFrame *ta_frame(void) { return &s_frame; }

/* ---- scenes -------------------------------------------------------------------
 * KAMUI2 alternates between two parameter buffers: it sends scene n (TA_LIST_INIT, then
 * the lists) while the hardware draws scene n-1, and its vblank handler issues
 * STARTRENDER. Here only the newest scene is kept, and it is drawn at the STARTRENDER
 * after it, a frame earlier than on the Dreamcast. When a frame is late, a render comes
 * with no new scene, or with one only partly sent, and two scenes follow before the next
 * render. So:
 *   - the first data after TA_LIST_INIT starts the frame afresh (an undrawn scene is
 *     dropped, never added to);
 *   - a render draws only a complete scene; otherwise the picture on screen stays. */
extern uint32_t g_pvrregs[];
static int s_new_scene;
unsigned long g_scenes_dropped, g_renders_skipped;

void ta_list_init(void) { s_new_scene = 1; }

int faintear_frame(void);               /* sdk/faintear.c: keeps her voice going */

int ta_scene_ready(void)
{
    uint32_t alloc = g_pvrregs[0x140 / 4];            /* TA_ALLOC_CTRL: object size per list, 0 = list not used */
    unsigned lists = 0, i;
    faintear_frame();
    for (i = 0; i < TA_LISTS; i++) if ((alloc >> (4 * i)) & 3) lists++;
    if (s_frame.blocks && !s_pending && s_frame.lists_ended >= lists) return 1;
    g_renders_skipped++;
    return 0;
}

/* vertex parameter type for the current global parameter (PowerVR "vertex
 * parameter types" 0-17), or -1 if unsupported */
static int vertex_type(uint32_t pcw, int list, int sprite)
{
    int tex = (pcw >> 3) & 1, col = (pcw >> 4) & 3, uv = pcw & 1, vol = (pcw >> 6) & 1;
    if (list == TA_OPAQUE_MOD || list == TA_TRANS_MOD) return 17;
    if (sprite) return tex ? 16 : 15;
    if (vol) return -1;                                   /* two-volume (types 9-14): not used so far */
    if (!tex) return col == 0 ? 0 : col == 1 ? 1 : 2;
    if (col == 0) return uv ? 4 : 3;
    if (col == 1) return uv ? 6 : 5;
    return uv ? 8 : 7;
}
static int vertex_size(int t) { return (t == 5 || t == 6 || t >= 11) ? 64 : 32; }

/* The offset-colour bit only counts on textured polygons: an untextured one with it set
 * (the player's ship) still has the short 32-byte form. */
static int global_size(uint32_t pcw)
{
    int col = (pcw >> 4) & 3, off = ((pcw >> 2) & 1) && ((pcw >> 3) & 1), vol = (pcw >> 6) & 1;
    if (((pcw >> 29) & 7) == 5) return 32;                /* sprite */
    if (vol) return col == 2 ? 64 : 32;
    return (col == 2 && off) ? 64 : 32;
}

static void open_strip(void)
{
    TaStrip *st;
    if (s_frame.nstrips >= TA_MAX_STRIPS) { s_strip = -1; return; }
    st = &s_frame.strips[s_frame.nstrips];
    st->pcw = s_pcw; st->isp = s_isp; st->tsp = s_tsp; st->tcw = s_tcw;
    st->list = s_list; st->first = s_frame.nverts; st->count = 0; st->sprite = 0; st->gid = s_frame.globals;
    s_strip = s_frame.nstrips++;
    s_frame.strips_per_list[s_list]++;
}

/* The numbers as their bits: copied as floats they would go through the FPU for nothing. */
static void add_vertex(uint32_t x, uint32_t y, uint32_t z, uint32_t u, uint32_t v, uint32_t base, uint32_t off)
{
    uint32_t *tv;
    if (s_strip < 0) open_strip();
    if (s_strip < 0 || s_frame.nverts >= TA_MAX_VERTS) { s_frame.dropped++; return; }
    tv = (uint32_t *)&s_frame.verts[s_frame.nverts++];
    tv[0] = x; tv[1] = y; tv[2] = z; tv[4] = base; tv[5] = off; tv[6] = u; tv[7] = v;
    s_frame.strips[s_strip].count++;
}

static void global_param(const uint32_t *w)
{
    s_pcw = w[0]; s_isp = w[1]; s_tsp = w[2]; s_tcw = w[3];
    s_sprite = ((w[0] >> 29) & 7) == 5;
    if (s_list < 0) s_list = (w[0] >> 24) & 7;           /* the first global of a list sets its type */
    if (s_list >= TA_LISTS) s_list = TA_OPAQUE;
    s_vtype = vertex_type(w[0], s_list, s_sprite);
    if (s_sprite) { s_sprite_base = w[4]; s_sprite_off = w[5]; }
    else if (((w[0] >> 4) & 3) == 2) {                    /* intensity: face colour (and offset) */
        s_face_new = 1;
        if (global_size(w[0]) == 64) {                    /* type 2: words 4-7 other fields, face 8-11, offset 12-15 */
            s_face[0] = f32(w[8]); s_face[1] = f32(w[9]); s_face[2] = f32(w[10]); s_face[3] = f32(w[11]);
            s_faceoff[0] = f32(w[12]); s_faceoff[1] = f32(w[13]); s_faceoff[2] = f32(w[14]); s_faceoff[3] = f32(w[15]);
        } else {                                          /* type 1: face colour in words 4-7 */
            s_face[0] = f32(w[4]); s_face[1] = f32(w[5]); s_face[2] = f32(w[6]); s_face[3] = f32(w[7]);
        }
    }
    s_strip = -1;
    s_frame.globals++;
}

/* intensity(), remembering the last answer: most vertices repeat the one before. */
typedef struct { uint32_t in, face[4], out; int ok; } Memo;
static Memo s_memo[2];
static uint32_t shade1(const float *face, uint32_t w, Memo *m)
{
    if (!m->ok || m->in != w || memcmp(m->face, face, 16)) { m->ok = 1; m->in = w; memcpy(m->face, face, 16); m->out = intensity(face, f32(w)); }
    return m->out;
}
static uint32_t plusminus(uint32_t a, uint32_t c, uint32_t b)          /* a + c - b */
{
    float r;
    if (b == a) return c;
    if (b == c) return a;
    r = f32(a);
    { float fc = f32(c), fb = f32(b); _mm_store_ss(&r, _mm_sub_ss(_mm_add_ss(_mm_load_ss(&r), _mm_load_ss(&fc)), _mm_load_ss(&fb))); }
    memcpy(&a, &r, 4);
    return a;
}
static void vertex_param(const uint32_t *w)
{
    int t = s_vtype, eos = (w[0] >> 28) & 1;
    uint32_t x = w[1], y = w[2], z = w[3];
    s_frame.vertices++;
    switch (t) {
    case 0: add_vertex(x, y, z, 0, 0, w[6], 0); break;
    case 1: add_vertex(x, y, z, 0, 0, argbf(f32(w[4]), f32(w[5]), f32(w[6]), f32(w[7])), 0); break;
    case 2: add_vertex(x, y, z, 0, 0, w[6], 0); goto shade;
    case 3: add_vertex(x, y, z, w[4], w[5], w[6], w[7]); break;
    case 4: add_vertex(x, y, z, uv16(w[4] >> 16), uv16(w[4] & 0xFFFF), w[6], w[7]); break;
    case 5: add_vertex(x, y, z, w[4], w[5],
                       argbf(f32(w[8]), f32(w[9]), f32(w[10]), f32(w[11])),
                       argbf(f32(w[12]), f32(w[13]), f32(w[14]), f32(w[15]))); break;
    case 6: add_vertex(x, y, z, uv16(w[4] >> 16), uv16(w[4] & 0xFFFF),
                       argbf(f32(w[8]), f32(w[9]), f32(w[10]), f32(w[11])),
                       argbf(f32(w[12]), f32(w[13]), f32(w[14]), f32(w[15]))); break;
    case 7: add_vertex(x, y, z, w[4], w[5], w[6], 0); goto shade2;
    case 8: add_vertex(x, y, z, uv16(w[4] >> 16), uv16(w[4] & 0xFFFF), w[6], 0);
    shade2:                                               /* the offset intensity is a number of its own */
        if (s_frame.nverts) {
            TaVertex *tv = &s_frame.verts[s_frame.nverts - 1];
            tv->base = shade1(s_face, w[6], &s_memo[0]); tv->offset = shade1(s_faceoff, w[7], &s_memo[1]);
        }
        break;
    shade:
        if (s_frame.nverts) { TaVertex *tv = &s_frame.verts[s_frame.nverts - 1]; tv->base = shade1(s_face, w[6], &s_memo[0]); }
        break;
    case 15: case 16: {                                   /* sprite: quad A B C D, D's z from the plane */
        uint32_t au = 0, av = 0, bu = 0, bv = 0, cu = 0, cv = 0, du, dv, dz;
        if (t == 16) { au = uv16(w[13] >> 16); av = uv16(w[13] & 0xFFFF); bu = uv16(w[14] >> 16); bv = uv16(w[14] & 0xFFFF);
                       cu = uv16(w[15] >> 16); cv = uv16(w[15] & 0xFFFF); }
        du = plusminus(au, cu, bu); dv = plusminus(av, cv, bv); dz = plusminus(w[3], w[9], w[6]);
        s_strip = -1; open_strip();
        if (s_strip >= 0) s_frame.strips[s_strip].sprite = 1;
        add_vertex(w[1], w[2], w[3], au, av, s_sprite_base, s_sprite_off);
        add_vertex(w[4], w[5], w[6], bu, bv, s_sprite_base, s_sprite_off);
        add_vertex(w[10], w[11], dz, du, dv, s_sprite_base, s_sprite_off);
        add_vertex(w[7], w[8], w[9], cu, cv, s_sprite_base, s_sprite_off);
        s_strip = -1;
        return;
    }
    case 17:                                              /* modifier-volume triangle */
        if (s_frame.nmodtri < TA_MAX_MODTRI) {
            int k;
            for (k = 0; k < 9; k++) s_frame.modtri[s_frame.nmodtri][k] = f32(w[1 + k]);
            s_frame.modlist[s_frame.nmodtri++] = s_list;
        } else s_frame.dropped++;
        return;
    default:
        s_frame.unsupported++;
        return;
    }
    if (eos) s_strip = -1;
}

/* ---- whole strips (sdk/njfast.c) ---- */
int ta_direct(int vtype)
{
    return s_vtype == vtype && !s_new_scene && !s_pending && s_strip < 0 && s_list >= 0 && s_list < TA_LISTS;
}
TaVertex *ta_strip_direct(int n)
{
    TaVertex *v;
    s_frame.blocks += (unsigned)n; s_frame.vertices += (unsigned)n;
    if (n <= 0) return 0;
    if (s_frame.nverts + n > TA_MAX_VERTS) { s_frame.dropped += (unsigned)n; return 0; }
    open_strip();
    if (s_strip < 0) { s_frame.dropped += (unsigned)n; return 0; }
    v = &s_frame.verts[s_frame.nverts];
    s_frame.nverts += n;
    s_frame.strips[s_strip].count = n;
    s_strip = -1;
    return v;
}
void ta_strip_cancel(int n)
{
    TaStrip *st = &s_frame.strips[--s_frame.nstrips];
    s_frame.nverts -= n;
    s_frame.strips_per_list[st->list]--;
}
/* The colours of the current global parameter, ready for ta_shade (s_face_new: not yet). */
static struct { float rgb[3]; uint32_t alpha, oalpha; int grey, dark, none, greyoff; } s_sh;
void ta_shade(TaVertex *v, int n, int offset)
{
    uint32_t last = 0, b = 0, o = 0;
    __m128 r;
    int i;
    /* the renderer only uses the offset colour if the strip says so, or its alpha for vertex fog */
    int lit;
    if (s_face_new) {
        uint32_t f[4], q[4];
        s_face_new = 0;
        memcpy(f, s_face, 16); memcpy(q, s_faceoff, 16);
        for (i = 0; i < 3; i++) _mm_store_ss(&s_sh.rgb[i], _mm_mul_ss(_mm_load_ss(&s_face[i + 1]), _mm_set_ss(255.0f)));
        s_sh.alpha = byte1(s_face[0]) << 24; s_sh.oalpha = byte1(s_faceoff[0]) << 24;
        s_sh.grey = f[1] == f[2] && f[2] == f[3];
        s_sh.dark = !((q[1] | q[2] | q[3]) >> 31);        /* no negative offset colour */
        s_sh.greyoff = q[1] == q[2] && q[2] == q[3];
        s_sh.none = !((q[1] | q[2] | q[3]) << 1);         /* none at all, the usual case */
    }
    lit = ((s_pcw >> 2) & 1) && !s_sh.none;
    r = _mm_load_ss(&s_sh.rgb[0]);
    for (i = 0; i < n; i++) {                             /* flat areas repeat the ambient value: keep the last answer */
        uint32_t w = v[i].base;
        if (!i || w != last) {
            __m128 f = _mm_load_ss((const float *)&v[i].base);
            last = w;
            b = byte255(_mm_mul_ss(r, f));
            if (s_sh.grey) b = s_sh.alpha | b * 0x10101u;
            else b = s_sh.alpha | b << 16 | byte255(_mm_mul_ss(_mm_load_ss(&s_sh.rgb[1]), f)) << 8 | byte255(_mm_mul_ss(_mm_load_ss(&s_sh.rgb[2]), f));
            if (offset) {                                 /* only light above 1 shines (0x3F800000 = 1; negative: bit 31) */
                if (!lit || (s_sh.dark && (int32_t)w <= 0x3F800000)) o = s_sh.oalpha;
                else if (s_sh.greyoff) o = s_sh.oalpha | byte255(_mm_mul_ss(_mm_mul_ss(_mm_sub_ss(f, _mm_set_ss(1.0f)), _mm_set_ss(255.0f)), _mm_load_ss(&s_faceoff[1]))) * 0x10101u;
                else { float g; _mm_store_ss(&g, _mm_sub_ss(f, _mm_set_ss(1.0f))); o = intensity(s_faceoff, g); }
            }
        }
        v[i].base = b; v[i].offset = o;
    }
}

void ta_input(const uint32_t *blk)
{
    const uint32_t *w = blk;
    uint32_t full[16];
    int para, need;
#if !defined(_XBOX)
    {   /* TH_TRACE_SCENE: scene set-up order (with the runtime's register writes) */
        static int on = -1;
        if (on < 0) on = getenv("TH_TRACE_SCENE") != 0;
        if (on && (s_frame.blocks == 0 || s_new_scene || ((blk[0] >> 29) & 7) == 0))
            fprintf(stderr, "   ta block %u new %d w0 %08X isp %06X param %06X\n", s_frame.blocks, s_new_scene, (unsigned)blk[0], (unsigned)g_pvrregs[0x128 / 4], (unsigned)g_pvrregs[0x20 / 4]);
    }
#endif
    if (s_new_scene) {
        s_new_scene = 0;
        if (s_frame.blocks) { g_scenes_dropped++; ta_frame_reset(); }
    }
    s_frame.blocks++;
    if (s_pending) {                                      /* second half of a 64-byte parameter */
        memcpy(full, s_pend, 32); memcpy(full + 8, blk, 32);
        s_pending = 0;
        para = (full[0] >> 29) & 7;
        if (para == 7) vertex_param(full); else global_param(full);
        return;
    }
    para = (w[0] >> 29) & 7;
    switch (para) {
    case 0:                                               /* end of list */
        {   /* Holly: end-of-list interrupt for that list. An empty list (no global
             * parameter, just this word) takes its type from the end-of-list word's own
             * list-type field, as hardware does: KAMUI2 sends empty lists and waits for
             * their interrupt (its transfer queue stalled on an empty opaque list). */
            static const int bits[5] = { 7, 8, 9, 10, 21 };
            int list = s_list >= 0 ? s_list : (int)((w[0] >> 24) & 7);
            if (list < TA_LISTS) sh4_holly_event(bits[list]);
        }
        s_list = -1; s_strip = -1; s_frame.lists_ended++;
        return;
    case 1: case 2:                                       /* user tile clip / object list set */
        return;
    case 4: case 5:
        need = global_size(w[0]);
        if (need == 64) { memcpy(s_pend, w, 32); s_pending = 1; return; }
        global_param(w);
        return;
    case 7:
        if (s_vtype >= 0 && vertex_size(s_vtype) == 64) { memcpy(s_pend, w, 32); s_pending = 1; return; }
        vertex_param(w);
        return;
    default:
        s_frame.unsupported++;
        return;
    }
}
