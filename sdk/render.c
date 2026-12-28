/* render.c - TA lists to draw calls and textures (see render.h). */
#include <string.h>
#include <xmmintrin.h>            /* arithmetic by intrinsics: see runtime/sh4rt.h */
#include <stdlib.h>
#include "sh4rt.h"
#include "render.h"
#if !defined(_XBOX)
#include <stdio.h>
#endif

extern uint8_t *g_vram;                  /* 8 MB, 64-bit (linear) view */
extern uint32_t g_pvrregs[0x2000 / 4];
extern uint32_t g_vram_ver[];            /* per 4 KB page, bumped on every write */
#define PVR(off) g_pvrregs[(off) / 4]

static RTexHooks s_hooks;
static RVertex *s_v;                    /* the TA frame's own vertices, converted in place (sdk/ta.h) */
static RStrip  s_s[TA_MAX_STRIPS];
static RFrame  s_f;
static RStats  s_stats;

/* ---- texture decoding ----------------------------------------------------- */

static uint32_t argb1555(uint32_t p)
{
    uint32_t a = (p & 0x8000) ? 0xFF : 0, r = (p >> 10) & 31, g = (p >> 5) & 31, b = p & 31;
    return (a << 24) | (((r << 3) | (r >> 2)) << 16) | (((g << 3) | (g >> 2)) << 8) | ((b << 3) | (b >> 2));
}
static uint32_t rgb565(uint32_t p)
{
    uint32_t r = (p >> 11) & 31, g = (p >> 5) & 63, b = p & 31;
    return 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
}
static uint32_t argb4444(uint32_t p)
{
    uint32_t a = (p >> 12) & 15, r = (p >> 8) & 15, g = (p >> 4) & 15, b = p & 15;
    return (a * 17u << 24) | (r * 17u << 16) | (g * 17u << 8) | (b * 17u);
}
static uint32_t conv16(int fmt, uint32_t p)
{
    switch (fmt) { case 1: case 4: return rgb565(p); case 2: return argb4444(p); default: return argb1555(p); }
}
static uint32_t pal_entry(uint32_t i)
{
    uint32_t p = PVR(0x1000 + 4 * (i & 1023));
    switch (PVR(0x108) & 3) {
    case 0: return argb1555(p & 0xFFFF);
    case 1: return rgb565(p & 0xFFFF);
    case 2: return argb4444(p & 0xFFFF);
    default: return p;
    }
}
static uint32_t yuv_pair(uint32_t w, uint32_t *out2)      /* Y0 U Y1 V, 16 bits each half */
{
    int u = (int)(w & 0xFF) - 128, y0 = (int)((w >> 8) & 0xFF), v = (int)((w >> 16) & 0xFF) - 128, y1 = (int)((w >> 24) & 0xFF);
    int k;
    uint32_t out[2];
    for (k = 0; k < 2; k++) {
        int y = k ? y1 : y0;
        int r = y + (v * 359) / 256, g = y - (u * 88 + v * 183) / 256, b = y + (u * 454) / 256;
        r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
        out[k] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }
    *out2 = out[1];
    return out[0];
}

/* Twiddled index of (x, y) in a w x h texture (square tiles of the smaller side). */
static uint32_t twiddle(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t m = w < h ? w : h, tile = w < h ? y / m : x / m, idx = 0, k;
    x %= m; y %= m;
    for (k = 0; (1u << k) < m; k++)
        idx |= (((y >> k) & 1u) << (2 * k)) | (((x >> k) & 1u) << (2 * k + 1));
    return tile * m * m + idx;
}
/* The same by table for a whole texture: index = s_twx[x] + s_twy[y]. Bit by bit for every
 * texel, a new 512x512 texture held a frame up for several frames' time. */
static uint32_t s_twx[1024], s_twy[1024];
static void twiddle_tables(uint32_t w, uint32_t h)
{
    uint32_t i;
    for (i = 0; i < w; i++) s_twx[i] = twiddle(i, 0, w, h);
    for (i = 0; i < h; i++) s_twy[i] = twiddle(0, i, w, h);
}
static uint32_t log2u(uint32_t v) { uint32_t k = 0; while ((1u << k) < v) k++; return k; }
static uint8_t  vram8(uint32_t a)  { return g_vram[a & 0x7FFFFF]; }
static uint16_t vram16(uint32_t a) { return (uint16_t)(vram8(a) | (vram8(a + 1) << 8)); }
static uint32_t vram32(uint32_t a) { return (uint32_t)vram16(a) | ((uint32_t)vram16(a + 2) << 16); }

static uint32_t *s_scratch;
static uint32_t s_scratch_n;

/* Decode the texture of a strip into s_scratch (w*h ARGB8888). */
static void decode(uint32_t tcw, uint32_t tsp, uint32_t w, uint32_t h)
{
    uint32_t fmt = (tcw >> 27) & 7, vq = (tcw >> 30) & 1, mip = (tcw >> 31) & 1;
    uint32_t base = (tcw & 0x1FFFFF) << 3, x, y, k = log2u(w);
    uint32_t *out = s_scratch;
    int twiddled = !((tcw >> 26) & 1) || fmt == 5 || fmt == 6;
    (void)tsp;
    if (fmt == 5 || fmt == 6) {                                   /* palettised: always twiddled */
        uint32_t pal = fmt == 5 ? ((tcw >> 21) & 63) * 16 : ((tcw >> 25) & 3) * 256;
        if (mip) base += fmt == 5 ? (3 + ((1u << (2 * k)) - 1) / 3) / 2 : (3 + ((1u << (2 * k)) - 1) / 3);
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                uint32_t t = twiddle(x, y, w, h), i;
                if (vq) {
                    uint32_t blk = vram8(base + 2048 + twiddle(x / 2, y / 2, w / 2 ? w / 2 : 1, h / 2 ? h / 2 : 1));
                    uint32_t sub = ((x & 1) << 1) | (y & 1);
                    uint32_t code = vram16(base + blk * 8 + sub * 2);
                    i = fmt == 5 ? code & 15 : code & 255;
                } else if (fmt == 5) i = (vram8(base + t / 2) >> ((t & 1) * 4)) & 15;
                else i = vram8(base + t);
                out[y * w + x] = pal_entry(pal + i);
            }
        return;
    }
    if (vq) {                                                     /* 256-entry codebook of 2x2 blocks */
        uint32_t idxbase = base + 2048;
        if (mip) idxbase += k ? 1 + ((1u << (2 * (k - 1))) - 1) / 3 : 0;
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                uint32_t blk = vram8(idxbase + twiddle(x / 2, y / 2, w / 2 ? w / 2 : 1, h / 2 ? h / 2 : 1));
                uint32_t sub = ((x & 1) << 1) | (y & 1);
                out[y * w + x] = conv16((int)fmt, vram16(base + blk * 8 + sub * 2));
            }
        return;
    }
    if (mip) base += (3 + ((1u << (2 * k)) - 1) / 3) * 2;
    if (twiddled) {
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                uint32_t t = twiddle(x, y, w, h);
                if (fmt == 3) {                                   /* YUV422 twiddled: pairs along x */
                    uint32_t t0 = twiddle(x & ~1u, y, w, h), t1 = twiddle(x | 1u, y, w, h), o1;
                    uint32_t wv = (uint32_t)vram16(base + t0 * 2) | ((uint32_t)vram16(base + t1 * 2) << 16);
                    uint32_t o0 = yuv_pair(wv, &o1);
                    out[y * w + x] = (x & 1) ? o1 : o0;
                } else out[y * w + x] = conv16((int)fmt, vram16(base + t * 2));
            }
    } else {
        uint32_t stride = ((tcw >> 25) & 1) ? (PVR(0xE4) & 31) * 32 : w;
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                uint32_t a = base + (y * stride + x) * 2;
                if (fmt == 3) {
                    uint32_t o1, o0 = yuv_pair(vram32(base + (y * stride + (x & ~1u)) * 2), &o1);
                    out[y * w + x] = (x & 1) ? o1 : o0;
                } else out[y * w + x] = conv16((int)fmt, vram16(a));
            }
    }
}

/* The usual formats straight to 16 bits, as the Dreamcast stores them (565, 1555, 4444 are
 * the same on the Xbox): direct, codebook and palettised. 0 = none of those. */
static uint32_t tex_bytes(uint32_t tcw, uint32_t w, uint32_t h);
static int decode16(uint32_t tcw, uint32_t w, uint32_t h, uint16_t *out)
{
    uint32_t fmt = (tcw >> 27) & 7, vq = (tcw >> 30) & 1, mip = (tcw >> 31) & 1;
    uint32_t base = (tcw & 0x1FFFFF) << 3, x, y, k = log2u(w);
    int pal = fmt == 5 || fmt == 6;
    if (fmt == 3 || fmt == 4 || (pal && (vq || (PVR(0x108) & 3) == 3)) || w > 1024 || h > 1024) return 0;
    if (base + tex_bytes(tcw, w, h) + 16 > 0x800000u) return 0;      /* could wrap at the end of VRAM */
    if (pal) {
        uint16_t c[256];
        uint32_t first = fmt == 5 ? ((tcw >> 21) & 63) * 16 : ((tcw >> 25) & 3) * 256;
        const uint8_t *src;
        if (mip) base += fmt == 5 ? (3 + ((1u << (2 * k)) - 1) / 3) / 2 : (3 + ((1u << (2 * k)) - 1) / 3);
        src = g_vram + base;
        for (x = 0; x < (fmt == 5 ? 16u : 256u); x++) c[x] = (uint16_t)PVR(0x1000 + 4 * ((first + x) & 1023));
        twiddle_tables(w, h);
        for (y = 0; y < h; y++, out += w) {
            uint32_t ty = s_twy[y];
            if (fmt == 6) for (x = 0; x < w; x++) out[x] = c[src[ty + s_twx[x]]];
            else for (x = 0; x < w; x++) { uint32_t t = ty + s_twx[x]; out[x] = c[(src[t >> 1] >> ((t & 1) * 4)) & 15]; }
        }
        return 1;
    }
    if (vq) {
        const uint16_t *book = (const uint16_t *)(g_vram + base);
        const uint8_t *idx = g_vram + base + 2048;
        if (mip) idx += k ? 1 + ((1u << (2 * (k - 1))) - 1) / 3 : 0;
        twiddle_tables(w / 2, h / 2);
        for (y = 0; y < h; y++, out += w) {
            uint32_t ty = s_twy[y >> 1], sub = y & 1;
            for (x = 0; x < w; x += 2) {
                const uint16_t *b = book + idx[ty + s_twx[x >> 1]] * 4u;
                out[x] = b[sub]; out[x + 1] = b[2 + sub];
            }
        }
        return 1;
    }
    if (mip) base += (3 + ((1u << (2 * k)) - 1) / 3) * 2;
    if (!((tcw >> 26) & 1)) {
        const uint16_t *src = (const uint16_t *)(g_vram + base);
        twiddle_tables(w, h);
        for (y = 0; y < h; y++, out += w) {
            const uint16_t *row = src + s_twy[y];
            for (x = 0; x < w; x++) out[x] = row[s_twx[x]];
        }
    } else {
        uint32_t stride = ((tcw >> 25) & 1) ? (PVR(0xE4) & 31) * 32 : w;
        if (base + (h * stride + w) * 2 > 0x800000u) return 0;
        for (y = 0; y < h; y++, out += w) memcpy(out, g_vram + base + y * stride * 2, w * 2);
    }
    return 1;
}
/* 8888 texels in place to a 16-bit format. */
static void narrow(uint32_t *px, uint32_t n, int store)
{
    uint16_t *o = (uint16_t *)px;
    uint32_t i;
    for (i = 0; i < n; i++) {
        uint32_t c = px[i], v;
        if (store == RTEX_1555) v = ((c >> 31) << 15) | ((c >> 9) & 0x7C00) | ((c >> 6) & 0x03E0) | ((c >> 3) & 0x001F);
        else if (store == RTEX_565) v = ((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F);
        else v = ((c >> 16) & 0xF000) | ((c >> 12) & 0x0F00) | ((c >> 8) & 0x00F0) | ((c >> 4) & 0x000F);
        o[i] = (uint16_t)v;
    }
}

/* Bytes of VRAM a texture covers (for change detection). */
static uint32_t tex_bytes(uint32_t tcw, uint32_t w, uint32_t h)
{
    uint32_t fmt = (tcw >> 27) & 7, n;
    if ((tcw >> 30) & 1) n = 2048 + w * h / 4;
    else if (fmt == 5) n = w * h / 2;
    else if (fmt == 6) n = w * h;
    else if (!((tcw >> 26) & 1) || !((tcw >> 25) & 1)) n = w * h * 2;
    else n = (PVR(0xE4) & 31) * 32 * h * 2;
    if ((tcw >> 31) & 1) n = n * 4 / 3 + 16;
    return n;
}

/* ---- texture cache ----------------------------------------------------------
 * Decoded textures are kept between frames, keyed on TCW + size + palette control,
 * and re-decoded when their VRAM pages (or, for palettised ones, their palette) change.
 * Back-end textures are 32-bit, twice the Dreamcast's size, so the cache keeps to a
 * byte budget: least recently used entries not drawn this frame go first, and a
 * failed create evicts and retries (a failed texture would draw untextured). */
#define TEX_CACHE 2048
typedef struct {
    uint32_t tcw, size, palctl, used;     /* size: TSP bits 0-5 */
    uint32_t first_page, pages, stamp;    /* VRAM pages and their newest version (+ palette hash) when decoded */
    uint32_t bytes;
    void *tex;
} TexEntry;
static TexEntry s_tex[TEX_CACHE];
static uint32_t s_frame_no;
static unsigned long s_live_bytes, s_budget = 24ul << 20;

void render_set_tex_budget(unsigned long bytes) { s_budget = bytes; }

static uint32_t pages_stamp(uint32_t first, uint32_t n)
{
    uint32_t i, m = 0;
    for (i = 0; i < n; i++) if (g_vram_ver[(first + i) & 2047] > m) m = g_vram_ver[(first + i) & 2047];
    return m;
}
/* Hash of the palette entries a palettised texture uses, plus the palette format. */
static uint32_t pal_hash(uint32_t tcw)
{
    uint32_t fmt = (tcw >> 27) & 7, first = fmt == 5 ? ((tcw >> 21) & 63) * 16 : ((tcw >> 25) & 3) * 256;
    uint32_t n = fmt == 5 ? 16 : 256, i, h = 2166136261u ^ (PVR(0x108) & 3);
    for (i = 0; i < n; i++) h = (h ^ PVR(0x1000 + 4 * ((first + i) & 1023))) * 16777619u;
    return h;
}
static void entry_free(TexEntry *e)
{
    if (e->tex && s_hooks.destroy) s_hooks.destroy(e->tex);
    s_live_bytes -= e->bytes;
    e->tex = 0; e->bytes = 0;
}
/* Free the least recently used entry not drawn this frame; 0 if there is none. */
static int evict_lru(void)
{
    uint32_t i, best = TEX_CACHE;
    for (i = 0; i < TEX_CACHE; i++)
        if (s_tex[i].tex && s_tex[i].used != s_frame_no && (best == TEX_CACHE || s_tex[i].used < s_tex[best].used)) best = i;
    if (best == TEX_CACHE) return 0;
    entry_free(&s_tex[best]);
    s_stats.evictions++;
    return 1;
}

/* Give back cached textures (least recently used first) until at least `bytes` are
 * freed or none is left that this frame doesn't use; returns the bytes freed. The
 * platform calls it when some other allocation fails. */
unsigned long render_trim(unsigned long bytes)
{
    unsigned long before = s_live_bytes;
    while (before - s_live_bytes < bytes && evict_lru()) {}
    return before - s_live_bytes;
}

static void *texture_for(uint32_t tcw, uint32_t tsp)
{
    uint32_t w = 8u << ((tsp >> 3) & 7), h = 8u << (tsp & 7), size = tsp & 63;
    uint32_t fmt = (tcw >> 27) & 7, palctl = (fmt == 5 || fmt == 6) ? (PVR(0x108) & 3) | 0x100 : 0;
    uint32_t base = (tcw & 0x1FFFFF) << 3, first = base >> 12, pages = ((base + tex_bytes(tcw, w, h) - 1) >> 12) - first + 1;
    uint32_t h0 = ((tcw * 2654435761u) ^ size) % TEX_CACHE, i, slot = TEX_CACHE, oldest = h0;
    uint32_t stamp = pages_stamp(first, pages);
    /* storage precision: the texel format, or the palette's for palettised textures */
    static const int fmt_store[8] = { RTEX_1555, RTEX_565, RTEX_4444, RTEX_565, RTEX_8888, 0, 0, RTEX_1555 };
    static const int pal_store[4] = { RTEX_1555, RTEX_565, RTEX_4444, RTEX_8888 };
    int store = palctl ? pal_store[palctl & 3] : fmt_store[fmt];
    uint32_t need = w * h * (store == RTEX_8888 ? 4u : 2u);
    if (palctl) stamp = stamp * 31u + pal_hash(tcw);
    if (!s_hooks.create) return 0;
    for (i = 0; i < 16; i++) {
        TexEntry *e = &s_tex[(h0 + i) % TEX_CACHE];
        if (e->tex && e->tcw == tcw && e->size == size && e->palctl == palctl) {
            if (e->stamp == stamp) { e->used = s_frame_no; return e->tex; }
            slot = (h0 + i) % TEX_CACHE;                          /* changed: decode again */
            break;
        }
        if (!e->tex) { if (slot == TEX_CACHE) slot = (h0 + i) % TEX_CACHE; }
        else if (e->used < s_tex[oldest].used) oldest = (h0 + i) % TEX_CACHE;
    }
    if (slot == TEX_CACHE) slot = oldest;
    {
        TexEntry *e = &s_tex[slot];
        int tries;
        if (e->tex) entry_free(e);
        if (w * h > s_scratch_n) {
            free(s_scratch);
            s_scratch_n = w * h;
            s_scratch = (uint32_t *)malloc(s_scratch_n * 4);
            if (!s_scratch) { s_scratch_n = 0; return 0; }
        }
        while (s_live_bytes + need > s_budget && evict_lru()) {}
        if (store == RTEX_8888 || !decode16(tcw, w, h, (uint16_t *)s_scratch)) {
            decode(tcw, tsp, w, h);
            if (store != RTEX_8888) narrow(s_scratch, w * h, store);
        }
#if !defined(_XBOX)
        {
            if (getenv("TH_TRACE_TEX"))
                fprintf(stderr, "   tex %08X %ux%u fmt %u%s%s%s pal-ctl %u texel0 %08X\n", (unsigned)tcw, (unsigned)w, (unsigned)h,
                        (unsigned)((tcw >> 27) & 7), (tcw >> 30) & 1 ? " vq" : "", (tcw >> 31) & 1 ? " mip" : "",
                        (tcw >> 26) & 1 ? " linear" : "", (unsigned)(PVR(0x108) & 3), (unsigned)s_scratch[0]);
        }
#endif
        for (tries = 0; tries < 64; tries++) {
            e->tex = s_hooks.create((int)w, (int)h, s_scratch, store);
            if (e->tex || !evict_lru()) break;                    /* out of memory: free one, retry */
        }
        if (!e->tex) { s_stats.create_failures++; return 0; }
        e->tcw = tcw; e->size = size; e->palctl = palctl; e->used = s_frame_no;
        e->first_page = first; e->pages = pages; e->stamp = stamp; e->bytes = need;
        s_live_bytes += need;
        s_stats.textures_decoded++;
        return e->tex;
    }
}

/* ---- frame -------------------------------------------------------------------- */

void render_init(const RTexHooks *hooks)
{
    s_hooks = *hooks;
    memset(s_tex, 0, sizeof s_tex);
}

const RStats *render_stats(void) { return &s_stats; }

/* Depth: the PowerVR compares 1/w (larger = nearer); back-ends use z in 0..1 with
 * smaller = nearer, so the comparison turns round. */
static uint8_t zfunc(uint32_t isp)
{
    static const uint8_t map[8] = { RZ_NEVER, RZ_GREATER, RZ_EQUAL, RZ_GEQUAL, RZ_LESS, RZ_NOTEQUAL, RZ_LEQUAL, RZ_ALWAYS };
    return map[(isp >> 29) & 7];
}

/* Translucent strips: the PowerVR sorts them per pixel (autosort) unless the game
 * selected presort (ISP_FEED_CFG bit 0). Here whole strips are drawn back to front by
 * their average depth; the sort is stable so flat 2D layers at one depth keep their
 * order. Fully transparent texels are discarded (alpha test > 0) so they write no
 * depth over what is drawn after them. */
typedef struct { int32_t key; int idx; } SortKey;      /* key: a positive float's bits, which sort like the number */
static SortKey s_ka[TA_MAX_STRIPS], s_kb[TA_MAX_STRIPS];
/* Put strip from + a[i].idx at from + i, in place, cycle by cycle (a is used up). */
static void permute(int from, int n, SortKey *a)
{
    int i;
    for (i = 0; i < n; i++) {
        int j = i;
        RStrip t;
        if (a[i].idx < 0 || a[i].idx == i) { a[i].idx = -1; continue; }
        t = s_s[from + i];
        for (;;) {
            int src = a[j].idx;
            a[j].idx = -1;
            if (src == i) { s_s[from + j] = t; break; }
            s_s[from + j] = s_s[from + src];
            j = src;
        }
    }
}

static void sort_trans(int from, int to)
{
    int n = to - from, i, k, w, sorted = 1;
    SortKey *a = s_ka, *b = s_kb;
    for (i = 0; i < n; i++) {                        /* key: average z (0 near .. 1 far) */
        const RStrip *s = &s_s[from + i];
        __m128 sum = _mm_setzero_ps();
        a[i].key = 0; a[i].idx = i;
        for (k = 0; k < s->count; k++) sum = _mm_add_ss(sum, _mm_load_ss(&s_v[s->first + k].z));
        if (s->count) _mm_store_ss((float *)&a[i].key, _mm_div_ss(sum, _mm_cvtsi32_ss(_mm_setzero_ps(), s->count)));
        if (i && a[i - 1].key < a[i].key) sorted = 0;
    }
    if (sorted) return;
    for (w = 1; w < n; w *= 2) {                     /* merge sort, far first, stable */
        for (i = 0; i < n; i += 2 * w) {
            int l = i, m = i + w < n ? i + w : n, r = m, e = i + 2 * w < n ? i + 2 * w : n, o = i;
            while (l < m && r < e) b[o++] = a[l].key >= a[r].key ? a[l++] : a[r++];
            while (l < m) b[o++] = a[l++];
            while (r < e) b[o++] = a[r++];
        }
        { SortKey *t = a; a = b; b = t; }
    }
    permute(from, n, a);
}

/* ---- fog -------------------------------------------------------------------------
 * TSP bits 22-23: 0 = look-up table, 1 = per vertex (offset colour's alpha),
 * 2 = none, 3 = table mode 2. The table (FOG_TABLE 0x200-0x3FC, 128 entries) is
 * indexed by a pseudo-logarithm of FOG_DENSITY x w (w = 1/z of the vertex); each
 * entry's high byte is the fog amount (255 = all fog colour). Colours: FOG_COL_RAM
 * 0x0B0 (table), FOG_COL_VERT 0x0B4 (vertex). Games also fade the screen with a
 * constant table and a black fog colour (this one does: 8C016962). */
static float fog_density(void)
{
    uint32_t d = PVR(0x0B8);
    int e = (int)(signed char)(d & 0xFF);
    float m = (float)((d >> 8) & 0xFF) / 128.0f;
    while (e > 0) { m *= 2; e--; }
    while (e < 0) { m *= 0.5f; e++; }
    return m;
}
static uint32_t fog_step(uint32_t zi)      /* zi: the bits of FOG_DENSITY x w */
{
    uint32_t ent, a, b;
    if ((int32_t)zi < 0x3F800000 || zi > 0x7F800000u) zi = 0x3F800000u;             /* 1 <= z < 256: exponent and */
    if (zi > 0x437FFFFFu) zi = 0x437FFFFFu;                                          /* 4 bits of the mantissa */
    ent = PVR(0x200 + 4 * ((zi >> 19) - (127u << 4))) & 0xFFFF;
    a = (ent >> 8) & 0xFF; b = ent & 0xFF;          /* this step and the next: interpolate */
    zi &= 0x7FFFFu;
    return (a * (0x80000u - zi) + b * zi + 0x40000u) >> 19;
}
static uint32_t fog_table_at(float w, float den)
{
    float z;
    uint32_t zi;
    _mm_store_ss(&z, _mm_mul_ss(_mm_load_ss(&w), _mm_load_ss(&den)));
    memcpy(&zi, &z, 4);
    return fog_step(zi);
}

/* A table with one value all through (fog not in use) needs no look-ups: that value, else -1. */
static int fog_table_flat(void)
{
    uint32_t e = PVR(0x200) & 0xFFFF;
    int i;
    if ((e >> 8) != (e & 0xFF)) return -1;
    for (i = 1; i < 128; i++) if ((PVR(0x200 + 4 * (uint32_t)i) & 0xFFFF) != e) return -1;
    return (int)(e & 0xFF);
}

/* ---- background plane ---------------------------------------------------------
 * The PowerVR draws a stored polygon behind everything: ISP_BACKGND_T (0x08C) points
 * at its parameters in the parameter buffer (PARAM_BASE 0x020, read through the 32-bit
 * VRAM path): ISP/TSP, TSP, TCW, then 3 vertices of x, y, z, [u, v], base colour,
 * [offset colour]; "skip" (bits 24-26) = words per vertex beyond x, y, z. Games use it
 * for the clear colour, full-screen images and fades. Drawn here as a full-screen
 * quad whose colour and UVs are interpolated from the three vertices. */
static uint32_t vram32p(uint32_t o)    /* 32-bit path offset -> word */
{
    o &= 0x7FFFFCu;
    return vram32(((o & 0x3FFFFCu) << 1) | ((o & 0x400000u) >> 20));
}
static float u2f(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static int s_bg_trace = -1;
static uint32_t s_bg_last;

/* Appends the background strip; returns 1 if one was added. */
static int background(int *pns, int *pnv)
{
    uint32_t t = PVR(0x08C), base = (PVR(0x020) & 0xF00000u) + ((t >> 3) & 0x1FFFFFu) * 4u;
    uint32_t skip = (t >> 24) & 7, stride = (3 + skip) * 4, isp, tsp, tcw, a;
    float x[3], y[3], u[3], v[3];
    uint32_t col[3], ofs[3];
    int i, textured, offset, uv16, k;
    if (*pns >= TA_MAX_STRIPS || *pnv > TA_MAX_VERTS) return 0;
    isp = vram32p(base); tsp = vram32p(base + 4); tcw = vram32p(base + 8);
    textured = (isp >> 25) & 1; offset = (isp >> 24) & 1; uv16 = (isp >> 22) & 1;
    a = base + 12 + (t & 7) * stride;
    for (i = 0; i < 3; i++, a += stride) {
        uint32_t w = a + 12;
        x[i] = u2f(vram32p(a)); y[i] = u2f(vram32p(a + 4));
        u[i] = v[i] = 0;
        if (textured) {
            if (uv16) { uint32_t q = vram32p(w); u[i] = u2f(q & 0xFFFF0000u); v[i] = u2f(q << 16); w += 4; }
            else { u[i] = u2f(vram32p(w)); v[i] = u2f(vram32p(w + 4)); w += 8; }
        }
        col[i] = vram32p(w); w += 4;
        ofs[i] = offset ? vram32p(w) : 0;
        if (!(x[i] == x[i]) || !(y[i] == y[i]) || x[i] < -1e6f || x[i] > 1e6f) return 0;
    }
#if !defined(_XBOX)
    if (s_bg_trace < 0) s_bg_trace = getenv("TH_TRACE_BG") != 0;
    if (s_bg_trace && col[0] != s_bg_last) {
        s_bg_last = col[0];
        fprintf(stderr, "   bg frame %u: col %08X %08X %08X tex %d tcw %08X tsp %08X (%.0f,%.0f)(%.0f,%.0f)(%.0f,%.0f)\n",
                (unsigned)s_frame_no, (unsigned)col[0], (unsigned)col[1], (unsigned)col[2], textured, (unsigned)tcw, (unsigned)tsp,
                x[0], y[0], x[1], y[1], x[2], y[2]);
    }
#endif
    {
        /* barycentric weights of the screen corners against the 3 vertices */
        static const float cx[4] = { 0, 640, 0, 640 }, cy[4] = { 0, 0, 480, 480 };
        float d = (y[1] - y[2]) * (x[0] - x[2]) + (x[2] - x[1]) * (y[0] - y[2]);
        RStrip *rs = &s_s[(*pns)++];
        int gouraud = (isp >> 23) & 1;
        memset(rs, 0, sizeof *rs);
        rs->list = TA_OPAQUE; rs->first = *pnv; rs->count = 4;
        rs->tex = textured ? texture_for(tcw, tsp) : 0;
        rs->blend_src = RB_ONE; rs->blend_dst = RB_ZERO;
        rs->zfunc = RZ_ALWAYS; rs->zwrite = 1; rs->cull = 0;
        rs->shading = (uint8_t)((tsp >> 6) & 3);
        rs->use_alpha = 1;
        rs->ignore_tex_alpha = (uint8_t)((tsp >> 19) & 1);
        rs->offset = (uint8_t)offset;
        rs->filter = (uint8_t)((tsp >> 13) & 3);
        rs->clamp_u = (uint8_t)((tsp >> 16) & 1); rs->clamp_v = (uint8_t)((tsp >> 15) & 1);
        rs->flip_u = (uint8_t)((tsp >> 18) & 1); rs->flip_v = (uint8_t)((tsp >> 17) & 1);
        rs->fog = ((tsp >> 22) & 3) != 2;
        rs->fog_color = (((tsp >> 22) & 3) == 1 ? PVR(0x0B4) : PVR(0x0B0)) & 0xFFFFFFu;
        for (k = 0; k < 4; k++) {
            RVertex *rv = &s_v[(*pnv)++];
            float w0 = 1, w1 = 0, w2 = 0, bd = u2f(PVR(0x088));
            int c;
            if (d > 1e-6f || d < -1e-6f) {
                w0 = ((y[1] - y[2]) * (cx[k] - x[2]) + (x[2] - x[1]) * (cy[k] - y[2])) / d;
                w1 = ((y[2] - y[0]) * (cx[k] - x[2]) + (x[0] - x[2]) * (cy[k] - y[2])) / d;
                w2 = 1 - w0 - w1;
            }
            if (!(bd > 1e-6f)) bd = 1e-6f;
            rv->x = cx[k]; rv->y = cy[k]; rv->rhw = bd; rv->z = 1.0f / (1.0f + bd);
            rv->u = w0 * u[0] + w1 * u[1] + w2 * u[2];
            rv->v = w0 * v[0] + w1 * v[1] + w2 * v[2];
            if (!gouraud) { rv->color = col[0]; rv->spec = ofs[0]; }
            else {
            rv->color = rv->spec = 0;
            for (c = 0; c < 32; c += 8) {
                float b = w0 * ((col[0] >> c) & 255) + w1 * ((col[1] >> c) & 255) + w2 * ((col[2] >> c) & 255);
                float o = w0 * ((ofs[0] >> c) & 255) + w1 * ((ofs[1] >> c) & 255) + w2 * ((ofs[2] >> c) & 255);
                rv->color |= (uint32_t)(b < 0 ? 0 : b > 255 ? 255 : b + 0.5f) << c;
                rv->spec |= (uint32_t)(o < 0 ? 0 : o > 255 ? 255 : o + 0.5f) << c;
            }
            }
            {   /* fog factor in spec alpha, as for the strips */
                uint32_t fm = (tsp >> 22) & 3, f = 0;
                if (fm == 1) f = rv->spec >> 24;
                else if (fm != 2) f = fog_table_at(1.0f / bd, fog_density());
                rv->spec = (rv->spec & 0xFFFFFFu) | ((255u - f) << 24);
            }
        }
    }
    return 1;
}

/* ---- safe geometry ---------------------------------------------------------------
 * Some of the game's shapes reach the TA with positions that aren't numbers (a scale or
 * direction of 0/0) or hugely far off the screen (points just in front of the camera,
 * objects that fly away for good). The PowerVR draws only what falls on its tiles and
 * doesn't mind; a D3D GPU can draw garbage or hang on them. So strips with such vertices
 * are rebuilt here: triangles with a bad vertex or wholly beside the screen are left out,
 * the others are cut at a margin around it. What is on the screen stays the same. The new
 * vertices go after the frame's; strips without a problem (nearly all) aren't touched. */
#define GX0 (-1024.0)
#define GX1 (1664.0)
#define GY0 (-1024.0)
#define GY1 (1504.0)
int g_render_noclip;                      /* test host only: draw the strips as the game sent them */
static uint32_t fbits(const float *f) { uint32_t u; memcpy(&u, f, 4); return u; }
#define FINITE(f) ((fbits(&(f)) & 0x7F800000u) != 0x7F800000u)
/* Which sides of the screen is a vertex beyond? (0x44200000 = 640, 0x43F00000 = 480) */
static uint32_t beyond(const RVertex *v)
{
    int32_t x = (int32_t)fbits(&v->x), y = (int32_t)fbits(&v->y);
    return (uint32_t)(x < 0) | (uint32_t)(x > 0x44200000) << 1 | (uint32_t)(y < 0) << 2 | (uint32_t)(y > 0x43F00000) << 3;
}
static int vert_ok(const RVertex *v) { return FINITE(v->x) && FINITE(v->y) && FINITE(v->z) && FINITE(v->rhw) && FINITE(v->u) && FINITE(v->v); }
/* For every vertex of every frame, so by whole numbers where possible (0x44800000 = 1024). z is
 * always fine if rhw is. */
static int vert_near(const RVertex *v)
{
    if (!((fbits(&v->x) & 0x7FFFFFFFu) < 0x44800000u && (fbits(&v->y) & 0x7FFFFFFFu) < 0x44800000u) &&
        !(v->x >= GX0 && v->x <= GX1 && v->y >= GY0 && v->y <= GY1)) return 0;      /* false for NaN */
    return FINITE(v->rhw) && FINITE(v->u) && FINITE(v->v);
}
static uint32_t mix_color(uint32_t a, uint32_t b, double t)
{
    uint32_t r = 0; int c;
    for (c = 0; c < 32; c += 8) {
        double m = (double)((a >> c) & 255) * (1 - t) + (double)((b >> c) & 255) * t;
        r |= (uint32_t)(m + 0.5) << c;
    }
    return r;
}
static double side(const RVertex *v, int e)      /* >= 0: inside edge e */
{
    switch (e) { case 0: return v->x - GX0; case 1: return GX1 - v->x; case 2: return v->y - GY0; default: return GY1 - v->y; }
}
static void cut(RVertex *o, const RVertex *a, const RVertex *b, int e, double da, double db)
{
    double t = da / (da - db), w = (double)a->rhw * (1 - t) + (double)b->rhw * t, p = w > 0 ? t * b->rhw / w : t;   /* p: perspective-correct */
    o->x = (float)(a->x * (1 - t) + b->x * t); o->y = (float)(a->y * (1 - t) + b->y * t);
    if (e == 0) o->x = (float)GX0; else if (e == 1) o->x = (float)GX1; else if (e == 2) o->y = (float)GY0; else o->y = (float)GY1;
    o->z = (float)(a->z * (1 - t) + b->z * t); o->rhw = (float)w;
    o->u = (float)(a->u * (1 - p) + b->u * p); o->v = (float)(a->v * (1 - p) + b->v * p);
    o->color = mix_color(a->color, b->color, p); o->spec = mix_color(a->spec, b->spec, p);
}
/* Rebuild strip s; *pnv = vertices in use. */
static void safe_strip(RStrip *s, int *pnv)
{
    int first = *pnv, nv = first, t, i, e;
    for (t = 0; t + 2 < s->count; t++) {
        const RVertex *q = &s_v[s->first + t];
        RVertex buf[2][8], *in = buf[0], *out = buf[1];
        int n = 3, lo, hi;
        if (!vert_ok(&q[0]) || !vert_ok(&q[1]) || !vert_ok(&q[2])) continue;
        if (beyond(&q[0]) & beyond(&q[1]) & beyond(&q[2])) continue;
        in[0] = q[0]; in[1] = q[1]; in[2] = q[2];
        for (e = 0; e < 4 && n >= 3; e++) {
            int m = 0;
            RVertex *x;
            for (i = 0; i < n; i++) {
                const RVertex *a = &in[i], *b = &in[(i + 1) % n];
                double da = side(a, e), db = side(b, e);
                if (da >= 0) out[m++] = *a;
                if ((da >= 0) != (db >= 0)) cut(&out[m++], a, b, e, da, db);
            }
            x = in; in = out; out = x; n = m;
        }
        if (n < 3) continue;
        if (nv + n + 2 > TA_MAX_VERTS) break;
        if (nv > first) { s_v[nv] = s_v[nv - 1]; nv++; s_v[nv++] = in[0]; }      /* join: empty triangles */
        for (lo = 0, hi = n - 1; lo <= hi; lo++, hi--) { s_v[nv++] = in[lo]; if (lo != hi) s_v[nv++] = in[hi]; }
    }
    s->first = first; s->count = nv - first;
    *pnv = nv;
    s_stats.clipped++;
}

/* ---- fewer state changes -----------------------------------------------------------
 * A bomb is 2,000 particles of two kinds, mixed by depth: 430 changes of texture. Every one
 * is a draw call, and those are what xemu's side of the graphics can't keep up with. So a
 * translucent strip joins an earlier group with its state when that can't change the picture:
 *   - strips that only add light (destination blend ONE) can swap places among themselves;
 *   - others may pass only groups that touch none of the same 20x20-pixel squares.
 * Opaque strips (tested against the depth and written to it) may also pass groups they touch if
 * all their depths differ: the test sorts those out either way.
 * Strips that only add light write no depth when the PowerVR would sort (there every layer in
 * front of the opaque picture shows); the others do, which hides mistakes of sorting whole
 * strips by their average. */
static int only_adds(const RStrip *s)
{
    return s->blend_dst == RB_ONE && s->blend_src != RB_OTHER && s->blend_src != RB_INV_OTHER &&
           s->blend_src != RB_DST_ALPHA && s->blend_src != RB_INV_DST_ALPHA;
}
typedef struct {
    int first, last, sample;                /* chain of strips (s_link); one of them */
    int masked;                             /* mask covers the chain up to this strip (-1: none yet) */
    uint32_t mask[24];                      /* squares touched: 24 rows of 32 */
    int32_t z0, z1;                         /* depths from .. to (bits of positive floats) */
} Group;
#define GROUPS_BACK 24                      /* how many groups a strip may look back over */
static int s_link[TA_MAX_STRIPS];
int g_render_nomerge;                       /* test host only */

static int same_state(const RStrip *a, const RStrip *b)
{
    if (a->gid == b->gid && a->gid) return 1;
    return a->tex == b->tex && a->list == b->list && a->blend_src == b->blend_src && a->blend_dst == b->blend_dst &&
           a->zfunc == b->zfunc && a->zwrite == b->zwrite && a->shading == b->shading && a->use_alpha == b->use_alpha &&
           a->ignore_tex_alpha == b->ignore_tex_alpha && a->offset == b->offset && a->filter == b->filter &&
           a->clamp_u == b->clamp_u && a->clamp_v == b->clamp_v && a->flip_u == b->flip_u && a->flip_v == b->flip_v &&
           a->alpha_test == b->alpha_test && a->fog == b->fog && (!a->fog || a->fog_color == b->fog_color);
}
/* The squares a strip's bounding box touches: rows *r0..*r1, columns as bits. */
static uint32_t squares(const RStrip *s, int *r0, int *r1, int32_t *z0, int32_t *z1)
{
    const RVertex *v = &s_v[s->first];
    __m128 lo = _mm_loadu_ps(&v->x), hi = lo;
    union { float f[4]; int32_t i[4]; } t;
    int k, x0, x1;
    for (k = 1; k < s->count; k++) { __m128 q = _mm_loadu_ps(&v[k].x); lo = _mm_min_ps(lo, q); hi = _mm_max_ps(hi, q); }
    _mm_store_ss((float *)z0, _mm_shuffle_ps(lo, lo, 2)); _mm_store_ss((float *)z1, _mm_shuffle_ps(hi, hi, 2));
    lo = _mm_movelh_ps(lo, hi);                           /* x0 y0 x1 y1, kept on the screen */
    lo = _mm_min_ps(_mm_max_ps(lo, _mm_setzero_ps()), _mm_set_ps(479.0f, 639.0f, 479.0f, 639.0f));
    _mm_storeu_ps(t.f, _mm_mul_ps(lo, _mm_set1_ps(0.05f)));
    x0 = _mm_cvttss_si32(_mm_load_ss(&t.f[0])); *r0 = _mm_cvttss_si32(_mm_load_ss(&t.f[1]));
    x1 = _mm_cvttss_si32(_mm_load_ss(&t.f[2])); *r1 = _mm_cvttss_si32(_mm_load_ss(&t.f[3]));
    return (0xFFFFFFFFu >> (31 - (x1 - x0))) << x0;
}
static int touches(Group *g, int r0, int r1, uint32_t cols, int32_t z0, int32_t z1, int depth)
{
    int i = g->masked < 0 ? g->first : s_link[g->masked], r, a, b;
    int32_t za, zb;
    for (; i >= 0; i = s_link[i]) {                       /* bring the group's squares up to date */
        uint32_t m = squares(&s_s[i], &a, &b, &za, &zb);
        if (za < g->z0) g->z0 = za;
        if (zb > g->z1) g->z1 = zb;
        for (r = a; r <= b; r++) g->mask[r] |= m;
        g->masked = i;
    }
    if (depth && (z0 > g->z1 || z1 < g->z0)) return 0;
    for (r = r0; r <= r1; r++) if (g->mask[r] & cols) return 1;
    return 0;
}
static int depth_sorts(const RStrip *s) { return s->list == TA_OPAQUE && s->zwrite && (s->zfunc == RZ_LEQUAL || s->zfunc == RZ_LESS); }
static void merge_groups(int from, int to)
{
    static Group ring[GROUPS_BACK];
    static int heads[TA_MAX_STRIPS];                      /* first strip of each group, in order */
    int ng = 0, i, k, o = 0;
    if (to - from < 3 || g_render_nomerge) return;
    for (i = from + 1, k = 1; i < to; i++) if (!same_state(&s_s[i - 1], &s_s[i])) k++;
    if (k <= 16) { s_stats.groups += (unsigned)k; return; }          /* few changes already: not worth the work */
    for (i = from; i < to; i++) {
        const RStrip *s = &s_s[i];
        int adds = only_adds(s);
        int r0 = -1, r1 = 0, joined = 0;
        uint32_t cols = 0;
        int32_t z0 = 0, z1 = 0;
        s_link[i] = -1;
        for (k = ng - 1; k >= 0 && k > ng - 1 - GROUPS_BACK; k--) {
            Group *g = &ring[k % GROUPS_BACK];
            const RStrip *t = &s_s[g->sample];
            if (same_state(s, t)) { s_link[g->last] = i; g->last = i; joined = 1; break; }
            if (adds && only_adds(t)) continue;
            if (r0 < 0) cols = squares(s, &r0, &r1, &z0, &z1);
            if (touches(g, r0, r1, cols, z0, z1, depth_sorts(s) && depth_sorts(t))) break;
        }
        if (!joined) {
            Group *g = &ring[ng % GROUPS_BACK];
            g->first = g->last = g->sample = i; g->masked = -1; g->z0 = 0x7F7FFFFF; g->z1 = 0;
            memset(g->mask, 0, sizeof g->mask);
            heads[ng++] = i;
        }
    }
    for (k = 0; k < ng; k++) for (i = heads[k]; i >= 0; i = s_link[i]) s_ka[o++].idx = i - from;
    permute(from, o, s_ka);
    s_stats.groups += (unsigned)ng;
}

/* A strip's vertices from the TA's form to the back-end's, in place: x, y, u and v stay as
 * they are, 1/w gives z and the fog, the colours get what the strip's state says. Four at a
 * time (the array has room for 4 more at its end). Returns 1 if a vertex needs safe_strip,
 * 2 if the strip is wholly beside the screen. */
static int finish_verts(RVertex *v, int n, const RStrip *rs, int fogmode, int fogflat, float fogden)
{
    const __m128 one = _mm_set1_ps(1.0f), least = _mm_set1_ps(1e-6f), den = _mm_load1_ps(&fogden);
    uint32_t alpha = rs->use_alpha ? 0 : 0xFF000000u, keep = rs->offset ? 0xFFFFFFu : 0;
    uint32_t fog = fogmode == 2 ? 0xFF000000u : (255u - (uint32_t)(fogflat & 255)) << 24, bad = 0, out = 15;
    int k, j, table = fogmode != 1 && fogmode != 2 && fogflat < 0;
    for (k = 0; k < n; k += 4, v += 4) {
        union { float f[4]; uint32_t u[4]; } iw, z, fz;
        __m128 w;
        int m = n - k < 4 ? n - k : 4;
        for (j = 0; j < 4; j++) iw.u[j] = j < m ? fbits(&v[j].z) : 0x3F800000u;
        w = _mm_max_ps(_mm_loadu_ps(iw.f), least);          /* (not a number: the least) */
        _mm_storeu_ps(iw.f, w);
        _mm_storeu_ps(z.f, _mm_div_ps(one, _mm_add_ps(one, w)));         /* 0..1, nearer (larger 1/w) is smaller */
        if (table) _mm_storeu_ps(fz.f, _mm_div_ps(den, w));
        for (j = 0; j < m; j++) {
            RVertex *o = &v[j];
            uint32_t offset = o->spec, xi = fbits(&o->x) & 0x7FFFFFFFu, yi = fbits(&o->y) & 0x7FFFFFFFu;
            memcpy(&o->z, &z.u[j], 4); memcpy(&o->rhw, &iw.u[j], 4);
            o->color |= alpha;
            if (out) out &= beyond(o);
            if (table) fog = (255u - fog_step(fz.u[j])) << 24;
            else if (fogmode == 1) fog = ~offset & 0xFF000000u;
            o->spec = (offset & keep) | fog;
            if (xi >= 0x44800000u || yi >= 0x44800000u || !FINITE(o->rhw) || !FINITE(o->u) || !FINITE(o->v)) bad |= !vert_near(o);
        }
    }
    return out && !g_render_noclip ? 2 : bad != 0;
}

const RFrame *render_build(const TaFrame *ta)
{
    static const int order[3] = { TA_OPAQUE, TA_PUNCH, TA_TRANS };
    int pass, i, k, nv = ta->nverts, ns = 0, fogmode = 2;
    float fogden = fog_density();
    int fogflat = fog_table_flat();
    s_frame_no++;
    { unsigned ev = s_stats.evictions, cf = s_stats.create_failures;
      memset(&s_stats, 0, sizeof s_stats);
      s_stats.evictions = ev; s_stats.create_failures = cf; }
    s_v = (RVertex *)(uintptr_t)ta->verts;           /* (one conversion per frame: ta_frame_reset follows) */
    background(&ns, &nv);
    for (pass = 0; pass < 3; pass++) {
        int pass_first = ns;
        RStrip state;                                     /* of the strip before (safe_strip may take the strip itself away) */
        const RStrip *last = 0;
        for (i = 0; i < ta->nstrips; i++) {
            const TaStrip *ts = &ta->strips[i];
            RStrip *rs;
            uint32_t isp = ts->isp, tsp = ts->tsp;
            int textured = (ts->pcw >> 3) & 1, unsafe = 0;
            if (ts->list != order[pass] || ts->count < 3 || ns >= TA_MAX_STRIPS) continue;
            rs = &s_s[ns++];
            if (last && last->gid == ts->gid) {           /* the same parameters as the strip before: the same state */
                *rs = *last;
                rs->first = ts->first; rs->count = ts->count;
                if (rs->tex) s_stats.textures_used++;
                goto vertices;
            }
            rs->gid = ts->gid;
            rs->list = ts->list;
            rs->first = ts->first; rs->count = ts->count;
            rs->tex = textured ? texture_for(ts->tcw, tsp) : 0;
            if (rs->tex) s_stats.textures_used++;
            rs->blend_src = (uint8_t)((tsp >> 29) & 7); rs->blend_dst = (uint8_t)((tsp >> 26) & 7);
            if (ts->list != TA_TRANS) { rs->blend_src = RB_ONE; rs->blend_dst = RB_ZERO; }
            rs->zfunc = zfunc(isp);
            rs->zwrite = !((isp >> 26) & 1);
            rs->cull = (uint8_t)((isp >> 27) & 3);
            rs->shading = (uint8_t)((tsp >> 6) & 3);
            rs->use_alpha = (uint8_t)((tsp >> 20) & 1);
            rs->ignore_tex_alpha = (uint8_t)((tsp >> 19) & 1);
            rs->offset = (uint8_t)((ts->pcw >> 2) & 1);
            rs->filter = (uint8_t)((tsp >> 13) & 3);
            rs->flip_u = (uint8_t)((tsp >> 18) & 1); rs->flip_v = (uint8_t)((tsp >> 17) & 1);
            rs->clamp_u = (uint8_t)((tsp >> 16) & 1); rs->clamp_v = (uint8_t)((tsp >> 15) & 1);
            rs->alpha_test = ts->list == TA_PUNCH ? (uint8_t)(PVR(0x11C) & 0xFF) : ts->list == TA_TRANS ? 1 : 0;
            {
                uint32_t fm = (tsp >> 22) & 3;
                rs->fog = fm != 2;
                rs->fog_color = (fm == 1 ? PVR(0x0B4) : PVR(0x0B0)) & 0xFFFFFFu;
                fogmode = (int)fm;
            }
        vertices:
            state = *rs; last = &state;
            unsafe = finish_verts(&s_v[ts->first], ts->count, rs, fogmode, fogflat, fogden);
            if (unsafe == 2) { ns--; continue; }
            if (unsafe && !g_render_noclip) { safe_strip(rs, &nv); if (rs->count < 3) ns--; }
        }
        if (order[pass] == TA_TRANS && !(PVR(0x098) & 1)) {
            for (i = pass_first; i < ns; i++) if (only_adds(&s_s[i])) s_s[i].zwrite = 0;      /* light hides nothing */
            sort_trans(pass_first, ns);
            merge_groups(pass_first, ns);
        } else if (order[pass] == TA_OPAQUE) merge_groups(pass_first, ns);
    }
#if !defined(_XBOX)
    if (getenv("TH_CHECK_VERTS")) {     /* report frames whose vertices reach new extremes or aren't numbers */
        static float mxy, muv, mrw; static double mover; static unsigned bad; double over = 0; int rep = 0, q, kk;
        for (i = 0; i < ns; i++) for (k = 0; k < s_s[i].count; k++) {
            const RVertex *w = &s_v[s_s[i].first + k]; const float *f = &w->x; float ax = w->x < 0 ? -w->x : w->x, ay = w->y < 0 ? -w->y : w->y, au = w->u < 0 ? -w->u : w->u, av = w->v < 0 ? -w->v : w->v;
            for (q = 0; q < 8; q++) if (q != 4 && q != 5 && !(f[q] - f[q] == 0)) { if (bad++ < 40) fprintf(stderr, "   BADVERT frame %u strip %d list %d tex %d field %d (%g %g %g %g uv %g %g)\n", (unsigned)s_frame_no, i, s_s[i].list, s_s[i].tex != 0, q, w->x, w->y, w->z, w->rhw, w->u, w->v); }
            if (ay > ax) ax = ay; if (av > au) au = av;
            if (ax > mxy * 1.3f) { mxy = ax; rep |= 1; } if (s_s[i].tex && au > muv * 1.3f) { muv = au; rep |= 2; } if (w->rhw > mrw * 1.3f) { mrw = w->rhw; rep |= 4; }
        }
        for (i = 0; i < ns; i++) for (kk = 0; kk + 2 < s_s[i].count; kk++) {   /* pixels covered, by bounding clip */
            const RVertex *w = &s_v[s_s[i].first + kk]; double x0 = 640, x1 = 0, y0 = 480, y1 = 0, ar, bx;
            for (q = 0; q < 3; q++) { if (w[q].x < x0) x0 = w[q].x; if (w[q].x > x1) x1 = w[q].x; if (w[q].y < y0) y0 = w[q].y; if (w[q].y > y1) y1 = w[q].y; }
            if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > 640) x1 = 640; if (y1 > 480) y1 = 480;
            if (x1 <= x0 || y1 <= y0) continue;
            bx = (x1 - x0) * (y1 - y0); ar = ((double)w[1].x - w[0].x) * ((double)w[2].y - w[0].y) - ((double)w[2].x - w[0].x) * ((double)w[1].y - w[0].y); ar = (ar < 0 ? -ar : ar) / 2;
            over += ar < bx ? ar : bx;
        }
        over /= 640 * 480; if (over > mover * 1.15) { mover = over; rep |= 8; }
        static unsigned mc; if (s_stats.clipped > mc) mc = s_stats.clipped, rep |= 16;
        if (rep) fprintf(stderr, "   VMAX clipped %u frame %u: |xy| %g |uv| %g rhw %g overdraw %.1f strips %d verts %d (%d)\n", mc, (unsigned)s_frame_no, mxy, muv, mrw, mover, ns, nv, rep);
    }
#endif
    s_f.v = s_v; s_f.nv = nv; s_f.s = s_s; s_f.ns = ns;
    s_f.clear_color = 0xFF000000u;
    s_f.alpha_ref = (uint8_t)(PVR(0x11C) & 0xFF);
    s_stats.strips = (unsigned)ns; s_stats.verts = (unsigned)nv;
    for (i = 0; i < TEX_CACHE; i++) if (s_tex[i].tex) { s_stats.cache_entries++; if (s_tex[i].used == s_frame_no) s_stats.frame_bytes += s_tex[i].bytes; }
    s_stats.cache_bytes = s_live_bytes;
    return &s_f;
}

/* ---- render to texture ------------------------------------------------------------ */
int render_rtt(int *w, int *h)
{
    uint32_t xc = PVR(0x068), yc = PVR(0x06C);
    int x1 = (int)((xc >> 16) & 0x7FF), y1 = (int)((yc >> 16) & 0x3FF);
    if (!(PVR(0x060) & 0x01000000u)) return 0;
    *w = x1 + 1; *h = y1 + 1;
    if (*w > 640) *w = 640;
    if (*h > 480) *h = 480;
    return *w > 0 && *h > 0;
}
void render_rtt_store(const uint32_t *argb, int pitch_px, int w, int h)
{
    uint32_t base = PVR(0x060) & 0x7FFFFFu, stride = (PVR(0x04C) & 0x1FFu) * 8u, ctrl = PVR(0x048);
    uint32_t mode = ctrl & 7, thr = (ctrl >> 8) & 0xFF, bpp = mode == 4 ? 3 : mode >= 5 ? 4 : 2;
    int x, y;
    if (!stride) stride = (uint32_t)w * bpp;
    for (y = 0; y < h; y++) {
        uint8_t *row = g_vram + ((base + (uint32_t)y * stride) & 0x7FFFFFu);
        for (x = 0; x < w; x++) {
            uint32_t c = argb[y * pitch_px + x], a = c >> 24, r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255, v;
            uint8_t *q = row + (uint32_t)x * bpp;
            if ((uint32_t)(q - g_vram) + bpp > 0x800000u) break;
            switch (mode) {
            case 0: v = (r >> 3) << 10 | (g >> 3) << 5 | b >> 3; break;                            /* 0555 */
            case 1: v = (r >> 3) << 11 | (g >> 2) << 5 | b >> 3; break;                            /* 565 */
            case 2: v = (a >> 4) << 12 | (r >> 4) << 8 | (g >> 4) << 4 | b >> 4; break;            /* 4444 */
            case 3: v = (a >= thr ? 0x8000u : 0) | (r >> 3) << 10 | (g >> 3) << 5 | b >> 3; break; /* 1555 */
            case 4: q[0] = (uint8_t)b; q[1] = (uint8_t)g; q[2] = (uint8_t)r; continue;           /* 888 */
            case 5: v = c & 0xFFFFFFu; break;                                                      /* 0888 */
            default: v = c; break;                                                                 /* 8888 */
            }
            if (bpp == 2) { q[0] = (uint8_t)v; q[1] = (uint8_t)(v >> 8); }
            else { q[0] = (uint8_t)v; q[1] = (uint8_t)(v >> 8); q[2] = (uint8_t)(v >> 16); q[3] = (uint8_t)(v >> 24); }
        }
    }
    sh4_vram_written(base, (uint32_t)h * stride);
}
