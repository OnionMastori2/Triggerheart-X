/* talk.c - Story Mode's talks during a stage, from the PS2 version (its "STn_m" scenes).
 *
 * The game plays its talks from small text scripts (in DATA00.BIN, copied to RAM). When it
 * starts one that the PS2 version has, a script made here from the PS2's scene is started in
 * its place, so window, letters, buttons and pausing are the game's own. What differs goes
 * through names in that script which the game doesn't have:
 *   voices  "@nnn"  the voices of page nnn, played by sdk/clips.c over the game's sound
 *   faces   "@B"    none (the Ver'mith), "@Nnn", "@Cnn" one of the PS2's portraits that the
 *           Dreamcast version lacks (FACE_NEW; FACE_CRU 15)
 * The other portraits are the same in both versions, under the same numbers.
 *
 * Off when the PS2 files aren't there; in English a talk also needs its translation
 * (english\scene), otherwise the game's own is shown.
 */
#include <stdlib.h>
#include <string.h>
#include "sh4rt.h"
#include "platform.h"
#include "native.h"

extern int g_alt;                       /* 1 = English */
int gain_q12(int vol);                  /* sdk/mwsnd.c: a volume in tenths of a dB as a factor of 4096 */
#define PLAY_DATA  0x8C24FD0Cu          /* see sdk/enhanced.c */
#define TALK       0x8C29BE6Cu          /* -> talk data: +4n script n, +0x140 faces (two textures each), +0x33C 0 = no talk */
#define SCRIPT     69u                  /* scripts 69-79 are empty places, 0x840 bytes each */
#define ROOM       (11u * 0x840u)
#define VOLUME     0x8C29C4ACu          /* sound volume, tenths of a dB, 0 or less */
#define OWN_VOICE  0x7000u
#define FF_LAST    16                  /* the Dreamcast's portraits of the copy: FF00-FF16; the PS2 has more */
void SH4_CALL f_8C18C53C(Sh4Ctx *c);    /* stop a voice or music(player) */
int scene_available(const char *who, const char *name);

/* The game's script -> the PS2's scenes, each with the pages to show (":1-4") if not all.
 * who: 0 Exelica, 1 Crueltear, 2 both, 3 Faintear (for the game she is Crueltear: her numbers). */
typedef struct { unsigned char id, who; const char *scenes; } Map;
static const Map s_map[] = {
    { 0, 0, "ST1_1 ST1_2 ST1_3" }, { 1, 0, "ST1_9 ST1_10" }, { 2, 0, "ST1_13 ST1_14" },
    { 3, 0, "ST2_1" }, { 4, 0, "ST2_6" }, { 7, 0, "ST3_1" }, { 8, 0, "ST3_1" }, { 9, 0, "ST3_6" },
    { 10, 0, "ST3_8 ST3_9" }, { 11, 0, "ST4_1" }, { 12, 0, "ST4_6" }, { 13, 0, "ST5_1" },
    { 14, 0, "ST5_3" }, { 16, 0, "ST5_5:1" }, { 60, 0, "ST5_5:2" }, { 15, 0, "ST5_6" },
    { 30, 1, "ST1_1 ST1_2 ST1_3" }, { 31, 1, "ST1_9 ST1_10" }, { 32, 1, "ST1_9 ST1_10" },
    { 33, 1, "ST1_13 ST1_14" }, { 34, 1, "ST2_6" }, { 38, 1, "ST3_1" }, { 39, 1, "ST3_1" }, { 40, 1, "ST3_6" },
    { 41, 1, "ST3_8 ST3_9" }, { 42, 1, "ST3_8 ST3_9" }, { 43, 1, "ST4_1" }, { 0xFF, 1, "ST4_6" },
    { 44, 1, "ST5_1" }, { 45, 1, "ST5_3" }, { 46, 1, "ST5_3" }, { 64, 1, "ST5_5:1" }, { 65, 1, "ST5_5:2" },
    { 47, 1, "ST5_6" }, { 68, 2, "ST5_4" },
    /* The last boss. After a continue one sister is lost (N), without one both live (T): the game's own rule. */
    { 17, 0, "N_BS_OP1:1-4" }, { 61, 0, "N_BS_OP1:5" }, { 18, 0, "N_BS_OP2" }, { 19, 0, "N_BS_ED1" },
    { 20, 0, "N_BS_ED2:1-4" }, { 62, 0, "N_BS_ED2:5" }, { 63, 0, "N_BS_ED3" },
    { 22, 0, "T_BS_OP1" }, { 66, 0, "HIMEI" }, { 23, 0, "T_BS_OP2" }, { 24, 0, "T_BS_ED1" }, { 25, 0, "T_BS_ED2" },
    { 26, 0, "T_BS_ED3" }, { 27, 0, "T_BS_ED4:1-3" }, { 67, 0, "T_BS_ED4:4" },
    { 48, 1, "N_BS_OP1" }, { 49, 1, "N_BS_OP2" }, { 51, 1, "N_BS_ED1" }, { 50, 1, "N_BS_ED2" }, { 55, 1, "N_BS_ED3" },
    { 57, 1, "HIMEI T_BS_OP1:1" }, { 56, 1, "T_BS_OP1:2" }, { 53, 1, "T_BS_ED1" },

    { 30, 3, "ST1_1 ST1_3" }, { 31, 3, "ST1_9 ST1_10" }, { 32, 3, "ST1_9 ST1_10" }, { 33, 3, "ST1_13 ST1_14" }, { 34, 3, "ST2_6" },
    { 38, 3, "ST2_1" }, { 39, 3, "ST3_1" }, { 40, 3, "ST3_5 ST3_6" }, { 41, 3, "ST3_7 ST3_8 ST3_9 ST3_10" }, { 42, 3, "ST3_7 ST3_8 ST3_9 ST3_10" },
    { 43, 3, "ST4_1" }, { 0xFF, 3, "ST4_6" }, { 44, 3, "ST5_1" }, { 45, 3, "ST5_3" }, { 46, 3, "ST5_3" }, { 68, 3, "ST5_4" },
    { 64, 3, "ST5_5:1" }, { 65, 3, "ST5_5:2-3" }, { 47, 3, "ST5_6" },
    { 48, 3, "N_BS_OP1" }, { 49, 3, "N_BS_OP2" }, { 51, 3, "N_BS_ED1" }, { 50, 3, "N_BS_ED2" }, { 55, 3, "N_BS_ED3 N_BS_ED4" },
    { 57, 3, "N_BS_OP1" }, { 56, 3, "N_BS_OP2" }, { 53, 3, "T_BS_ED1" },
    { 0xE0, 3, "ST1_4" }, { 0xE1, 3, "ST3_2" }, { 0xE2, 3, "ST4_2" }, { 0xE3, 3, "ST5_2" },

    /* 4: a guest (tools/enhanced/story.py), at the same moments */
    { 30, 4, "ST1_1" }, { 31, 4, "ST1_9" }, { 32, 4, "ST1_9" }, { 33, 4, "ST1_13" }, { 34, 4, "ST2_6" }, { 38, 4, "ST2_1" }, { 39, 4, "ST3_1" },
    { 40, 4, "ST3_5" }, { 41, 4, "ST3_8" }, { 42, 4, "ST3_8" }, { 43, 4, "ST4_1" }, { 0xFF, 4, "ST4_6" }, { 44, 4, "ST5_1" }, { 45, 4, "ST5_3" },
    { 46, 4, "ST5_3" }, { 68, 4, "ST5_4" }, { 64, 4, "ST5_5:1" }, { 65, 4, "ST5_5:2" }, { 47, 4, "ST5_6" },
    { 48, 4, "N_BS_OP1" }, { 49, 4, "N_BS_OP2" }, { 51, 4, "N_BS_ED1" }, { 50, 4, "N_BS_ED2" }, { 55, 4, "N_BS_ED3" },
    { 57, 4, "N_BS_OP1" }, { 56, 4, "N_BS_OP2" }, { 53, 4, "T_BS_ED1" },
    { 0xE0, 4, "ST1_4" }, { 0xE1, 4, "ST3_2" }, { 0xE2, 4, "ST4_2" }, { 0xE3, 4, "ST5_2" },
};
/* Talks of Faintear's that only the PS2 version starts, by the stage's clock (2A7CF0-2A8B20 there): 0xE0 + n */
static const struct { unsigned char stage; unsigned short time; } s_timed[4] = { { 1, 0x1B8A }, { 3, 0x1D1A }, { 4, 0x3264 }, { 5, 0x18CE } };
int guest_playing(void);                /* sdk/faintear.c: 0, 1 Faintear, 2 Onion Mastori, 3 Niigi */
const char *story_of(void);             /* the same: whose scenes, "FAI" */
void SH4_CALL f_8C180B64(Sh4Ctx *c);    /* start talk(script) */
#define AFTER_ST2  0x100                /* the talks after the second and fourth boss, which the game never calls */
#define AFTER_ST4  0x101

/* ---- a scene file ---------------------------------------------------------------- */
typedef struct { int fd, n; uint8_t *dir; } File;
#define FILES  4
#define PAGES  64
#define VOICES 6
typedef struct { unsigned char n, file; unsigned short v[VOICES]; } Page;
static File s_file[FILES];
static Page s_page[PAGES];
static int s_files, s_pages, s_at, s_next, s_on, s_was;       /* s_at: page being spoken, s_next: its next voice */
static uint32_t s_out, s_end;                               /* the script being written */

static uint32_t le(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint8_t *item(const File *f, char type, int num, long *len)
{
    int i;
    for (i = 0; i < f->n; i++) {
        const uint8_t *q = f->dir + 16 * i;
        uint8_t *d;
        Entry e;
        long n;
        if (q[0] != (uint8_t)type || (q[2] | q[3] << 8) != num) continue;
        e.offset = (long)le(q + 4); e.size = le(q + 8); e.packed = le(q + 12);
        if (e.size > 4000000 || !(d = (uint8_t *)malloc(e.size + 1))) return 0;
        n = e.packed ? ggx_unpack(f->fd, &e, d, 0, (long)e.size) : plat_file_read(f->fd, e.offset, d, (long)e.size);
        if (n != (long)e.size) { free(d); return 0; }
        d[n] = 0;
        if (len) *len = n;
        return d;
    }
    return 0;
}
static void path_of(char *path, const char *who, const char *name, const char *ext)
{
    strcpy(path, "ENHANCED\\SCENE\\"); strcat(path, who); strcat(path, "\\"); strcat(path, name); strcat(path, ext);
}
static int file_open(File *f, const char *who, const char *name)
{
    char path[64];
    uint8_t head[8];
    path_of(path, who, name, ".SCN");
    f->n = 0; f->dir = 0;
    f->fd = plat_file_open_override(path);
    if (f->fd < 0) return 0;
    if (plat_file_read(f->fd, 0, head, 8) == 8 && !memcmp(head, "SCN1", 4)) {
        f->n = head[4] | head[5] << 8;
        f->dir = (uint8_t *)malloc((size_t)f->n * 16 + 16);
        if (f->dir && plat_file_read(f->fd, 8, f->dir, f->n * 16L) == f->n * 16L) return 1;
    }
    free(f->dir); f->dir = 0;
    plat_file_close(f->fd);
    return 0;
}
static void close_all(void)
{
    int i;
    for (i = 0; i < s_files; i++) { free(s_file[i].dir); s_file[i].dir = 0; plat_file_close(s_file[i].fd); }
    s_files = 0;
}

/* ---- writing the game's script ----------------------------------------------------- */
static void out(const char *t, int n)
{
    if (s_out + (uint32_t)n < s_end) memcpy(SH4_RAMP(s_out), t, (size_t)n);
    s_out += (uint32_t)n;
}
static void outs(const char *t) { out(t, (int)strlen(t)); }

/* The page being laid out: lines for the game's window. */
#define ROWS 3
static int s_wide;                      /* letters to a line: 19 double-width ones, or 34 */
static char s_line[ROWS][64];
static int s_len[ROWS], s_row;          /* in letters */
static char s_face[8];
static int s_all_names;                 /* a guest's talk: whoever has no portrait is named */
static Page s_now;
static int s_voice;                     /* joins the page its first letter lands on; -1 = none */

static void page_begin(void) { s_row = 0; memset(s_len, 0, sizeof s_len); s_now.n = 0; }
static void page_write(void)
{
    char name[8];
    int i, b;
    if (s_voice >= 0 && s_now.n < VOICES && !s_len[s_row]) { s_now.v[s_now.n++] = (unsigned short)s_voice; s_voice = -1; }
    if (!s_len[0] || s_pages == PAGES) { page_begin(); return; }
    outs("~FACE;\r\n"); outs(s_face); outs(";\r\n~MSG;\r\n\"");
    b = g_alt ? 1 : 2;
    for (i = 0; i <= s_row; i++) {
        out(s_line[i], s_len[i] * b);
        if (i == s_row) break;
        if (g_alt) outs("\x01"); else { int k; for (k = s_len[i]; k < s_wide; k++) outs("\x81\x40"); }     /* the game has 19 to a row */
    }
    name[0] = '@'; name[1] = (char)('0' + s_pages / 100); name[2] = (char)('0' + s_pages / 10 % 10); name[3] = (char)('0' + s_pages % 10); name[4] = 0;
    outs("\";\r\n~VOICE;\r\n"); outs(name); outs(";\r\n~KW;\r\n");
    s_page[s_pages++] = s_now;
    page_begin();
}
/* Room for n more letters on this line, or on the next, or on a new page. */
static void room(int n)
{
    if (s_len[s_row] + n <= s_wide) return;
    if (s_row + 1 == ROWS) page_write(); else s_row++;
}
static void new_line(void)
{
    if (!s_len[s_row]) return;
    if (s_row + 1 == ROWS) page_write(); else s_row++;
}
static void letters(const char *t, int n)       /* n letters */
{
    int b = g_alt ? 1 : 2;
    if (s_voice >= 0) { if (s_now.n < VOICES) s_now.v[s_now.n++] = (unsigned short)s_voice; s_voice = -1; }
    memcpy(s_line[s_row] + s_len[s_row] * b, t, (size_t)(n * b));
    s_len[s_row] += n;
}
static int no_start(const uint8_t *p)           /* may not begin a line: , . ) ! ? and small letters */
{
    static const char list[] = "\x81\x41\x81\x42\x81\x48\x81\x49\x81\x63\x81\x76\x81\x6A\x81\x5B\x81\x60\x82\x9F\x82\xA1\x82\xA3\x82\xA5\x82\xA7\x82\xC1\x82\xE1\x82\xE3\x82\xE5\x83\x62\x83\x83\x83\x85\x83\x87";
    int i;
    for (i = 0; list[i]; i += 2) if ((uint8_t)list[i] == p[0] && (uint8_t)list[i + 1] == p[1]) return 1;
    return 0;
}
/* A piece of the PS2's text (p to q); its line breaks are kept when they fit the window. */
static void japanese(const uint8_t *p, const uint8_t *q)
{
    while (p < q && p[0] == 0x81 && (p[1] == 0x40 || p[1] == 0x75)) p += 2;     /* indent, opening quote */
    if (q - p >= 2 && q[-2] == 0x81 && q[-1] == 0x76) q -= 2;                    /* closing quote */
    while (p < q) {
        int n = 1;
        if (p[0] < 0x80) { p++; continue; }
        while (p + 2 * n < q && no_start(p + 2 * n)) n++;       /* this letter and what must stay with it */
        if (n > s_wide) n = s_wide;
        room(n); letters((const char *)p, n);
        p += 2 * n;
    }
}
static void english(const char *t, const char *e)
{
    while (t < e) {
        int n = 0;
        char word[48];
        while (t < e && *t == ' ') t++;
        while (t < e && *t != ' ') { if (*t != '"' && n < s_wide) word[n++] = *t; t++; }
        if (!n) continue;
        if (s_len[s_row] && s_len[s_row] + 1 + n <= s_wide) letters(" ", 1);
        else room(s_len[s_row] ? n + 1 : n);
        letters(word, n);
    }
}

static int lead(int c) { return (c >= 0x81 && c < 0xA0) || (c >= 0xE0 && c < 0xFD); }
static void face_tag(const char *tag, int num)
{
    static const char *const kind[9][2] = { { "FACE_ONI", "@I" }, { "FACE_NII", "@G" }, { "FACE_EXE", "EF" }, { "FACE_CRU", "CF" }, { "FACE_IMI", "FF" }, { "FACE_NEW", "@N" }, { "FACE_END_EXE", "EFE" }, { "FACE_END_CRU", "CFE" }, { "FACE_FAI", "@O" } };
    int i;
    for (i = 0; i < 9; i++) if (!strcmp(tag, kind[i][0])) {
        strcpy(s_face, i == 3 && num > 14 ? "@C" : i == 4 && num > FF_LAST ? "@F" : kind[i][1]);
        i = (int)strlen(s_face);
        s_face[i] = (char)('0' + num / 10); s_face[i + 1] = (char)('0' + num % 10); s_face[i + 2] = 0;
        return;
    }
}
static void scene_script(int file, const uint8_t *p, const char *en, int from, int to)       /* pages from-to */
{
    int page = 1, named = 0, has_face = 0, begun = 0;
    const char *field = 0;
    page_begin(); s_voice = -1;
    s_now.file = (unsigned char)file;
    while (*p) {
        const uint8_t *q;
        if (*p == '\r' || *p == '\n') { p++; continue; }
        if (*p == '\\') { page_write(); p++; page++; named = has_face = begun = 0; field = 0; continue; }
        if (*p == '<') {
            char tag[24];
            int n = 0, i = 0;
            for (p++; *p && *p != '>' && *p != ' '; p++) if (i < 23) tag[i++] = (char)*p;
            tag[i] = 0;
            while (*p == ' ') p++;
            for (; *p >= '0' && *p <= '9'; p++) n = n * 10 + *p - '0';
            while (*p && *p != '>') p++;
            if (*p) p++;
            if (!strcmp(tag, "END")) break;
            if (page < from || page > to) continue;
            if (!strncmp(tag, "FACE_", 5)) { face_tag(tag, n); has_face = 1; }
            else if (!strncmp(tag, "VOICE", 5)) s_voice = n;
            continue;
        }
        for (q = p; *q && *q != '<' && *q != '\r' && *q != '\n' && *q != '\\'; ) q += lead(*q) && q[1] ? 2 : 1;
        if (!begun && en) {                                     /* the page's line of the translation */
            while (*en == '#' || *en == '\r' || *en == '\n') { while (*en && *en != '\n') en++; if (*en) en++; }
            field = *en ? en : 0;
            while (*en && *en != '\n') en++;
            if (*en) en++;
        }
        begun = 1;
        if (page >= from && page <= to) {
            int name = !named && p[0] == 0x81 && p[1] == 0x79;
            const char *e = field;
            if (field) while (*e && *e != '|' && *e != '\r' && *e != '\n') e++;
            if (name && !has_face && (s_all_names || (p[2] == 0x83 && p[3] == 0x94))) {        /* the Ver'mith: no portrait, so say who */
                strcpy(s_face, "@B");
                if (field) english(field, e); else japanese(p + 2, q - 2);
                letters(g_alt ? ":" : "\x81\x46", 1);
                new_line();
            } else if (!name) {                                 /* a piece that doesn't fit begins a new page */
                int n = field ? (int)(e - field) : (int)(q - p) / 2;
                if (!field) new_line();
                if (s_len[0] && (field ? n + 4 > (ROWS - s_row) * s_wide - s_len[s_row] : (n + s_wide - 1) / s_wide > ROWS - s_row)) page_write();
                if (field) english(field, e); else japanese(p, q);
            }
            named = 1;
            if (field) field = *e == '|' ? e + 1 : e;
        }
        p = q;
    }
    page_write();
}

static uint8_t *text_of(const char *who, const char *name)
{
    char path[64];
    uint8_t *d = 0;
    int fd;
    path_of(path, who, name, ".TXT");
    fd = plat_file_open_override(path);
    if (fd >= 0) {
        long n = plat_file_size(fd);
        if (n > 0 && n < 200000 && (d = (uint8_t *)malloc((size_t)n + 1)) != 0) { if (plat_file_read(fd, 0, d, n) == n) d[n] = 0; else { free(d); d = 0; } }
        plat_file_close(fd);
    }
    return d;
}

/* Write the script for the game's talk `id`; 0 = play the game's own. */
static int build(int id)
{
    uint32_t play = RD32(PLAY_DATA), talk = RD32(TALK);
    unsigned i;
    int who, ok = 1;
    const Map *m = 0;
    const char *w, *p;
    char name[FILES][12];
    int from[FILES], to[FILES];
    int names = 0, k;
    if (!SH4_IS_RAM(play) || !SH4_IS_RAM(talk) || RD32(play + 0xAC) != 2) return 0;
    who = RD32(play + 44) != 0;
    if (who && guest_playing()) who = guest_playing() == 1 ? 3 : 4;
    s_all_names = who == 4;
    w = who >= 3 ? story_of() : who ? "CRU" : "EXE";
    if (id == AFTER_ST2) id = who ? 34 : 4;
    else if (id == AFTER_ST4) id = who ? 0xFF : 12;
    for (i = 0; i < sizeof s_map / sizeof *s_map; i++) if (s_map[i].id == id && (s_map[i].who == who || (s_map[i].who == 2 && who < 3))) m = &s_map[i];
    if (!m) return 0;
    for (p = m->scenes; *p && names < FILES; names++) {
        for (k = 0; *p && *p != ' ' && *p != ':'; ) name[names][k++] = *p++;
        name[names][k] = 0;
        from[names] = 1; to[names] = 99;
        if (*p == ':') { from[names] = to[names] = p[1] - '0'; p += 2; if (*p == '-') { to[names] = p[1] - '0'; p += 2; } }
        while (*p == ' ') p++;
        if (!scene_available(w, name[names])) return 0;
    }
    clip_stop(CLIP_VOICE);
    close_all();
    s_pages = 0; s_wide = g_alt ? 34 : 19;
    strcpy(s_face, who == 4 ? "@B" : who == 3 ? "@O00" : who ? "CF00" : "EF00");
    s_out = RD32(talk + 4 * SCRIPT); s_end = s_out + ROOM;
    if (!SH4_IS_RAM(s_out) || !SH4_IS_RAM(s_end)) return 0;
    outs("~ST;\r\n~WO;\r\n");
    for (k = 0; k < names && ok; k++) {
        uint8_t *script = 0, *en = 0;
        ok = file_open(&s_file[k], w, name[k]);
        if (!ok) break;
        s_files = k + 1;
        script = item(&s_file[k], 'T', 0, 0);
        if (g_alt) en = text_of(w, name[k]);
        if (script && (en || !g_alt)) scene_script(k, script, (const char *)en, from[k], to[k]); else ok = 0;
        free(script); free(en);
    }
    outs("~WC;\r\n~END;\r\n");
    if (!ok || !s_pages || s_out >= s_end) { close_all(); return 0; }
    s_at = -1; s_next = 0; s_was = 1; s_on = 1;
    return 1;
}

/* ---- the game's side --------------------------------------------------------------- */
static int talking(void) { uint32_t t = RD32(TALK); return SH4_IS_RAM(t) && RD32(t + 0x33Cu) != 0; }
static uint32_t s_wait;                         /* "stage cleared", held back until the talk is over */
static int s_after;                             /* the stage whose closing talk has been shown */

static int s_timed_shown, s_timed_go;

void h_talk_start(Sh4Ctx *c, Sh4Fn original)    /* 8C180B64(id) */
{
    if (s_timed_go) { original(c); return; }
    if (!talking() && build((int)R(4))) R(4) = SCRIPT;
    else if (guest_playing() && R(4) < SCRIPT) return;          /* Crueltear's words aren't theirs */
    original(c);
}

static const char *own_name(uint32_t a) { const char *n = SH4_IS_RAM(a) ? (const char *)SH4_RAMP(a) : ""; return *n == '@' && s_on ? n : 0; }

void h_talk_voice_index(Sh4Ctx *c, Sh4Fn original)      /* 8C18CBE8(name): its number */
{
    const char *n = own_name(R(4));
    if (n) R(0) = OWN_VOICE + (uint32_t)((n[1] - '0') * 100 + (n[2] - '0') * 10 + n[3] - '0');
    else original(c);
}
static void next_voice(void)
{
    const Page *g = &s_page[s_at];
    while (s_next < g->n) {
        long len;
        uint8_t *d = item(&s_file[g->file], 'V', g->v[s_next++], &len);
        if (d && clip_start(CLIP_VOICE, d, len)) return;
    }
}
void h_talk_voice(Sh4Ctx *c, Sh4Fn original)            /* 8C18C754(number): speak */
{
    uint32_t n = R(4) - OWN_VOICE;
    if (s_on && n < (uint32_t)s_pages) {
        Sh4Ctx save = *c;
        R(4) = 0; f_8C18C53C(c);                        /* the game's own voice, if one is left */
        *c = save;
        clip_stop(CLIP_VOICE);
        s_at = (int)n; s_next = 0;
        next_voice();
        return;
    }
    original(c);
}

/* The PS2's portraits are half the size of the game's: 64x128 to two textures of 128x128. */
#define PIXELS (128u * 128u * 2u)
static uint32_t pixels_of(uint32_t tex)                 /* the texel data of a 128x128 RGB565 PVR in RAM */
{
    int i;
    if (!SH4_IS_RAM(tex)) return 0;
    for (i = -32; i < 64; i += 4) if (RD32(tex + (uint32_t)i) == 0x54525650u) {                        /* "PVRT", before or after */
        uint32_t a = tex + (uint32_t)i;
        return RD16(a + 8) == 0x0101 && RD16(a + 12) == 128 && RD16(a + 14) == 128 ? a + 16 : 0;
    }
    return 0;
}
static void portrait(uint16_t *o, char kind, int num)   /* 128 x 256, RGB565 */
{
    Entry *e = (Entry *)malloc(80 * sizeof *e);
    Tim *t = (Tim *)calloc(1, sizeof *t);
    char name[32];
    int fd = plat_file_open_override("ENHANCED\\SCENE\\FACES.BIN"), n, i, x, y, ours = kind == 'I' || kind == 'G';
    strcpy(name, kind == 'C' ? "CRU\\CUT_CF00.TM2" : kind == 'O' ? "OFAI\\CUT_OF00.TM2" : kind == 'F' ? "FAI\\CUT_FF00.TM2" : "OTHER\\CUT_NF00.TM2");
    n = (int)strlen(name) - 6;
    name[n] = (char)('0' + num / 20); name[n + 1] = (char)('0' + num / 2 % 10);
    memset(o, 0, 2 * PIXELS);
    if (e && t && fd >= 0) {
        n = ggx_table(fd, e, 80);
        for (i = 0; i < n; i++) if (!strcmp(e[i].name, name)) break;
        if (ours ? guest_face(t, kind == 'I' ? 'O' : 'N', num) : i < n && tim_load(t, fd, &e[i]) && t->w == 128 && t->h == 128)
            for (y = 0; y < 256; y++) for (x = 0; x < 128; x++) {
                int c[3] = { 0, 0, 0 }, dx, dy, k;
                for (dy = 0; dy < 2; dy++) for (dx = 0; dx < 2; dx++) {     /* between four texels, a quarter off each way */
                    int sx = (x - 1 + 2 * dx) >> 1, sy = (y - 1 + 2 * dy) >> 1, w = (((x & 1) ^ dx) ? 3 : 1) * (((y & 1) ^ dy) ? 3 : 1), at;
                    uint32_t v;
                    sx = sx < 0 ? 0 : sx > 63 ? 63 : sx; sy = sy < 0 ? 0 : sy > 127 ? 127 : sy;
                    at = ours ? sy * 64 + sx : sy * 128 + (num & 1) * 64 + sx;
                    v = t->pal[t->bits == 4 ? (at & 1 ? t->pix[at >> 1] >> 4 : t->pix[at >> 1] & 15) : t->pix[at]];
                    for (k = 0; k < 3; k++) c[k] += (int)(v >> (16 - 8 * k) & 255) * w;
                }
                o[y * 128 + x] = (uint16_t)((c[0] >> 4) >> 3 << 11 | (c[1] >> 4) >> 2 << 5 | (c[2] >> 4) >> 3);
            }
    }
    if (fd >= 0) plat_file_close(fd);
    if (t) free(t->data);
    free(t); free(e);
}
static uint32_t twiddled(uint32_t x, uint32_t y)
{
    uint32_t r = 0;
    int i;
    for (i = 0; i < 7; i++) r |= (y >> i & 1) << (2 * i) | (x >> i & 1) << (2 * i + 1);
    return r;
}
void h_talk_face(Sh4Ctx *c, Sh4Fn original)             /* 8C180C74(name): load that portrait */
{
    const char *n = own_name(R(4));
    uint32_t talk = RD32(TALK), at[2];
    uint8_t *keep;
    uint16_t *pic;
    int k;
    uint32_t x, y;
    if (!n) { original(c); return; }
    /* Lend the first portrait's place in RAM to the picture while the game loads it. */
    for (k = 0; k < 2; k++) at[k] = pixels_of(RD32(talk + 0x140u + 4u * (uint32_t)k));
    keep = (uint8_t *)malloc(4 * PIXELS);
    if (!keep || !at[0] || !at[1]) { free(keep); return; }          /* the portrait before stays */
    pic = (uint16_t *)(keep + 2 * PIXELS);
    if (n[1] != 'B') portrait(pic, n[1], (n[2] - '0') * 10 + n[3] - '0'); else memset(pic, 0, 2 * PIXELS);
    for (k = 0; k < 2; k++) {
        uint16_t *d = (uint16_t *)SH4_RAMP(at[k]);
        memcpy(keep + (uint32_t)k * PIXELS, d, PIXELS);
        for (y = 0; y < 128; y++) for (x = 0; x < 128; x++) d[twiddled(x, y)] = pic[((uint32_t)k * 128 + y) * 128 + x];
    }
    strcpy((char *)SH4_RAMP(R(4)), "CF00");
    original(c);
    for (k = 0; k < 2; k++) memcpy(SH4_RAMP(at[k]), keep + (uint32_t)k * PIXELS, PIXELS);
    free(keep);
}

static void talk_end(void) { clip_stop(CLIP_VOICE); close_all(); s_on = 0; g_clip_gain = 256; }
void talk_reset(void) { if (s_on) talk_end(); s_wait = 0; s_after = 0; }        /* a stage starts (sdk/enhanced.c) */
int talk_clips(void) { return s_on; }                   /* sdk/movie.c: voices to mix with the game's sound? */

void h_play_frame(Sh4Ctx *c, Sh4Fn original)            /* 8C194FE0: each frame of a game, talks and pauses included */
{
    int busy = talking();
    if (s_on) {
        clips_pump();
        g_clip_gain = gain_q12((int)RD32(VOLUME)) >> 4;             /* as loud as the game's voices are set */
        if (busy) { if (s_at >= 0 && !clip_playing(CLIP_VOICE)) next_voice(); }
        else if (s_was && s_at < s_pages - 1) talk_end();           /* skipped with Start */
        else if (!clip_playing(CLIP_VOICE)) talk_end();             /* the last words may go on into the game */
        s_was = busy;
    }
    if (s_wait && !busy) { WR32(s_wait, 2); s_wait = 0; }
    if (guest_playing()) {
        uint32_t play = RD32(PLAY_DATA);
        int i;
        for (i = 0; i < 4; i++) if (RD32(play + 40) == s_timed[i].stage && RD32(play + 0xAC) == 2 && RD32(play + 12) == 1) {
            uint32_t t = RD32(play + 4);
            if (t < s_timed[i].time) s_timed_shown = 0;
            else if (!s_timed_shown && !busy && t < s_timed[i].time + 600u) { s_timed_shown = 1; if (build(0xE0 + i)) { R(4) = SCRIPT; s_timed_go = 1; f_8C180B64(c); s_timed_go = 0; } }
        }
    }
    original(c);
}

/* 8C0C6410(state): 2 = the stage is cleared. After the second and fourth stage the PS2
 * version has a talk first. */
void h_set_state(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t play = RD32(PLAY_DATA), talk = RD32(TALK);
    if (R(4) == 2 && SH4_IS_RAM(play) && SH4_IS_RAM(talk)) {
        int stage = (int)RD32(play + 40);
        if (s_wait) return;                             /* still talking */
        if ((stage == 2 || stage == 4) && s_after != stage && RD32(play + 12) == 1 && !RD32(talk + 0x33Cu)) {
            s_after = stage;
            if (build(stage == 2 ? AFTER_ST2 : AFTER_ST4)) {
                WR32(talk + 0x338u, RD32(talk + 4 * SCRIPT));           /* as 8C180B64 does */
                WR32(talk + 0x33Cu, 1);
                s_wait = play + 12;
                return;
            }
        }
    }
    original(c);
}
