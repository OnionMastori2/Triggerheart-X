/* gallery.c - the artwork gallery of the PS2 version, from the player's own disc.
 *
 * The files are used as they are on the disc (copied by tools/enhanced/extract_enhanced.py):
 * GALLERY{E,C,F,O}.BIN hold each character's background and thumbnails, CG\CGnnnx.BIN one
 * picture each. All are "GGXArchiver1.00" archives of TIM2 images:
 *   +0 name, +16 number of files; from +32: 32-byte names; then 24-byte entries (index of
 *   the name, 1, size, packed size, 2 = LZSS, offset from the end of the table).
 * The LZSS is Okumura's (4096-byte window, starting at FEE, filled with zeros). Pictures
 * are 640 wide, 24-bit, in four or eight bands; 448 lines each, a few 672.
 *
 * The screen is composed by the CPU into the movie player's picture buffers (sdk/movie.h),
 * so the game's own renderer isn't involved. The game waits meanwhile.
 */
#include <stdlib.h>
#include <string.h>
#include "platform.h"
#include "movie.h"
#include "native.h"
#include "sh4rt.h"


#define TW 144                  /* a thumbnail's visible part (the rest is transparent) */
#define TH 96
#define COLS 4
#define ROWS 3
#define GX ((W - COLS * TW - (COLS - 1) * 6) / 2)
#define GY 74
#define SX (TW + 6)
#define SY (TH + 8)
#define MAX_THUMBS 32
#define PIC_LINES 672

/* ---- archives ------------------------------------------------------------------ */
typedef struct { int fd; long pos, end; int len, at; uint8_t buf[8192]; } In;
static int get(In *in)
{
    if (in->at == in->len) {
        long n = in->end - in->pos;
        if (n > (long)sizeof in->buf) n = sizeof in->buf;
        in->len = n > 0 ? (int)plat_file_read(in->fd, in->pos, in->buf, n) : 0;
        in->at = 0;
        if (in->len <= 0) { in->len = 0; return -1; }
        in->pos += in->len;
    }
    return in->buf[in->at++];
}
static uint32_t le(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* The table of an open archive, sorted by name (the disc's own order isn't always). Returns the number of files. */
int ggx_table(int fd, Entry *e, int max)
{
    uint8_t h[32], *t;
    int n, i;
    if (plat_file_read(fd, 0, h, 32) != 32 || memcmp(h, "GGXArchiver", 11)) return 0;
    n = (int)le(h + 16);
    if (n < 1 || n > max || !(t = (uint8_t *)malloc((size_t)n * 56))) return 0;
    if (plat_file_read(fd, 32, t, n * 56L) != n * 56L) { free(t); return 0; }
    memset(e, 0, sizeof *e * (size_t)n);
    for (i = 0; i < n; i++) {
        const uint8_t *q = t + n * 32 + i * 24;
        uint32_t k = le(q);
        if (k >= (uint32_t)n || le(q + 16) != 2) { free(t); return 0; }
        memcpy(e[k].name, t + k * 32, 31);
        e[k].size = le(q + 8); e[k].packed = le(q + 12); e[k].offset = 32 + n * 56L + (long)le(q + 20);
    }
    free(t);
    for (i = 1; i < n; i++) {
        Entry x = e[i];
        int k = i;
        for (; k > 0 && strcmp(e[k - 1].name, x.name) > 0; k--) e[k] = e[k - 1];
        e[k] = x;
    }
    return n;
}
/* Unpack up to n bytes of a file, leaving out the first `skip`. Returns the bytes given. */
long ggx_unpack(int fd, const Entry *e, uint8_t *out, long skip, long n)
{
    static In in;
    static uint8_t ring[4096];
    int r = 0xFEE, flags = 0;
    long total = 0, stop = skip + n;
    if (stop > (long)e->size) stop = (long)e->size;
    in.fd = fd; in.pos = e->offset; in.end = e->offset + (long)e->packed; in.len = in.at = 0;
    memset(ring, 0, sizeof ring);
    while (total < stop) {
        int a, b, k;
        flags >>= 1;
        if (!(flags & 0x100)) { if ((a = get(&in)) < 0) break; flags = a | 0xFF00; }
        if ((a = get(&in)) < 0) break;
        if (flags & 1) {
            ring[r] = (uint8_t)a; r = (r + 1) & 4095;
            if (total >= skip) out[total - skip] = (uint8_t)a;
            total++;
            continue;
        }
        if ((b = get(&in)) < 0) break;
        a |= (b & 0xF0) << 4;
        for (k = (b & 15) + 3; k > 0 && total < stop; k--) {
            uint8_t c = ring[a & 4095];
            a++;
            ring[r] = c; r = (r + 1) & 4095;
            if (total >= skip) out[total - skip] = c;
            total++;
        }
    }
    return total > skip ? total - skip : 0;
}

int tim_load(Tim *t, int fd, const Entry *e)
{
    const uint8_t *h;
    uint32_t img, clut, i, n;
    memset(t, 0, sizeof *t);
    if (e->size < 64 || e->size > 400000 || !(t->data = (uint8_t *)malloc(e->size))) return 0;
    h = t->data + 16;
    if (ggx_unpack(fd, e, t->data, 0, (long)e->size) != (long)e->size || memcmp(t->data, "TIM2", 4)) goto bad;
    clut = le(h + 4); img = le(h + 8); n = h[14] | h[15] << 8;
    t->w = h[20] | h[21] << 8; t->h = h[22] | h[23] << 8;
    t->bits = h[19] == 4 ? 4 : 8;
    if ((h[19] != 4 && h[19] != 5) || (h[18] & 0x3F) != 3 || n > 256 || clut < n * 4) goto bad;
    if (16u + (h[12] | h[13] << 8) + img + clut > e->size || (uint32_t)(t->w * t->h * t->bits / 8) > img) goto bad;
    t->pix = h + (h[12] | h[13] << 8);
    for (i = 0; i < n; i++) {
        const uint8_t *c = t->pix + img + 4 * i;
        uint32_t k = n == 256 && !(h[18] & 0x80) ? (i & ~0x18u) | (i & 8) << 1 | (i & 16) >> 1 : i;      /* the GS's palette order */
        uint32_t al = c[3] >= 128 ? 255 : c[3] * 2u;
        t->pal[k] = al << 24 | (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2];
    }
    return 1;
bad:
    free(t->data); t->data = 0;
    return 0;
}

/* ---- drawing -------------------------------------------------------------------- */
static uint32_t *s_scr; static int s_pitch;          /* the picture buffer being composed; pixels per line */
static uint32_t *s_page;                             /* the page without highlight (system memory: it is read back) */

uint32_t mix(uint32_t d, uint32_t s, uint32_t a)      /* a: 0-256 */
{
    uint32_t rb = ((s & 0xFF00FF) * a + (d & 0xFF00FF) * (256 - a)) >> 8, g = ((s & 0xFF00) * a + (d & 0xFF00) * (256 - a)) >> 8;
    return 0xFF000000u | (rb & 0xFF00FF) | (g & 0xFF00);
}
/* An ASCII line in the console font (12 x 24), with a shadow. */
void draw_text(uint32_t *p, int pitch, int x, int y, const char *s, uint32_t color)
{
    for (; *s; s++, x += 12) {
        uint32_t o = 0x20u + (uint32_t)(*s - 32) * 36u;
        int row, col;
        if (*s <= 32 || x < 0 || x + 13 > W) continue;
        for (row = 0; row < 24 && y + row + 1 < H; row++)
            for (col = 0; col < 12; col++) {
                int bit = row * 12 + col;
                if (!(fontrom_byte(o + (uint32_t)(bit >> 3)) & (0x80u >> (bit & 7)))) continue;
                p[(y + row + 1) * pitch + x + col + 1] = 0xFF000000u;
                p[(y + row) * pitch + x + col] = color;
            }
    }
}
static int width(const char *s) { return (int)strlen(s) * 12; }

/* ---- the gallery ------------------------------------------------------------------ */
static const struct { const char *file, *bg, *title; uint32_t color; } s_who[4] = {
    { "ENHANCED\\GALLERYE.BIN", "GALL_BG_EXE", "EXELICA",   0xFF80F0F0u },
    { "ENHANCED\\GALLERYC.BIN", "GALL_BG_CRU", "CRUELTEAR", 0xFF90B0FFu },
    { "ENHANCED\\GALLERYF.BIN", "GALL_BG_FAI", "FAINTEAR",  0xFFFF90C0u },
    { "ENHANCED\\GALLERYO.BIN", "GALL_BG_ATH", "OTHERS",    0xFFE0E0E0u } };
typedef struct { Tim bg, thumb[MAX_THUMBS]; char pic[MAX_THUMBS][8]; int n; } Set;      /* pic: "101A" */
static Set *s_set;
static uint8_t *s_pic;                               /* 640 x up to 672, 24-bit */
static int s_lines, s_parts;                         /* of the picture loaded */

static void set_free(void)
{
    int i;
    free(s_set->bg.data);
    for (i = 0; i < s_set->n; i++) free(s_set->thumb[i].data);
    memset(s_set, 0, sizeof *s_set);
}
static int set_load(int who)
{
    static Entry e[MAX_THUMBS + 8];
    int fd = plat_file_open_override(s_who[who].file), n, i;
    set_free();
    if (fd < 0) return 0;
    n = ggx_table(fd, e, MAX_THUMBS + 8);
    for (i = 0; i < n; i++) {
        if (!strncmp(e[i].name, s_who[who].bg, 11)) tim_load(&s_set->bg, fd, &e[i]);
        else if (!strncmp(e[i].name, "CG_", 3) && strstr(e[i].name, "_SAM") && s_set->n < MAX_THUMBS) {
            if (!tim_load(&s_set->thumb[s_set->n], fd, &e[i])) continue;
            memcpy(s_set->pic[s_set->n], e[i].name + 3, 4);
            s_set->n++;
        }
        music_pump();
    }
    plat_file_close(fd);
    return s_set->n > 0;
}

/* Load part `part` of a picture (two of them are two pictures in one file). */
static int pic_load(const char *id, int part)
{
    static Entry e[16];
    char name[32] = "ENHANCED\\CG\\CG";
    int fd, n, i, first, count;
    strcat(name, id); strcat(name, ".BIN");
    fd = plat_file_open_override(name);
    if (fd < 0) return 0;
    n = ggx_table(fd, e, 16);
    s_parts = n == 8 ? 2 : 1;
    count = n / s_parts; first = part * count;
    s_lines = 0;
    for (i = first; i < first + count; i++) {
        uint8_t h[48];
        int lines;
        if (ggx_unpack(fd, &e[i], h, 16, 48) != 48) break;
        lines = h[22] | h[23] << 8;
        if (h[19] != 2 || (h[20] | h[21] << 8) != W || s_lines + lines > PIC_LINES) break;     /* 24-bit, 640 wide */
        if (ggx_unpack(fd, &e[i], s_pic + s_lines * W * 3, 16 + (h[12] | h[13] << 8), (long)lines * W * 3) != (long)lines * W * 3) break;
        s_lines += lines;
        music_pump();
    }
    plat_file_close(fd);
    return i == first + count && s_lines > 0;
}

static int s_slot;
static int begin(void)
{
    int pitch;
    s_scr = (uint32_t *)plat_movie_lock(s_slot, &pitch);
    s_pitch = pitch / 4;
    return s_scr != 0;
}
static void end(void)
{
    plat_movie_unlock(s_slot);
    plat_movie_show(s_slot, 0, H);
    s_slot ^= 1;
}

static void compose_page(int who, int top)          /* into s_page: everything but the highlight */
{
    const Tim *b = &s_set->bg;
    char num[24];
    int x, y, i;
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            int c = 0;
            if (b->data && x < b->w && y < b->h) { int o = y * b->w + x; c = b->bits == 4 ? (o & 1 ? b->pix[o >> 1] >> 4 : b->pix[o >> 1] & 15) : b->pix[o]; }
            s_page[y * W + x] = 0xFF000000u | (b->data ? b->pal[c] : 0x101830u);
        }
    for (i = 0; i < COLS * ROWS && top * COLS + i < s_set->n; i++) {
        const Tim *t = &s_set->thumb[top * COLS + i];
        int x0 = GX + i % COLS * SX, y0 = GY + i / COLS * SY;
        for (y = 0; y < TH && y < t->h; y++)
            for (x = 0; x < TW && x < t->w; x++) {
                uint32_t c = t->pal[t->pix[y * t->w + x]], a = c >> 24;
                uint32_t *d = &s_page[(y0 + y) * W + x0 + x];
                if (a == 255) *d = c; else if (a) *d = mix(*d, c, a + 1);
            }
    }
    draw_text(s_page, W, 40, 46, s_who[who].title, s_who[who].color);
    draw_text(s_page, W, W - 40 - width("L/R: CHARACTER"), 46, "L/R: CHARACTER", 0xFFC0C0C0u);
    draw_text(s_page, W, 40, 398, "A: VIEW  B: EXIT", 0xFFC0C0C0u);
    i = (s_set->n + COLS * ROWS - 1) / (COLS * ROWS);
    if (i > 1) {
        strcpy(num, "PAGE 0/0"); num[5] = (char)('1' + top / ROWS); num[7] = (char)('0' + i);
        draw_text(s_page, W, W - 40 - width(num), 398, num, 0xFFC0C0C0u);
    }
}
static void draw_page(int cur, int top, unsigned tick)
{
    int x0 = GX + cur % COLS * SX - 3, y0 = GY + (cur / COLS - top) * SY - 3, x, y;
    uint32_t pulse = tick % 32 < 16 ? tick % 32 : 31 - tick % 32, c = mix(0xFFFFA030u, 0xFFFFFFFFu, pulse * 16);
    if (!begin()) return;
    for (y = 0; y < H; y++) memcpy(s_scr + y * s_pitch, s_page + y * W, W * 4);
    for (y = 0; y < TH + 6; y++)
        for (x = 0; x < TW + 6; x++)
            if (x < 3 || y < 3 || x >= TW + 3 || y >= TH + 3) s_scr[(y0 + y) * s_pitch + x0 + x] = c;
    end();
}
static void draw_pic(int scroll, int fade)          /* fade 0-256 */
{
    int top = s_lines < H ? (H - s_lines) / 2 : 0, x, y;
    if (!begin()) return;
    for (y = 0; y < H; y++) {
        uint32_t *d = s_scr + y * s_pitch;
        int l = y - top + scroll;
        if (l < 0 || l >= s_lines || !fade) { for (x = 0; x < W; x++) d[x] = 0xFF000000u; continue; }
        {
            const uint8_t *q = s_pic + l * W * 3;
            if (fade >= 256) for (x = 0; x < W; x++, q += 3) d[x] = 0xFF000000u | (uint32_t)q[0] << 16 | (uint32_t)q[1] << 8 | q[2];
            else for (x = 0; x < W; x++, q += 3) d[x] = mix(0xFF000000u, (uint32_t)q[0] << 16 | (uint32_t)q[1] << 8 | q[2], (uint32_t)fade);
        }
    }
    end();
}

/* ---- input ---- PlatPad bits; the stick counts as the D-pad, the triggers as L and R */
unsigned g_pad_held; static unsigned s_repeat;
unsigned pad_pressed(void)
{
    unsigned now = 0, hit, dirs = P_UP | P_DOWN | P_LEFT | P_RIGHT;
    int port;
    for (port = 0; port < 4; port++) {
        PlatPad p;
        plat_pad_read(port, &p);
        now |= p.buttons & (P_A | P_B | P_START | P_UP | P_DOWN | P_LEFT | P_RIGHT);
        if (port) continue;
        if (p.x < 0x40) now |= P_LEFT; else if (p.x > 0xC0) now |= P_RIGHT;
        if (p.y < 0x40) now |= P_UP; else if (p.y > 0xC0) now |= P_DOWN;
        if (p.ltrig > 0x60) now |= P_L;
        if (p.rtrig > 0x60) now |= P_R;
    }
    hit = now & ~g_pad_held;
    if (now & dirs && (now & dirs) == (g_pad_held & dirs)) { if (++s_repeat > 24 && s_repeat % 6 == 0) hit |= now & dirs; }
    else s_repeat = 0;
    g_pad_held = now;
    return hit;
}

/* Look at pictures from number cur on; returns the one left at. */
static int view(int cur)
{
    int part = 0, scroll = 0, k, ok, still;
load:
    ok = pic_load(s_set->pic[cur], part);
    if (!ok) { memset(s_pic, 0, W * H * 3); s_lines = H; s_parts = 1; }
    scroll = 0;
    still = 0;
    for (k = 64; k <= 256; k += 64) { draw_pic(0, k); plat_wait_vblank(); }
    for (;;) {
        unsigned hit = pad_pressed(), d = g_pad_held;
        int max = s_lines > H ? s_lines - H : 0, old = scroll;
        music_pump();
        if (hit & (P_B | P_START)) return cur;
        if (hit & (P_RIGHT | P_A | P_R)) {
            if (part + 1 < s_parts) part++; else { part = 0; cur = (cur + 1) % s_set->n; }
            goto load;
        }
        if (hit & (P_LEFT | P_L)) {
            if (part) part--; else cur = (cur + s_set->n - 1) % s_set->n;
            goto load;
        }
        if (d & P_DOWN && scroll < max) scroll += 4;        /* the tall pictures */
        if (d & P_UP && scroll > 0) scroll -= 4;
        if (scroll > max) scroll = max;
        if (scroll != old || ++still >= 30) { draw_pic(scroll, 256); still = 0; }      /* now and then: the freeze check wants pictures */
        plat_wait_vblank();
    }
}

int gallery_available(void)
{
    int fd = plat_file_open_override(s_who[0].file);
    if (fd < 0) return 0;
    plat_file_close(fd);
    return 1;
}

void gallery_run(void)
{
    int who = 0, cur = 0, top = 0, dirty = 1, slots = 0;
    unsigned tick = 0;
#if !defined(_XBOX)
    if (getenv("TH_SCENE")) {                               /* test host: TH_SCENE=EXE/ST1_OP plays that instead */
        char who[8] = "EXE"; const char *q = getenv("TH_SCENE");
        memcpy(who, q, 3); scene_play(who, q + 4); return;
    }
#endif
    s_slot = 0;
    g_pad_held = ~0u; s_repeat = 0;                             /* what is held now doesn't count */
    render_trim(4ul << 20);                                 /* the game's cached textures make room */
    s_set = (Set *)calloc(1, sizeof *s_set);
    s_pic = (uint8_t *)malloc(W * PIC_LINES * 3);
    s_page = (uint32_t *)malloc(W * H * 4);
    music_open("ENHANCED\\GALLERY.ADX");
    if (s_set && s_pic && s_page && (slots = plat_movie_open(W, H, 2)) == 2 && set_load(who))
        for (;; tick++) {
            unsigned hit = pad_pressed();
            music_pump();
            if (hit & (P_B | P_START)) break;
            if (hit & (P_L | P_R)) {
                do who = (who + (hit & P_R ? 1 : 3)) % 4; while (!set_load(who));      /* a set that can't be read is passed over */
                cur = 0; dirty = 1;
            }
            if (hit & P_LEFT && cur > 0) cur--;
            if (hit & P_RIGHT && cur + 1 < s_set->n) cur++;
            if (hit & P_UP && cur >= COLS) cur -= COLS;
            if (hit & P_DOWN) { if (cur + COLS < s_set->n) cur += COLS; else if (cur / COLS < (s_set->n - 1) / COLS) cur = s_set->n - 1; }
            if (hit & P_A) { cur = view(cur); dirty = 1; }
            if (cur / COLS / ROWS * ROWS != top) { top = cur / COLS / ROWS * ROWS; dirty = 1; }
            if (dirty) { compose_page(who, top); dirty = 0; tick = 0; draw_page(cur, top, tick); }
            else if (hit || tick % 4 == 0) draw_page(cur, top, tick);
            plat_wait_vblank();
        }
    for (tick = 0; tick < 120 && g_pad_held && g_pad_held != ~0u; tick++) { pad_pressed(); music_pump(); plat_wait_vblank(); }      /* the game mustn't see the B */
    if (slots > 0) plat_movie_close();
    music_close();
    if (s_set) set_free();
    free(s_set); free(s_pic); free(s_page);
    s_set = 0; s_pic = 0; s_page = 0;
}
