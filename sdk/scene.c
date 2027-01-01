/* scene.c - plays the PS2 version's story scenes, from the player's own disc.
 *
 * ENHANCED\SCENE\<who>\<name>.SCN is made by tools/enhanced/scenes.py: the disc's script,
 * font sheet, voices, effects and pictures in one file, looked up by the numbers the script
 * uses. The script is Shift-JIS text with commands in <>; "\" on a line of its own ends a
 * page. The commands, places, sizes and speeds here follow the PS2 program's own player
 * (322290 and what it calls). FACES.BIN is the disc's archive of portraits.
 *
 * English: ENHANCED\SCENE\<who>\<name>.TXT under data\xbox\en, one line per page that has
 * text: "Name|text|text|..." with one field per piece of text of the page (a piece ends at
 * a command or a line's end). Without that file the page is shown in Japanese.
 *
 * Like the gallery this is composed by the CPU into the movie player's picture buffers
 * while the game waits. Needs about 7 MB while it runs.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "platform.h"
#include "movie.h"
#include "native.h"

extern int g_alt;                       /* 1 = English */
#define TOP 16                          /* the PS2's 448 lines, centred */
#define PIECES 16
#define SPRITES 24
#define CELLS 512
#define WIN_Y (TOP + 292)               /* the text window */
#define WIN_H 148

typedef struct { char type; int num; long offset; uint32_t size, packed; } Item;
typedef struct { int num, w, h, used; uint8_t *rgb; } Piece;     /* a picture, 24-bit */
typedef struct { int piece, color, slot, x, y, a, out, wait, dist, speed, total; } Sprite;   /* a: 0-16; piece -1: plain color */
typedef struct { short x, y; int born; unsigned short glyph; char name; } Cell;      /* glyph: of the font sheet, or 0x8000 | ASCII */

typedef struct {
    int fd;
    const char *who;
    Item *item; int items;
    uint8_t *script, *list, *english;   /* zero-terminated */
    Entry face[80]; int faces, face_fd;
    Tim font, portrait, mark; int font_cols, font_n; const uint8_t *font_chars;
    Piece piece[PIECES];
    Sprite sprite[SPRITES]; int sprites;
    uint32_t *base; int dirty;          /* the pictures, composed */
    Cell cell[CELLS]; int cells;
    /* the page */
    const uint8_t *p;                   /* where reading goes on; 0 = the scene is over */
    int col, line, name_done, has_line; /* writing position */
    const char *en, *en_next;           /* this page's English fields */
    int now, seg, count, delay;         /* frames; when this stretch of text began; letters in it */
    int page_done, waiting, window, automatic, by_itself, flash, face_half, face_a;
} Scene;
static Scene *s;

/* ---- files ---------------------------------------------------------------------- */
static const Item *find(char type, int num)
{
    int i;
    for (i = 0; i < s->items; i++) if (s->item[i].type == type && s->item[i].num == num) return &s->item[i];
    return 0;
}
static uint8_t *load(const Item *it, long *len)              /* with a zero after it */
{
    uint8_t *d;
    Entry e;
    long n;
    if (!it || !(d = (uint8_t *)malloc(it->size + 1))) return 0;
    if (it->packed) { e.size = it->size; e.packed = it->packed; e.offset = it->offset; n = ggx_unpack(s->fd, &e, d, 0, (long)it->size); }
    else n = plat_file_read(s->fd, it->offset, d, (long)it->size);
    if (n != (long)it->size) { free(d); return 0; }
    d[n] = 0;
    if (len) *len = n;
    return d;
}
static uint8_t *load_text(const char *who, const char *name)
{
    char path[64] = "ENHANCED\\SCENE\\";
    uint8_t *d = 0;
    int fd;
    strcat(path, who); strcat(path, "\\"); strcat(path, name); strcat(path, ".TXT");
    fd = plat_file_open_override(path);
    if (fd >= 0) {
        long n = plat_file_size(fd);
        if (n > 0 && n < 200000 && (d = (uint8_t *)malloc((size_t)n + 1))) { if (plat_file_read(fd, 0, d, n) == n) d[n] = 0; else { free(d); d = 0; } }
        plat_file_close(fd);
    }
    return d;
}

/* ---- sound ------------------------------------------------------------------------ */
static void play(int which, char type, int num)
{
    long len;
    uint8_t *d = load(find(type, num), &len);
    if (d) clip_start(which, d, len);
}
static void music(const char *name)
{
    char path[64] = "ENHANCED\\SCENE\\";
    strcat(path, name); strcat(path, ".ADX");
    music_close(); g_music_volume = 256;
    music_open(path);
}

/* ---- pictures ---------------------------------------------------------------------- */
static int piece_used(int k)
{
    int i;
    for (i = 0; i < s->sprites; i++) if (s->sprite[i].piece == k) return 1;
    return 0;
}
static int piece_load(int num, int ahead)
{
    const Item *it = find('P', num);
    int i, k = -1, w, h, y, kind;
    uint8_t head[48], *row, *d;
    long at, bytes;
    Entry e;
    if (!it) return -1;
    for (i = 0; i < PIECES; i++) if (s->piece[i].rgb && s->piece[i].num == num) { s->piece[i].used = s->now; return i; }
    for (i = 0; i < PIECES; i++) {                      /* a free place, or the longest unused */
        if (!s->piece[i].rgb) { k = i; break; }
        if (!piece_used(i) && (k < 0 || s->piece[i].used < s->piece[k].used)) k = i;
    }
    if (k < 0) return -1;
    if (s->piece[k].rgb && ahead && s->now - s->piece[k].used < 30) return -1;
    free(s->piece[k].rgb); s->piece[k].rgb = 0;
    e.size = it->size; e.packed = it->packed; e.offset = it->offset;
    if (!it->packed || ggx_unpack(s->fd, &e, head, 16, 48) != 48) return -1;
    w = head[20] | head[21] << 8; h = head[22] | head[23] << 8; kind = head[19];
    if (w != W || h < 1 || h > 896) return -1;
    if (kind == 5) {                                    /* 256 colours */
        Tim t;
        if (!tim_load(&t, s->fd, &e)) return -1;
        if ((d = (uint8_t *)malloc((size_t)(w * h * 3))) != 0)
            for (i = 0; i < w * h; i++) { uint32_t c = t.pal[t.pix[i]]; d[3 * i] = (uint8_t)(c >> 16); d[3 * i + 1] = (uint8_t)(c >> 8); d[3 * i + 2] = (uint8_t)c; }
        free(t.data);
    } else {
        int bpp = kind == 3 ? 4 : 3;
        if (kind != 3 && kind != 2) return -1;
        at = 16 + (head[12] | head[13] << 8); bytes = (long)w * h * bpp;
        if (!(d = (uint8_t *)malloc((size_t)bytes))) return -1;
        if (ggx_unpack(s->fd, &e, d, at, bytes) != bytes) { free(d); return -1; }
        if (bpp == 4) {
            for (y = 0, row = d; y < w * h; y++, row += 3) { const uint8_t *q = d + 4 * y; uint8_t r = q[0], g = q[1], b = q[2]; row[0] = r; row[1] = g; row[2] = b; }
            row = (uint8_t *)realloc(d, (size_t)(w * h * 3));
            if (row) d = row;
        }
    }
    if (!d) return -1;
    s->piece[k].num = num; s->piece[k].w = w; s->piece[k].h = h; s->piece[k].used = s->now; s->piece[k].rgb = d;
    return k;
}
static void fade_slots(int from, int to)
{
    int i;
    for (i = 0; i < s->sprites; i++) if (s->sprite[i].slot >= from && s->sprite[i].slot < to) s->sprite[i].out = 1;
}
static Sprite *sprite(int slot, int piece, int x, int y)
{
    Sprite *q;
    fade_slots(slot, slot + 1);
    if (s->sprites == SPRITES) { memmove(s->sprite, s->sprite + 1, sizeof *s->sprite * (SPRITES - 1)); s->sprites--; }
    q = &s->sprite[s->sprites++];
    memset(q, 0, sizeof *q);
    q->slot = slot; q->piece = piece; q->x = x; q->y = y;
    s->dirty = 1;
    return q;
}
/* A picture that moves up by dist: at once when fast, else after it has faded in (31DD80,
 * 31DF90, 31E240 of the PS2 program). A tall picture comes in pieces, the lower ones later
 * in the script: they join the ones already moving, or they would slide over them. */
static void scroll(int slot, int piece, int x, int y, int dist, int speed)
{
    Sprite *q = sprite(slot, piece, x, y);
    int i, n = (int)(q - s->sprite);
    q->total = q->dist = dist;
    q->speed = speed == 1 ? 2 : speed ? speed : 1;
    q->wait = speed == 1 ? 150 : speed == 8 ? 0 : 67;
    for (i = 0; i < n; i++) {
        const Sprite *o = &s->sprite[i];
        if (!o->out && o->total == dist && o->speed == q->speed && o->slot != slot) {
            q->wait = o->wait; q->dist = o->dist; q->y -= dist - o->dist;
            break;
        }
    }
}
static void plain(int color) { Sprite *q; fade_slots(0, 8); q = sprite(0, -1, 0, 0); q->color = color; }

static void step_sprites(void)
{
    int i, j;
    for (i = j = 0; i < s->sprites; i++) {
        Sprite *q = &s->sprite[i];
        int full = 0, k;
        if (q->a < 16 && !q->out) { q->a++; s->dirty = 1; }
        if (q->out) {
            /* behind something opaque that covers it: gone at once; else fade */
            for (k = i + 1; k < s->sprites; k++) if ((s->sprite[k].slot == q->slot || s->sprite[k].piece < 0) && !s->sprite[k].out) full = s->sprite[k].a;
            if (full == 16) q->a = 0;
            else if (!full && q->a > 0) q->a--;
            s->dirty = 1;
            if (q->a <= 0) continue;
        }
        if (q->dist > 0 && --q->wait < 0) { int d = q->speed < q->dist ? q->speed : q->dist; q->y -= d; q->dist -= d; s->dirty = 1; }
        if (j != i) s->sprite[j] = *q;
        j++;
    }
    s->sprites = j;
}
static void compose(void)                       /* the pictures into s->base */
{
    int y, i, x;
    for (y = 0; y < H; y++) {
        uint32_t *d = s->base + y * W;
        int first = 0;
        for (i = s->sprites - 1; i > 0; i--) {              /* the topmost one that hides the rest */
            const Sprite *q = &s->sprite[i];
            int l = y - TOP - q->y;
            if (q->a == 16 && (q->piece < 0 || (l >= 0 && l < s->piece[q->piece].h))) { first = i; break; }
        }
        for (x = 0; x < W; x++) d[x] = 0xFF000000u;
        if (y < TOP || y >= TOP + 448) continue;
        for (i = first; i < s->sprites; i++) {
            const Sprite *q = &s->sprite[i];
            uint32_t a = (uint32_t)q->a * 16;
            int l = y - TOP - q->y;
            if (q->piece < 0) { for (x = 0; x < W; x++) d[x] = mix(d[x], (uint32_t)q->color, a); continue; }
            if (l < 0 || l >= s->piece[q->piece].h) continue;
            {
                const uint8_t *c = s->piece[q->piece].rgb + l * W * 3;
                if (a == 256) for (x = 0; x < W; x++, c += 3) d[x] = 0xFF000000u | (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2];
                else for (x = 0; x < W; x++, c += 3) d[x] = mix(d[x], (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2], a);
            }
        }
    }
    s->dirty = 0;
}

/* ---- portraits ---- two to a file: FACE_EXE 005 is the right half of CUT_EF02 */
static int entry(Tim *t, const char *name)
{
    int i;
    free(t->data); t->data = 0;
    for (i = 0; i < s->faces; i++) if (!strcmp(s->face[i].name, name)) return tim_load(t, s->face_fd, &s->face[i]);
    return 0;
}
/* The guests' are in archives of their own (tools/enhanced/story.py): one to a file, P00.TM2 and on. */
int guest_face(Tim *t, char who, int num)               /* who: 'O' Onion Mastori, 'N' Niigi */
{
    Entry e[16];
    char name[] = "P00.TM2";
    int i, n, ok = 0, fd = plat_file_open_override(who == 'O' ? "ENHANCED\\SCENE\\ONI.BIN" : "ENHANCED\\SCENE\\NII.BIN");
    if (fd < 0) return 0;
    name[1] = (char)('0' + num / 10); name[2] = (char)('0' + num % 10);
    n = ggx_table(fd, e, 16);
    for (i = 0; i < n; i++) if (!strcmp(e[i].name, name)) ok = tim_load(t, fd, &e[i]) && t->bits == 8 && t->w == 64 && t->h == 128;
    plat_file_close(fd);
    return ok;
}
static void face(const char *tag, int num)
{
    static const char *const kind[][2] = { { "FACE_EXE", "EXE\\CUT_EF" }, { "FACE_CRU", "CRU\\CUT_CF" }, { "FACE_FAI", "OFAI\\CUT_OF" }, { "FACE_IMI", "FAI\\CUT_FF" },
        { "FACE_NEW", "OTHER\\CUT_NF" }, { "FACE_END_EXE", "EXE\\CUT_EFE" }, { "FACE_END_CRU", "CRU\\CUT_CFE" } };
    char name[32];
    int i;
    if (!strcmp(tag, "FACE_ONI") || !strcmp(tag, "FACE_NII")) {
        free(s->portrait.data); s->portrait.data = 0;
        if (!guest_face(&s->portrait, tag[5], num)) { free(s->portrait.data); s->portrait.data = 0; }
        s->face_half = 0; s->face_a = 0;
        return;
    }
    for (i = 0; i < 7; i++) if (!strcmp(tag, kind[i][0])) {
        strcpy(name, kind[i][1]);
        i = (int)strlen(name);
        name[i] = (char)('0' + num / 20); name[i + 1] = (char)('0' + num / 2 % 10); name[i + 2] = 0;
        strcat(name, ".TM2");
        entry(&s->portrait, name);
        s->face_half = num & 1; s->face_a = 0;
        return;
    }
}

/* ---- text ---- */
static void letter(int glyph, int name)
{
    Cell *c;
    int wide = glyph & 0x8000 ? 12 : 20;
    if (s->cells == CELLS) return;
    c = &s->cell[s->cells++];
    c->glyph = (unsigned short)glyph; c->name = (char)name;
    if (name) { c->x = (short)(92 + wide * s->col); c->y = TOP + 300; }
    else { c->x = (short)(88 + wide * s->col); c->y = (short)(TOP + 328 + 25 * s->line); }
    s->col++;
    c->born = s->seg + s->count++ * s->delay;
}
/* One field of the English page, wrapped at the window's edge. */
static void english(const char *t, int len, int name)
{
    int i = 0;
    if (!name && s->has_line && len && s->col) s->col++;     /* a space after the piece before */
    while (i < len) {
        int n = 0;
        while (i + n < len && t[i + n] != ' ') n++;
        if (!name && s->col + n > 44 && s->col) { s->col = 0; s->line++; }
        while (n--) letter(0x8000 | (unsigned char)t[i++], name);
        while (i < len && t[i] == ' ') { i++; if (s->col) s->col++; }
    }
    if (!name) s->has_line = 1;
}
static int glyph_of(const uint8_t *c)
{
    int i;
    for (i = 0; i < s->font_n && s->font_chars[2 * i]; i++) if (s->font_chars[2 * i] == c[0] && s->font_chars[2 * i + 1] == c[1]) return i;
    return -1;
}
static int lead(int c) { return (c >= 0x81 && c < 0xA0) || (c >= 0xE0 && c < 0xFD); }

/* A piece of text: up to a command, a line's end or a page's end. */
static const uint8_t *piece_of_text(const uint8_t *p)
{
    int name = !s->name_done && p[0] == 0x81 && p[1] == 0x79;       /* the bracket names start with */
    const uint8_t *q = p;
    while (*q && *q != '<' && *q != '\r' && *q != '\n' && *q != '\\') q += lead(*q) && q[1] ? 2 : 1;
    if (s->en) {
        if (name || s->name_done || *s->en == '|') {
            const char *e = s->en;
            if (!name && !s->name_done && *e == '|') { e++; s->name_done = 1; }     /* a page without a name */
            s->en = e;
            while (*e && *e != '|' && *e != '\r' && *e != '\n') e++;
            english(s->en, (int)(e - s->en), name);
            s->en = *e == '|' ? e + 1 : e;
        }
        if (name) { s->name_done = 1; s->col = s->line = 0; }
        return q;
    }
    for (; p < q; p += lead(*p) ? 2 : 1) {
        int g;
        if (!lead(*p)) continue;
        if (s->col >= 27 && !name && !(p[0] == 0x81 && (p[1] == 0x41 || p[1] == 0x42))) { s->col = 0; s->line++; }   /* a comma or full stop may stick out */
        g = glyph_of(p);
        if (g >= 0) letter(g, name); else s->col++;
    }
    if (name) { s->name_done = 1; s->col = 0; s->line = -1; }
    return q;
}

/* ---- the script ---- */
static int is(const char *tag, const char *w) { return !strcmp(tag, w); }

/* Read on until something must be waited for, or the page's end. fast: wait for nothing. */
static void run(int fast)
{
    const uint8_t *p = s->p;
    s->seg = s->now; s->count = 0;
    s->delay = fast ? 0 : s->en ? 1 : 2;
    if (!p) return;
    while (*p) {
        char tag[24];
        int arg[5] = { 0, 0, 0, 0, 0 }, n = 0, i;
        const uint8_t *start = p;
        if (*p == '\\') { p++; s->p = *p ? p : 0; s->page_done = 1; return; }
        if (*p == '\n') { p++; if (!s->en) { s->col = 0; if (s->line < 0 || (s->cells && !s->cell[s->cells - 1].name)) s->line++; } continue; }
        if (*p == '\r') { p++; continue; }
        if (*p != '<') { p = piece_of_text(p); continue; }
        for (p++, i = 0; *p && *p != '>' && *p != ' '; p++) if (i < 23) tag[i++] = (char)*p;
        tag[i] = 0;
        while (*p == ' ') {
            while (*p == ' ') p++;
            if (*p >= '0' && *p <= '9' && n < 5) { while (*p >= '0' && *p <= '9') arg[n] = arg[n] * 10 + *p++ - '0'; n++; }
            else while (*p && *p != ' ' && *p != '>') p++;
        }
        if (*p == '>') p++;
        if (is(tag, "VOICE") || is(tag, "VOICE_WAIT") || is(tag, "SE_WAIT") || is(tag, "SE_LONGWAIT")) {
            if (!fast && s->waiting) { s->p = start; return; }      /* the one before has to finish */
            if (!n) continue;
            if (tag[0] == 'V') play(CLIP_VOICE, 'V', arg[0]); else play(CLIP_SE, 'S', arg[0]);
            s->waiting = tag[0] == 'V' ? 1 : 2;
        }
        else if (is(tag, "SE")) play(CLIP_SE, 'S', arg[0]);
        else if (is(tag, "STOP_SE")) clip_stop(CLIP_SE);
        else if (!strncmp(tag, "FACE_", 5)) face(tag, arg[0]);
        else if (tag[0] == 'C' && tag[1] == 'G' && tag[2] >= '1' && tag[2] <= '8') {
            int k = piece_load(arg[0], 0);
            if (k >= 0) sprite(tag[2] - '1', k, arg[1], arg[2]);
        }
        else if (!strncmp(tag, "SCROLL", 6)) {
            int k = piece_load(arg[0], 0);
            if (k >= 0) scroll((tag[6] - '1') & 7, k, arg[1], arg[2], arg[3], arg[4]);
        }
        else if (is(tag, "DELETE_CG")) fade_slots(arg[0] * 4 - 4, arg[0] * 4);
        else if (is(tag, "BLACK") || is(tag, "BLACK2")) plain(0);
        else if (is(tag, "WHITE")) plain(0xFFFFFF);
        else if (is(tag, "FLASH")) { fade_slots(0, 8); s->flash = 24; }
        else if (is(tag, "SMALL_FLASH")) s->flash = 12;
        else if (is(tag, "CLEAR_WINDOW")) s->window = 0;
        else if (is(tag, "RETURN_WINDOW")) s->window = 1;
        else if (is(tag, "WAIT")) s->count += arg[0];
        else if (is(tag, "AUTO_SKIP")) { s->automatic = arg[0]; s->by_itself = 1; }
        else if (is(tag, "STOP_BGM")) music("");
        else if (is(tag, "BGM_FOURTH")) g_music_volume = 64;
        else if (!strncmp(tag, "EXE_", 4)) music(tag);
        else if (is(tag, "END")) { s->p = 0; s->page_done = 1; return; }
        /* LOAD_CGn, RELEASE_CGn: pictures are kept and read ahead here on their own; GALLERY: all open */
    }
    s->p = 0; s->page_done = 1;
}
/* Has the page (what is left of the script's current one) any text, for the English lines? */
static int page_has_text(const uint8_t *p)
{
    while (*p && *p != '\\') {
        if (*p == '<') { if (!strncmp((const char *)p, "<END>", 5)) return 0; while (*p && *p != '>') p++; if (*p) p++; }
        else if (*p == '\r' || *p == '\n') p++;
        else return 1;
    }
    return 0;
}
static void new_page(void)
{
    s->cells = 0; s->col = s->line = s->name_done = s->has_line = 0;
    s->page_done = 0; s->waiting = 0; s->window = 1; s->automatic = s->by_itself = 0;
    free(s->portrait.data); s->portrait.data = 0;
    s->en = 0;
    if (s->en_next && page_has_text(s->p)) {
        while (*s->en_next == '#' || *s->en_next == '\r' || *s->en_next == '\n') {         /* comments, empty lines */
            while (*s->en_next && *s->en_next != '\n') s->en_next++;
            if (*s->en_next) s->en_next++;
        }
        if (*s->en_next) {
            s->en = s->en_next;
            while (*s->en_next && *s->en_next != '\n') s->en_next++;
            if (*s->en_next) s->en_next++;
        }
    }
    run(0);
}
/* Read one of the pictures ahead while nothing else is going on. */
static int next_picture(void)
{
    const uint8_t *p = s->p;
    int pages = 0, found = 0;
    for (; p && *p && pages < 6 && found < 8; p += lead(*p) && p[1] ? 2 : 1) {
        if (*p == '\\') pages++;
        if (*p == '<' && ((p[1] == 'C' && p[2] == 'G' && p[4] == ' ') || !strncmp((const char *)p, "<SCROLL", 7))) {
            int n = 0, i;
            const uint8_t *q = p;
            while (*q != ' ' && *q) q++;
            for (q++; *q >= '0' && *q <= '9'; q++) n = n * 10 + *q - '0';
            found++;
            for (i = 0; i < PIECES; i++) if (s->piece[i].rgb && s->piece[i].num == n) { s->piece[i].used = s->now; break; }
            if (i == PIECES) { piece_load(n, 1); return 1; }
        }
    }
    return 0;
}

/* ---- the screen ---- */
static void put(uint32_t *d, int pitch, const Tim *t, int sx, int sy, int w, int h, int x, int y, int a)     /* a: 0-16 */
{
    int i, j;
    if (!t->data) return;
    for (j = 0; j < h && sy + j < t->h && y + j < H; j++)
        for (i = 0; i < w && sx + i < t->w && x + i < W; i++) {
            int o = (sy + j) * t->w + sx + i, c = t->bits == 4 ? (o & 1 ? t->pix[o >> 1] >> 4 : t->pix[o >> 1] & 15) : t->pix[o];
            uint32_t v = t->pal[c], al = (v >> 24) * (uint32_t)a / 16;
            if (al) d[(y + j) * pitch + x + i] = mix(d[(y + j) * pitch + x + i], v, al + (al >> 7));
        }
}
static uint32_t *s_work;                        /* composed here: the picture buffers are slow to read */
static int s_slot;
static void draw(int fade)                      /* fade: 0-256 of the whole screen */
{
    int x, y, i, pitch;
    uint32_t *d = s_work, *o;
    if (s->dirty) compose();
    memcpy(d, s->base, W * H * 4);
    if (s->flash > 0) for (i = 0; i < W * 448; i++) d[W * TOP + i] = mix(d[W * TOP + i], 0xFFFFFF, (uint32_t)(s->flash > 16 ? 256 : s->flash * 16));
    if (s->window && (s->cells || s->portrait.data)) {
        for (y = WIN_Y; y < WIN_Y + WIN_H; y++)
            for (x = 8; x < W - 8; x++) {
                int e = y - WIN_Y < WIN_Y + WIN_H - 1 - y ? y - WIN_Y : WIN_Y + WIN_H - 1 - y;
                d[y * W + x] = mix(d[y * W + x], e < 1 || x < 9 || x > W - 10 ? 0xA0B0E0 : 0x080818, e < 1 || x < 9 || x > W - 10 ? 150 : 168);
            }
        if (s->portrait.data) {
            int a = s->face_a < 16 ? s->face_a : 16;
            put(d, W, &s->portrait, s->face_half * 64, 0, 64, 128, 16, WIN_Y + 10, a);
        }
        for (i = 0; i < s->cells; i++) {
            const Cell *c = &s->cell[i];
            int a = s->now - c->born + 1;
            if (a < 1) continue;
            if (a > 8) a = 8;
            if (c->glyph & 0x8000) { char t[2]; t[0] = (char)(c->glyph & 0x7F); t[1] = 0; if (a >= 4) draw_text(d, W, c->x, c->y, t, c->name ? 0xFFA0F0FFu : 0xFFFFFFFFu); }
            else {
                int g = c->glyph, gx = g % s->font_cols * 20, gy = g / s->font_cols * 22;
                /* shadow: the same letter in black, a pixel off */
                { Tim t = s->font; int k; for (k = 0; k < 16; k++) t.pal[k] &= 0xFF000000u; put(d, W, &t, gx, gy, 20, 22, c->x + 1, c->y + 1, a * 2); }
                { Tim t = s->font; int k; if (c->name) for (k = 0; k < 16; k++) t.pal[k] = (t.pal[k] & 0xFF000000u) | 0xA0F0FF; put(d, W, &t, gx, gy, 20, 22, c->x, c->y, a * 2); }
            }
        }
        if (s->page_done && !s->by_itself && !clip_playing(CLIP_VOICE)) put(d, W, &s->mark, 0, 0, 32, 32, 596, WIN_Y + WIN_H - 34 + (s->now / 8 % 4 == 3 ? 1 : s->now / 8 % 4), 16);
    }
    if (!(o = (uint32_t *)plat_movie_lock(s_slot, &pitch))) return;
    for (y = 0; y < H; y++) {
        uint32_t *q = o + y * (pitch / 4), *r = d + y * W;
        if (fade >= 256) memcpy(q, r, W * 4); else for (x = 0; x < W; x++) q[x] = mix(0xFF000000u, r[x], (uint32_t)fade);
    }
    plat_movie_unlock(s_slot);
    plat_movie_show(s_slot, 0, H);
    s_slot ^= 1;
}

/* Letters still to come on this page? */
static int typing(void) { return s->cells && s->cell[s->cells - 1].born > s->now; }

static int s_skipped;
static void loop(void)
{
    int fade = 0, over = 0;
    s->p = s->script;
    new_page();
    for (;;) {
        unsigned hit = pad_pressed();
        s->now++;
        if (s->flash) s->flash--;
        s->face_a++;
        step_sprites();
        music_pump(); clips_pump();
        if (s->waiting && !clip_playing(s->waiting == 1 ? CLIP_VOICE : CLIP_SE) && !typing()) {        /* the sound it waited for is over */
            s->waiting = 0;
            if (!s->page_done) run(0);
        }
        if (!s->waiting && !s->page_done && !typing()) run(0);
        if (s->automatic > 0) s->automatic--;
        if (hit & P_START) { s_skipped = 1; over = 1; }
        else if (s->now > 30 && !over && (hit & P_A || (s->page_done && s->by_itself && !s->automatic))) {
            if (!s->page_done || typing()) {                /* show the rest of the page */
                int i;
                if (!s->page_done) run(1);
                for (i = 0; i < s->cells; i++) if (s->cell[i].born > s->now) s->cell[i].born = s->now;
            }
            else if (s->p) new_page(); else over = 1;
        }
        else if (hit & P_B && s->page_done) s->window ^= 1;
        if (over) { fade -= 12; if (fade <= 0) break; } else if (fade < 256) fade += 16;
        draw(fade);
        if (!typing() && !s->flash && !s->dirty) next_picture();
        plat_wait_vblank();
    }
}

int scene_available(const char *who, const char *name)     /* English: only once it is translated */
{
    char path[64] = "ENHANCED\\SCENE\\";
    int fd;
    if (g_alt) { uint8_t *t = load_text(who, name); if (!t) return 0; free(t); }
    strcat(path, who); strcat(path, "\\"); strcat(path, name); strcat(path, ".SCN");
    fd = plat_file_open_override(path);
    if (fd < 0) return 0;
    plat_file_close(fd);
    return 1;
}

int scene_play(const char *who, const char *name)
{
    char path[64] = "ENHANCED\\SCENE\\";
    uint8_t head[16];
    int i, slots = 0, ok = 0;
    strcat(path, who); strcat(path, "\\"); strcat(path, name); strcat(path, ".SCN");
    if (!(s = (Scene *)calloc(1, sizeof *s))) return 0;
    s->who = who; s->window = 1; s->face_fd = -1; s->dirty = 1;
    s->fd = plat_file_open_override(path);
    s_slot = 0; s_skipped = 0; g_pad_held = ~0u;
    if (s->fd < 0 || plat_file_read(s->fd, 0, head, 8) != 8 || memcmp(head, "SCN1", 4)) goto done;
    s->items = head[4] | head[5] << 8;
    if (!(s->item = (Item *)calloc((size_t)s->items + 1, sizeof *s->item))) goto done;
    for (i = 0; i < s->items; i++) {
        if (plat_file_read(s->fd, 8 + 16 * i, head, 16) != 16) goto done;
        s->item[i].type = (char)head[0]; s->item[i].num = head[2] | head[3] << 8;
        s->item[i].offset = (long)(head[4] | head[5] << 8 | head[6] << 16 | (uint32_t)head[7] << 24);
        s->item[i].size = head[8] | head[9] << 8 | head[10] << 16 | (uint32_t)head[11] << 24;
        s->item[i].packed = head[12] | head[13] << 8 | head[14] << 16 | (uint32_t)head[15] << 24;
    }
    render_trim(7ul << 20);
    s->script = load(find('T', 0), 0);
    s->list = load(find('I', 0), 0);
    if (!s->script) goto done;
    if (!page_has_text(s->script) && !strchr((const char *)s->script, '\\')) { ok = 1; goto done; }      /* an empty scene */
    if (g_alt) s->english = load_text(who, name);
    s->en_next = (const char *)s->english;
    if (s->list) {                                          /* "w, h, columns, rows, count", then the characters */
        const uint8_t *q = s->list;
        int n = 0, v[5] = { 0, 0, 0, 0, 0 };
        for (; *q && *q != '\n'; q++) if (*q >= '0' && *q <= '9') v[n < 5 ? n : 4] = v[n < 5 ? n : 4] * 10 + *q - '0'; else if (*q == ',') n++;
        if (*q) q++;
        s->font_cols = v[2] ? v[2] : 12; s->font_n = v[4]; s->font_chars = q;
        {
            const Item *it = find('F', 0);
            Entry e;
            if (it) { e.size = it->size; e.packed = it->packed; e.offset = it->offset; }
            if (!it || !tim_load(&s->font, s->fd, &e)) s->font_n = 0;
        }
    }
    s->face_fd = plat_file_open_override("ENHANCED\\SCENE\\FACES.BIN");
    if (s->face_fd >= 0) { s->faces = ggx_table(s->face_fd, s->face, 80); entry(&s->mark, "OKURI00.TM2"); }
    s->base = (uint32_t *)malloc(W * H * 4); s_work = (uint32_t *)malloc(W * H * 4);
    music("");
    if (s->base && s_work && (slots = plat_movie_open(W, H, 2)) == 2) {
        loop();
        ok = s_skipped ? 2 : 1;
        for (i = 0; i < 120 && g_pad_held; i++) { pad_pressed(); plat_wait_vblank(); }     /* the game mustn't see the press */
    }
    if (slots > 0) plat_movie_close();
    for (i = 0; i < CLIPS; i++) clip_stop(i);
    music_close(); g_music_volume = 256;
done:
    if (s->fd >= 0) plat_file_close(s->fd);
    if (s->face_fd >= 0) plat_file_close(s->face_fd);
    for (i = 0; i < PIECES; i++) free(s->piece[i].rgb);
    free(s->font.data); free(s->portrait.data); free(s->mark.data);
    free(s->item); free(s->script); free(s->list); free(s->english); free(s->base); free(s_work); s_work = 0;
    free(s); s = 0;
    return ok;
}
