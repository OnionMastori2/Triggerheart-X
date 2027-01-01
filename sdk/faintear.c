/* faintear.c - more player characters: Faintear, an extra from the PS2 version, and two guests:
 * Onion Mastori, this port's own (ENHANCED\ONION.BIN, tools/enhanced/onion.py), and Niigi
 * Gorgeous Blue of Shikigami no Shiro II (ENHANCED\NIIGI.BIN, tools/enhanced/niigi.py).
 *
 * The Dreamcast program knows two characters, and only ever asks "Exelica or not". So for
 * the game either is Crueltear (character 1), and s_on says who it really is: the files
 * (ENHANCED\FAINTEAR.BIN, made by tools/enhanced/faintear.py in the game's own formats) are
 * handed out where Crueltear's would be read. Nothing the game saves ever holds a third
 * character. Without the files nothing changes; the guests need Faintear's.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "sh4rt.h"
#include "platform.h"
#include "native.h"

#define FILES 64
enum { FAINTEAR = 1, ONION, NIIGI, WHO };       /* values of s_on; packs are counted from there */
static const char *const c_pack[WHO] = { 0, "ENHANCED\\FAINTEAR.BIN", "ENHANCED\\ONION.BIN", "ENHANCED\\NIIGI.BIN" };
typedef struct { uint32_t number, offset, size; } PackFile;
static PackFile s_file[WHO][FILES];
static int s_files[WHO] = { 0, -1, -1, -1 }, s_fd[WHO] = { -1, -1, -1, -1 };
static int s_on;                        /* the player is one of them */
static void load_voices(int who);
static void free_voices(int keep);
static void player_starts(void);
static int s_trail_count;               /* her laser: places remembered */
static int s_hand_out;                  /* files read now are this one's */

void SH4_CALL f_8C0329D2(Sh4Ctx *c);    /* syMalloc(bytes) */

static int available(int who)
{
    if (s_files[who] < 0) {
        uint8_t head[8];
        int fd;
        s_files[who] = 0;
        if (who != FAINTEAR && !available(FAINTEAR)) return 0;
        fd = s_fd[who] = plat_file_open_override(c_pack[who]);
        if (fd >= 0 && plat_file_read(fd, 0, head, 8) == 8 && !memcmp(head, "FAI1", 4)) {
            int n = head[4] < FILES ? head[4] : FILES;
            if (plat_file_read(fd, 8, s_file[who], n * 12) == n * 12) s_files[who] = n;     /* little-endian, as the Xbox is */
        }
    }
    return s_files[who] > 0;
}
static const PackFile *find(int who, uint32_t number)
{
    int i;
    for (i = 0; i < s_files[who]; i++) if (s_file[who][i].number == number) return &s_file[who][i];
    return 0;
}
int faintear_available(void) { return available(FAINTEAR); }
int faintear_playing(void) { return s_on == FAINTEAR; }
int guest_playing(void) { return s_on; }                /* any of them */
static const char *const c_story[WHO] = { 0, "FAI", "ONI", "NII" };
const char *story_of(void) { return c_story[s_on]; }    /* the folder of their scenes */

static float RDF(uint32_t a) { union { uint32_t i; float f; } u; u.i = RD32(a); return u.f; }
static void WRF(uint32_t a, float f) { union { uint32_t i; float f; } u; u.f = f; WR32(a, u.i); }

/* How fast she flies: the numbers in Crueltear's movement routines (8C10DB70: 1.75 times her
 * speed, or 0.73 with an enemy on the anchor; 8C10ED94 where she can't shoot). */
static void set_speeds(int on)
{
    static const uint32_t at[8] = { 0x8C10E274u, 0x8C10E28Cu, 0x8C10E2B0u, 0x8C10E39Cu, 0x8C10F3FCu, 0x8C10F414u, 0x8C10F430u, 0x8C10F50Cu };
    static const float speed[WHO][8] = { { 2.0f, 1.5f, 2.5f, 3.5f, 2.0f, 1.5f, 2.5f, 3.5f },
                                       { 1.46f, 1.095f, 4.375f, 6.125f, 2.5f, 2.0f, 3.0f, 3.5f },
                                       { 2.2f, 1.65f, 2.9f, 4.0f, 2.2f, 1.65f, 2.75f, 3.5f },          /* he is a little quicker than the sisters, */
                                       { 1.75f, 1.3f, 2.2f, 3.1f, 1.75f, 1.3f, 2.2f, 3.1f } };          /* and she a little slower */
    int i;
    for (i = 0; i < 8; i++) WRF(at[i], speed[on][i]);
}
void faintear_choose(int who)
{
    if (who && !available(who)) who = 0;
    if (who != s_on) set_speeds(who);
    s_on = who;
}

/* Read file number r4 of DATA00.BIN into new memory; returns it. */
void h_load_file(Sh4Ctx *c, Sh4Fn original)
{
    const PackFile *f = s_hand_out ? find(s_hand_out, R(4)) : 0;
    if (f) {
        uint32_t n = R(4);
        R(4) = f->size + 8;                             /* the game asks for 8 more too */
        f_8C0329D2(c);
        if (R(0) && plat_file_read(s_fd[s_hand_out], (long)f->offset, SH4_RAMP(R(0)), (long)f->size) == (long)f->size) return;
        R(4) = n;
    }
    original(c);
}

/* Read the player's model, textures and motions. */
void h_player_files(Sh4Ctx *c, Sh4Fn original)
{
    s_hand_out = s_on;
    original(c);
    s_hand_out = 0;
    s_trail_count = 0;
    player_starts();
    if (s_on) load_voices(s_on);
}

/* ---- character select ----
 * The game's screen has a cursor of 0 or 1 and draws portrait, name, shot icon and ship by
 * that number. s_who is the real choice, 0-4, with the cursor at 1 for 2 (Faintear), 3
 * (Onion Mastori) and 4 (Niigi); their pictures are further sets of textures, exchanged with Crueltear's
 * while they are the ones to be drawn. */
#define PLAY_DATA  0x8C24FD0Cu
#define SELECT     0x8C24D8D4u          /* -> +12 state (2 = changing, 3 = waiting), +16 frames, +20 cursor */
#define TEXNAMES   0x8C24F808u          /* the screen's 10 textures, 12 bytes each, +8 the texture */
#define SHIPS      0x8C24F800u          /* two models */
#define CRU_NAME   0x8C1AD774u          /* "crus08_nt.nj" */
static int s_select, s_who, s_from;
static int s_can[1 + WHO];              /* who can be chosen, numbered as s_who */
static struct { uint32_t table, set, ship; } s_art[WHO];

/* The texture memory has no room for more than three sets on this screen: the guests' are in our own memory. */
static const long c_set[3] = { 0x80000, 0x20000, 0x8000 };
static uint8_t *s_kept[WHO][3];
static int s_drawn;                     /* whose pictures are in her textures */
extern uint8_t *g_vram;
void sh4_vram_written(uint32_t off, uint32_t len);      /* runtime/sh4rt.c */

static void turn_picture(uint32_t texture, uint8_t *mine, long size)    /* exchange what a texture shows with what we keep */
{
    uint32_t at = (RD32(RD32(texture) + 4) & 0x1FFFFFu) << 3, i;
    uint32_t *a = (uint32_t *)(void *)(g_vram + at), *b = (uint32_t *)(void *)mine;
    if (!mine || at + (uint32_t)size > 0x800000u) return;
    for (i = 0; i < (uint32_t)size / 4; i++) { uint32_t t = a[i]; a[i] = b[i]; b[i] = t; }
    sh4_vram_written(at, (uint32_t)size);
}

int scene_available(const char *who, const char *name);  /* sdk/scene.c */
void SH4_CALL f_8C032AA0(Sh4Ctx *c);    /* syFree(p) */
void SH4_CALL f_8C0C9638(Sh4Ctx *c);    /* load textures(table of 36-byte names and numbers, texnames, how many) */
void SH4_CALL f_8C0C93C4(Sh4Ctx *c);    /* free textures */
void SH4_CALL f_8C0C8A10(Sh4Ctx *c);    /* load a model(name, number, textures) */
void SH4_CALL f_8C0C8970(Sh4Ctx *c);    /* free a model */
void SH4_CALL f_8C18C810(Sh4Ctx *c);    /* voice(whose, line) */
void SH4_CALL f_8C030A36(Sh4Ctx *c);    /* pad(port): +16 = newly pressed */

static void exchange(int who)
{
    static const int place[3] = { 1, 6, 9 };
    int i;
    uint32_t t;
    if (who != s_drawn) {                               /* a guest's pictures and Faintear's change places in the texture memory */
        for (i = 0; i < 3; i++) {
            uint32_t at = s_art[FAINTEAR].table + 108 + 12u * (uint32_t)i + 8;
            if (s_drawn != FAINTEAR) turn_picture(at, s_kept[s_drawn][i], c_set[i]);
            if (who != FAINTEAR) turn_picture(at, s_kept[who][i], c_set[i]);
        }
        s_drawn = who;
    }
    for (i = 0; i < 3; i++) {
        uint32_t a = TEXNAMES + 12u * (uint32_t)place[i] + 8, b = s_art[FAINTEAR].table + 108 + 12u * (uint32_t)i + 8;
        t = RD32(a); WR32(a, RD32(b)); WR32(b, t);
    }
    t = RD32(SHIPS + 4); WR32(SHIPS + 4, s_art[who].ship); s_art[who].ship = t;
}

static void drop_kept(int who)
{
    int i;
    for (i = 0; i < 3; i++) { free(s_kept[who][i]); s_kept[who][i] = 0; }
}

/* Load the select screen's pictures. */
void h_select_load(Sh4Ctx *c, Sh4Fn original)
{
    int i, who, story;
    uint32_t t;
    original(c);
    s_select = 1; s_who = s_from = 0; s_drawn = FAINTEAR;
    memset(s_art, 0, sizeof s_art);
    memset(s_can, 0, sizeof s_can);
    s_can[0] = s_can[1] = 1;
    story = RD32(RD32(PLAY_DATA) + 0xAC) == 2;
    if (!available(FAINTEAR) || (story && !scene_available("FAI", "ST1_OP"))) return;       /* Story Mode needs her scenes */
    R(4) = 108 + 36;
    f_8C0329D2(c);
    if (!(t = R(0))) return;
    memset(SH4_RAMP(t), 0, 108 + 36);
    for (i = 0; i < 3; i++) { WR32(t + 36u * (uint32_t)i, '_'); WR32(t + 36u * (uint32_t)i + 32, 0x900u + (uint32_t)i); }
    s_hand_out = FAINTEAR;
    R(4) = t; R(5) = t + 108; R(6) = 3;
    f_8C0C9638(c);
    s_art[FAINTEAR].set = R(0);
    s_art[FAINTEAR].table = t;
    for (who = FAINTEAR; who < WHO; who++) {
        if (who != FAINTEAR) {
            if (!available(who) || (story && !scene_available(c_story[who], "ST1_OP"))) continue;
            for (i = 0; i < 3; i++) {
                const PackFile *f = find(who, 0x900u + (uint32_t)i);
                if (!f || (long)f->size < c_set[i] + 32 || !(s_kept[who][i] = (uint8_t *)malloc((size_t)c_set[i]))
                    || plat_file_read(s_fd[who], (long)f->offset + 32, s_kept[who][i], c_set[i]) != c_set[i]) break;
            }
            if (i < 3) { drop_kept(who); continue; }
        }
        s_hand_out = who;
        R(4) = CRU_NAME; R(5) = 0x45F; R(6) = 0;
        f_8C0C8A10(c);
        s_art[who].ship = R(0);
        load_voices(who);
        s_can[1 + who] = 1;
    }
    s_hand_out = 0;
}

void h_select_free(Sh4Ctx *c, Sh4Fn original)
{
    int who;
    original(c);
    s_select = 0;
    for (who = WHO - 1; who >= FAINTEAR; who--) {
        drop_kept(who);
        if (s_art[who].ship) { R(4) = s_art[who].ship; f_8C0C8970(c); }
    }
    if (s_art[FAINTEAR].table) {
        R(4) = s_art[FAINTEAR].set; f_8C0C93C4(c);
        R(4) = s_art[FAINTEAR].table; f_8C032AA0(c);
    }
    memset(s_art, 0, sizeof s_art);
    free_voices(s_on);                                  /* the others were only looked at */
}

static int s_select_frame, s_say;
static void say_as(int who, uint32_t line);

/* One frame of the screen. */
void h_select_frame(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t s = RD32(SELECT), r4 = R(4), pressed;
    int cursor, state, swapped;
    if (!s_can[2]) { original(c); return; }
    R(4) = 0;
    f_8C030A36(c);
    pressed = RD32(R(0) + 16);
    R(4) = r4;
    state = (int)RD32(s + 12);
    cursor = (int)RD32(s + 20);
    swapped = (state == 2 && RD32(s + 16) <= 15 ? s_from : s_who) - 1;      /* first the old one leaves, then the new one comes */
    if (swapped > 0) exchange(swapped);
    s_select_frame = 1; s_say = -1;
    original(c);
    s_select_frame = 0;
    if (swapped > 0) exchange(swapped);
    if ((int)RD32(s + 20) != cursor && (pressed & 0xC0C0)) {                /* the game has moved between its two */
        s_from = s_who;
        do s_who = (s_who + (pressed & 0x4040 ? WHO : 1)) % (1 + WHO); while (!s_can[s_who]);
        WR32(s + 20, s_who != 0);
    }
    if (s_say >= 0) {
        if (s_who >= 2) say_as(s_who - 1, (uint32_t)s_say);
        else { R(4) = (uint32_t)s_who + 1; R(5) = (uint32_t)s_say; f_8C18C810(c); }
    }
}

/* Its drawing routines (r4: how, r5: whom). */
void h_select_draw(Sh4Ctx *c, Sh4Fn original)
{
    if (s_select && s_can[2]) {
        uint32_t s = RD32(SELECT);
        R(5) = (RD32(s + 12) == 2 && RD32(s + 16) <= 15 ? s_from : s_who) != 0;
    }
    original(c);
}

/* The character of the game that starts now (r4). */
void h_set_character(Sh4Ctx *c, Sh4Fn original)
{
    faintear_choose(s_select && s_who >= 2 && R(4) == 1 ? s_who - 1 : 0);
    original(c);
}

/* ---- their voices ---- (files 0xA00 + n: Faintear's AHX as on the PS2 disc, the guests' ADX) */
#define VOLUME     0x8C29C4ACu          /* sound volume, tenths of a dB, 0 or less */
int gain_q12(int vol);                  /* sdk/mwsnd.c */
int talk_clips(void);                   /* sdk/talk.c */
enum { VOICES = 24 };
static struct { uint8_t *d; uint32_t size; } s_voice[WHO][VOICES];
static int s_speaking, s_as_exelica;

static void load_voices(int who)        /* all of them, some 250 KB: no disc access in the middle of a fight */
{
    uint32_t n;
    for (n = 0; n < VOICES; n++) {
        const PackFile *f = find(who, 0xA00u + n);
        uint8_t *d;
        if (!f || s_voice[who][n].d || !(d = (uint8_t *)malloc(f->size))) continue;
        if (plat_file_read(s_fd[who], (long)f->offset, d, (long)f->size) != (long)f->size) { free(d); continue; }
        s_voice[who][n].d = d; s_voice[who][n].size = f->size;
    }
}

static void free_voices(int keep)      /* all but one character's */
{
    int who, n;
    for (who = FAINTEAR; who < WHO; who++) for (n = 0; n < VOICES && who != keep; n++) { free(s_voice[who][n].d); s_voice[who][n].d = 0; }
}
void faintear_rest(void) { clip_stop(CLIP_PLAYER); s_speaking = 0; free_voices(0); }    /* nobody plays: the opening movie needs the memory */

static void clip(int who, int n)
{
    uint8_t *d;
    if (n < 1 || n >= VOICES || !s_voice[who][n].d || !(d = (uint8_t *)malloc(s_voice[who][n].size))) return;
    memcpy(d, s_voice[who][n].d, s_voice[who][n].size);
    s_speaking = clip_start(CLIP_PLAYER, d, (long)s_voice[who][n].size);
}

/* The game's lines: 0 chosen, 1 looked at, 2 and 3 hit, 4 hit with no ship left, 5 next ship,
 * 6 the last one, 7 power up, 8 full power, 9-12 an enemy thrown, 13 bomb, 14 the last bomb,
 * 15 a bomb found. */
static void say_as(int who, uint32_t line)
{
    static const uint8_t hers[20] = { 1, 2, 3, 4, 5, 6, 6, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20 };
    clip(who, who != FAINTEAR ? (line < 16 ? (int)line + 1 : 0) : line < 20 ? hers[line] : 0);     /* the guests' are in the game's order */
}
static void say(uint32_t line) { say_as(s_on, line); }

int faintear_clips(void) { return s_speaking; }         /* sdk/movie.c: something to mix with the game's sound? */

int faintear_frame(void)                /* every picture the game makes: sdk/ta.c */
{
    if (!s_speaking) return 0;
    if (!clip_playing(CLIP_PLAYER)) {
        clip_stop(CLIP_PLAYER);
        s_speaking = 0;
        if (!talk_clips()) g_clip_gain = 256;
        return 0;
    }
    clips_pump();
    g_clip_gain = gain_q12((int)RD32(VOLUME)) >> 4;
    return 1;
}

/* A voice: r4 whose (1 Exelica, 2 Crueltear, ...), r5 the line. */
void h_voice(Sh4Ctx *c, Sh4Fn original)
{
    if (s_select_frame) { s_say = (int)R(5); return; }                  /* whose is only known after the frame */
    if (s_on && (R(4) == 2 || (R(4) == 1 && s_as_exelica))) { say(R(5)); return; }
    original(c);
}

/* ---- weapons ----
 *
 * LASER F: two beams made of pieces, 20 pixels a frame, that stay beside her as she moves; 16
 * frames of beam and 16 of rest. The pieces are the game's own shot objects (8C0F5FDC) with
 * the kinds below, so that enemies are hit, scored and shown as by any other shot; only how
 * they move and look is done here. From the PS2 program: 2BE720 (fire), 2C4DC0 (a new one),
 * 2C6830 (each frame), 2C7250 and 2C72E0 (draw). */
#define PLAYER     0x8C27FCC8u
#define SHOT_MOVE  0x8C0F716Cu
#define SHOT_DRAW  0x8C0F8350u
#define TEXTURES   0x8C280114u          /* the player's; the third is the beam's */
#define SCRATCH    0x8C1BAB24u          /* 160 bytes never used: the end of the shots' table of routines */
enum { GLOW = 0x100, HEAD, MIDDLE, TAIL, RIGHT = 0x10, BUBBLE = 0x200, SIDE, BURST, RING = 0x300, PEN, ORB, SPARK, DOME, DOT, UPRIGHT = 0x4000 };      /* a sprite's angle: 0 lies on its side */
static float s_trail[8][2];             /* where the muzzle was: now, a frame ago, ... */

void SH4_CALL f_8C0BFABC(Sh4Ctx *c);    /* shot button held? */
void SH4_CALL f_8C18C804(Sh4Ctx *c);    /* sound effect(number, 1) */
void SH4_CALL f_8C0F5FDC(Sh4Ctx *c);    /* new shot(type, slot, position, angle, speed) */
void SH4_CALL f_8C0F5F60(Sh4Ctx *c);    /* free a shot */
void SH4_CALL f_8C0F63D4(Sh4Ctx *c);    /* new muzzle flash: the same */
void SH4_CALL f_8C0142B8(Sh4Ctx *c);    /* (position r4 on the stack of matrices: as before a projection) */
void SH4_CALL f_8C01DAD8(Sh4Ctx *c);    /* project(position, x, y) */
void SH4_CALL f_8C0DA2A0(Sh4Ctx *c);    /* does it hit something? */
void SH4_CALL f_8C0BCB88(Sh4Ctx *c);    /* sparks */
void SH4_CALL f_8C0F34B4(Sh4Ctx *c);
void SH4_CALL f_8C01DA00(Sh4Ctx *c);    /* set the colour(a, r, g, b) */
void SH4_CALL f_8C010222(Sh4Ctx *c);    /* njColorBlendingMode */
void SH4_CALL f_8C17E8E0(Sh4Ctx *c);    /* draw a sprite(sprite, number, attributes, depth) */

static void texanim(int i, int u, int v, int u2, int v2)        /* one of 32 x 40 pixels */
{
    uint32_t a = SCRATCH + 8 + 20u * (uint32_t)i;
    int k, q[8];
    q[0] = 32; q[1] = 40; q[2] = 16; q[3] = 20; q[4] = u * 2; q[5] = v * 2; q[6] = u2 * 2; q[7] = v2 * 2;       /* 256 = all of the texture */
    for (k = 0; k < 8; k++) WR16(a + 2u * (uint32_t)k, (uint16_t)q[k]);
    WR32(a + 16, 2);
}

static void new_shot(Sh4Ctx *c, uint32_t type, uint32_t slot, const float *at, uint32_t angle, float speed)
{
    uint32_t p = R(15) -= 16;
    WRF(p, at[0]); WRF(p + 4, at[1]); WRF(p + 8, at[2]);
    R(4) = type; R(5) = slot; R(6) = p; R(7) = angle; FR(4) = speed;
    f_8C0F5FDC(c);
    R(15) += 16;
}

static void new_piece(Sh4Ctx *c, int kind, const float *at, uint32_t level)
{
    uint32_t before = RD32(0x8C27FA60u), o;
    float bright = 0.6f + 0.1f * (float)(int)level;
    new_shot(c, 0, 127, at, 0, 20.0f);
    o = RD32(0x8C27FA60u);                              /* the newest is the first of the list */
    if (o == before || !SH4_IS_RAM(o)) return;
    WR32(o, (uint32_t)kind);
    WRF(o + 16, 1.26f); WRF(o + 20, 0.2f + 0.1f * (float)(int)level);
    WR32(o + 24, 0);
    WR32(o + 28, SCRATCH);
    WR32(o + 32, SCRATCH + 8 + 20u * (uint32_t)((kind & 15)));
    WRF(o + 64, 0.0f);                                  /* how far it has come */
    WRF(o + 76, 1.0f); WRF(o + 80, bright); WRF(o + 84, bright); WRF(o + 88, 1.0f);
    WR32(o + 96, SHOT_MOVE); WR32(o + 100, SHOT_DRAW);
}

static void flash(Sh4Ctx *c, const float *at)
{
    uint32_t p = R(15) -= 16;
    WRF(p, at[0]); WRF(p + 4, at[1]); WRF(p + 8, at[2]);
    R(4) = 10; R(5) = 127; R(6) = p; R(7) = 0; FR(4) = 16.0f;
    f_8C0F63D4(c);
    R(15) += 16;
}

/* Onion Mastori's bubbles, after the bubble shot of Radirgy. The large ones go straight up from
 * him; one that touches an enemy slows down and wears it away for as long as they overlap (o +72
 * times at most), then goes on or bursts. From the units beside him small ones drift outwards
 * and burst after a while, or at the first enemy, and the burst hits what is around it.
 * Own numbers of such an object: +64 frames, +68 what +72 was when last looked at, +92 how
 * many frames since it last touched something, +48 and +52 its speed. */
static void new_bubble(Sh4Ctx *c, uint32_t kind, const float *at, float vx, float vy, uint32_t level)
{
    uint32_t before = RD32(0x8C27FA60u), o, hits = kind == BUBBLE ? 7 + 2 * level : 3;
    new_shot(c, 0, 127, at, 0, vy);
    o = RD32(0x8C27FA60u);
    if (o == before || !SH4_IS_RAM(o)) return;
    WR32(o, kind);
    WRF(o + 16, 0.3f); WRF(o + 20, 0.3f);
    WR32(o + 24, UPRIGHT);
    WR32(o + 28, SCRATCH);
    WR32(o + 32, SCRATCH + 8);
    WRF(o + 48, vx); WRF(o + 52, vy);
    WR32(o + 64, level << 16);
    WR32(o + 68, hits); WR32(o + 72, hits);
    WRF(o + 76, 1.0f); WRF(o + 80, 1.0f); WRF(o + 84, 1.0f); WRF(o + 88, 1.0f);
    WR32(o + 92, 99);
    WR32(o + 96, SHOT_MOVE); WR32(o + 100, SHOT_DRAW);
}

static void onion_fires(Sh4Ctx *c, uint32_t o, const float *at, uint32_t count, uint32_t level)
{
    float p[3];
    if (level > 2) level = 2;
    p[2] = at[2];
    if (count == 1) { R(4) = 12; R(5) = 1; f_8C18C804(c); }
    if ((count & 7) == 1) {
        p[0] = at[0] + (count & 8 ? 5.0f : -5.0f); p[1] = at[1] + 6.0f;
        new_bubble(c, BUBBLE, p, 0.0f, 11.0f, level);
        flash(c, p);
    }
    if (count == 5) {
        int side;
        for (side = -1; side <= 1; side += 2) {
            p[0] = at[0] + 26.0f * (float)side; p[1] = at[1] - 4.0f;
            new_bubble(c, SIDE, p, 4.2f * (float)side, 7.5f, level);
        }
    }
    WR32(o + 0xEC, count >= 16 ? 0 : count + 1);
}

static void bubble_bursts(uint32_t o)   /* it becomes a ring that grows for 10 frames */
{
    int side = RD32(o) == SIDE;
    WR32(o, BURST);
    WR32(o + 32, SCRATCH + 28);
    WR32(o + 64, RD32(o + 64) & 0xFFFF0000u);
    WR32(o + 72, side ? 3 : 0);                         /* a large one has done its work: only the look of it */
    WR32(o + 68, side ? 3 : 0);
}

static void bubble_moves(Sh4Ctx *c, uint32_t o)
{
    uint32_t kind = RD32(o), age = (RD32(o + 64) & 0xFFFFu) + 1, level = RD32(o + 64) >> 16, p;
    float x, y, vx = RDF(o + 48), vy = RDF(o + 52), size, full, reach;
    int hits = (int)RD32(o + 72), since = (int)RD32(o + 92) + 1;
    WR32(o + 64, level << 16 | age);
    if (hits < (int)RD32(o + 68)) since = 0;            /* it has touched something */
    WR32(o + 68, (uint32_t)hits); WR32(o + 92, (uint32_t)since);
    if (kind == BUBBLE) {
        if (since < 5) vy = 1.6f;                       /* it holds on, and lets go when nothing is left */
        else if (vy < 11.0f) vy += 1.4f;
        if (hits <= 0) { bubble_bursts(o); kind = BURST; age = 0; vy = 0.0f; }
    } else if (kind == SIDE) {
        vx *= 0.975f; vy *= 0.985f;
        if (age > 34 || hits < 3) { bubble_bursts(o); hits = 3; kind = BURST; age = 0; vx = vy = 0.0f; }
    } else if (age > 10) { R(4) = o; f_8C0F5F60(c); return; }
    WRF(o + 48, vx); WRF(o + 52, vy);
    if (kind == BURST) {
        size = 0.9f + 1.3f * (float)(int)age / 10.0f;
        WRF(o + 16, size); WRF(o + 20, size);
        WRF(o + 76, 1.0f - (float)(int)age / 11.0f);
        reach = 40.0f;
    } else {                                            /* blown up in its first frames, then it wobbles */
        float wave = (float)sin((float)(int)age * (since < 5 ? 1.1f : 0.45f)) * (since < 5 ? 0.10f : 0.05f);
        full = kind == SIDE ? 1.0f + 0.1f * (float)(int)level : 1.7f + 0.25f * (float)(int)level;
        size = age < 8 ? full * (0.35f + 0.65f * (float)(int)age / 8.0f) : full;
        WRF(o + 16, size * (1.0f + wave)); WRF(o + 20, size * (1.0f - wave));
        reach = 17.0f * size;
    }
    x = RDF(o + 36) + vx; y = RDF(o + 40) + vy;
    WRF(o + 36, x); WRF(o + 40, y);
    R(4) = o + 36; R(5) = o + 4;
    f_8C0142B8(c);
    p = R(15) -= 16;
    R(4) = o + 4; R(5) = p + 4; R(6) = p;
    f_8C01DAD8(c);
    WRF(o + 4, RDF(p + 4)); WRF(o + 8, RDF(p));
    R(15) += 16;
    if (x < -350.0f || x > 350.0f || y > 270.0f || y < -270.0f || age > 400) { R(4) = o; f_8C0F5F60(c); return; }
    if (hits <= 0 || (age & 1)) return;                 /* every other frame it can hit */
    p = R(15) -= 8;
    WR32(p, o); WR32(p + 4, o);
    R(4) = 1; R(5) = 0; R(6) = o + 36; R(7) = 0x8C0F7130u; FR(4) = reach;
    f_8C0DA2A0(c);
    R(15) += 8;
}

/* Niigi Gorgeous Blue, as in her own game. Tapping the button: halos, three abreast, from her
 * and from the two orbs beside her, that grow into a wall as they rise. Holding it: the orbs
 * go, she lifts her cat, and its umbrella opens before her: what it touches is worn away, and
 * bullets end there. A circle around her shows how much of it is used up; then there are halos
 * again until it is back. Her bomb is a storm of flaming pens over the bomb of the game. */
#define MOTIONS    0x8C27FC28u          /* the player's 13; the eleventh is only played here */
enum { HOLD = 20, SHIELD = 330, REST = 200 };           /* frames: until it opens, that it lasts, until it is back */
static uint32_t s_orb[2];
static int s_pens;
static int s_held, s_used, s_rest, s_open;              /* open: 0 to 40, the umbrella's size */
/* where she is in the cat's motion (tools/enhanced/niigi.py makes it): over her head and into
   her hands, held there while it waves its paws, tossed and caught on her back; 0: not at all */
enum { LIFTED = 28, WAVES = 88, TOSS = 152, CAUGHT = 188 };
static int s_lift, s_wave;

static int hands_full(void)                             /* 0 to 12 */
{
    int n = s_lift < TOSS ? s_lift : CAUGHT - s_lift;
    return n < 12 ? n : 12;
}

static uint32_t new_of(Sh4Ctx *c, uint32_t kind, int picture, const float *at, float vx, float vy, uint32_t hits, float size)
{
    uint32_t before = RD32(0x8C27FA60u), o;
    new_shot(c, 0, 127, at, 0, vy);
    o = RD32(0x8C27FA60u);
    if (o == before || !SH4_IS_RAM(o)) return 0;
    WR32(o, kind);
    WRF(o + 16, size); WRF(o + 20, size);
    WR32(o + 24, UPRIGHT);
    WR32(o + 28, SCRATCH); WR32(o + 32, SCRATCH + 8 + 20u * (uint32_t)picture);
    WRF(o + 48, vx); WRF(o + 52, vy);
    WR32(o + 64, 0); WR32(o + 72, hits);
    WRF(o + 76, 1.0f); WRF(o + 80, 1.0f); WRF(o + 84, 1.0f); WRF(o + 88, 1.0f);
    WR32(o + 96, SHOT_MOVE); WR32(o + 100, SHOT_DRAW);
    return o;
}

static float orb_x(int i) { float near = 37.0f * (1.0f - (float)hands_full() / 12.0f); return RDF(PLAYER + 88) + (i ? near : -near); }
static float orb_y(int i) { static unsigned t; t += !i; return RDF(PLAYER + 92) + 4.0f + 3.0f * (float)sin((float)t * 0.09f + 3.14159f * (float)i); }

static void niigi_fires(Sh4Ctx *c, uint32_t o, const float *at, uint32_t count, uint32_t level)
{
    if (level > 2) level = 2;
    if (s_lift) { WR32(o + 0xEC, 1); return; }          /* both hands are full */
    if (count == 1) { R(4) = 12; R(5) = 1; f_8C18C804(c); }
    if (count % 3 == 1 && count < 10) {
        float p[3];
        int i;
        p[2] = at[2];
        for (i = -1; i <= 1; i++) {
            p[0] = at[0] + 21.0f * (float)i; p[1] = at[1] + 8.0f;
            new_of(c, RING, 0, p, 1.35f * (float)i, 12.0f, 1 + (level > 1), 0.5f + 0.08f * (float)(int)level);
        }
    }
    WR32(o + 0xEC, count >= 12 ? 0 : count + 1);
}

/* after the game's own frame: is the umbrella open, and her motion with it */
static void niigi_umbrella(Sh4Ctx *c, uint32_t player)
{
    uint32_t actor = RD32(player + 8);
    float x = RDF(player + 88), y = RDF(player + 92), p[3];
    int i, may = RD32(player + 0xE0) && RD32(player + 0xA8) < 8 && !(SH4_IS_RAM(actor) && RD32(actor + 0x728));
    f_8C0BFABC(c);
    s_held = R(0) ? s_held + 1 : 0;
    if (s_rest) s_rest--;
    if (RD32(player + 0xA8) >= 8) s_lift = s_open = 0;
    if (may && s_held > HOLD && !s_rest && s_used < SHIELD && s_lift < TOSS) {
        if (s_lift < LIFTED) s_lift++;
        else { if (s_open < 40) s_open += 4; s_wave++; s_used++; }
    } else if (s_lift) {
        if (s_used >= SHIELD) s_rest = REST;
        if (s_open) { s_open -= 8; if (s_open < 0) s_open = 0; s_wave++; }
        else if (s_lift < LIFTED) { s_lift -= 2; if (s_lift < 0) s_lift = 0; }      /* let go too soon */
        else if (s_lift < TOSS) { s_lift = TOSS; s_wave = 0; }
        else if (++s_lift >= CAUGHT) s_lift = 0;
    }
    if (s_rest) s_used = SHIELD * s_rest / REST;
    else if (!s_lift && s_used) { s_used -= 2; if (s_used < 0) s_used = 0; }
    if (!s_open) return;
    p[2] = RDF(player + 96);
    for (i = 0; i < 24; i++) {                          /* the circle: 24 dots, the used ones orange */
        float a = 3.14159f + 6.28319f * (float)i / 24.0f;
        uint32_t o;
        p[0] = x + 25.0f * (float)sin(a); p[1] = y + 25.0f * (float)cos(a);
        o = new_of(c, DOT, 5, p, 0.0f, 0.0f, 0, 1.25f);
        if (!o) break;
        if (i * SHIELD < s_used * 24) { WRF(o + 84, 0.55f); WRF(o + 88, 0.1f); }
        else { WRF(o + 80, 0.35f); WRF(o + 84, 0.5f); }
    }
    {
        uint32_t o;
        p[0] = x; p[1] = y + 25.0f;
        o = new_of(c, DOME, 4, p, 0.0f, 0.0f, 100, 0.35f + 0.65f * (float)s_open / 40.0f);
        if (o) for (i = 0; i < 2; i++) {                /* 1 hurts enemies as a shot does, 13 ends bullets */
            uint32_t q = R(15) -= 8;
            WR32(q, o); WR32(q + 4, o);
            R(4) = i ? 13 : 1; R(5) = 0; R(6) = o + 36; R(7) = 0x8C0F7130u; FR(4) = 34.0f;
            f_8C0DA2A0(c);
            R(15) += 8;
        }
    }
}

/* each frame of hers: the orbs are there, and while she bombs, pens fly */
static void niigi_frame(Sh4Ctx *c, uint32_t player)
{
    uint32_t o = RD32(0x8C27FA60u);
    int i, n, seen[2] = { 0, 0 };
    float p[3];
    for (n = 0; n < 600 && SH4_IS_RAM(o); n++, o = RD32(o + 0xBC)) for (i = 0; i < 2; i++) if (o == s_orb[i] && RD32(o) == ORB) seen[i] = 1;
    p[2] = RDF(player + 96);
    for (i = 0; i < 2; i++) if (!seen[i]) { p[0] = orb_x(i); p[1] = orb_y(i); s_orb[i] = new_of(c, ORB, 3, p, 0.0f, 0.0f, 0, 1.3f); if (s_orb[i]) WR32(s_orb[i] + 68, (uint32_t)i); }
    if (RD32(player + 0xA8) == 9) s_pens = 1;           /* the bomb goes off; its light lasts longer than this state */
    else if (s_pens && ++s_pens > 100) s_pens = 0;
    if (s_pens > 1 && !(s_pens & 1)) {
        static uint32_t seed = 1;
        float way;
        seed = seed * 1103515245u + 12345u;
        way = ((float)(int)(seed >> 16 & 1023) / 1023.0f - 0.5f) * 1.7f;
        p[0] = RDF(player + 88) + way * 60.0f; p[1] = RDF(player + 92);
        o = new_of(c, PEN, 1, p, 15.0f * (float)sin(way), 15.0f * (float)cos(way), 4, 1.5f);
        if (o) WR32(o + 24, (UPRIGHT + (uint32_t)(int)(-way * 10430.4f)) & 0xFFFFu);
    }
}

static void her_shot_moves(Sh4Ctx *c, uint32_t o)
{
    uint32_t kind = RD32(o), age = RD32(o + 64) + 1, p;
    if (kind >= DOME && age > 1) { R(4) = o; f_8C0F5F60(c); return; }       /* made anew in each frame */
    float x = RDF(o + 36) + RDF(o + 48), y = RDF(o + 40) + RDF(o + 52);
    WR32(o + 64, age);
    if (kind == ORB) {
        int i = RD32(o + 68) != 0;
        if (s_on != NIIGI || s_orb[i] != o) { R(4) = o; f_8C0F5F60(c); return; }
        x = orb_x(i); y = orb_y(i);
        WRF(o + 76, (RD32(PLAYER + 0xE0) || RD32(PLAYER + 0xA8) == 9) && hands_full() < 12 ? 1.0f : 0.0f);         /* not there while she isn't, nor beside the umbrella */
        if (age % 6 == (uint32_t)i * 3 && RDF(o + 76) > 0.0f) {
            float at[3];
            at[0] = x + (float)((int)(age * 7 % 23) - 11); at[1] = y - 6.0f; at[2] = RDF(o + 44);
            new_of(c, SPARK, 6, at, (float)((int)(age * 5 % 9) - 4) * 0.08f, -2.2f, 0, 0.9f);
        }
    } else if (kind == SPARK) {
        if (age > 26) { R(4) = o; f_8C0F5F60(c); return; }
        WRF(o + 76, 1.0f - (float)(int)age / 27.0f);
    } else if (kind == RING) {                          /* small at first, then wider and wider */
        float size = RDF(o + 16);
        if (age < 14) { size += 0.055f; WRF(o + 16, size); WRF(o + 20, size); }
        else WRF(o + 48, 0.0f);
    } else if (kind == PEN) WR32(o + 32, SCRATCH + 8 + 20u * (1u + (age >> 2 & 1u)));       /* the flame flickers */
    WRF(o + 36, x); WRF(o + 40, y);
    R(4) = o + 36; R(5) = o + 4;
    f_8C0142B8(c);
    p = R(15) -= 16;
    R(4) = o + 4; R(5) = p + 4; R(6) = p;
    f_8C01DAD8(c);
    WRF(o + 4, RDF(p + 4)); WRF(o + 8, RDF(p));
    R(15) += 16;
    if (kind >= ORB) return;
    if (x < -330.0f || x > 330.0f || y < -250.0f || y > 260.0f) { R(4) = o; f_8C0F5F60(c); return; }
    if ((int)RD32(o + 72) > 0) {
        p = R(15) -= 8;
        WR32(p, o); WR32(p + 4, o);
        R(4) = 1; R(5) = 0; R(6) = o + 36; R(7) = 0x8C0F7130u; FR(4) = kind == PEN ? 22.0f : 18.0f * RDF(o + 16);
        f_8C0DA2A0(c);
        R(15) += 8;
        return;
    }
    p = R(15) -= 4;                                     /* it has hit: sparks */
    WR32(p, 0);
    R(4) = 13; R(5) = o + 36; R(6) = o + 48; R(7) = 0;
    f_8C0BCB88(c);
    WR32(p, 0);
    R(4) = 1; R(5) = o + 36; R(6) = o + 48; R(7) = 0;
    f_8C0F34B4(c);
    R(15) += 4;
    R(4) = o;
    f_8C0F5F60(c);
}

/* The player shoots (r4: the player). */
void h_fire(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t o = R(4), actor, count, level;
    float at[3];
    if (!s_on) { original(c); return; }
    actor = RD32(o + 8);
    count = RD32(o + 0xEC);
    level = RD32(o + 0xD8);
    at[0] = RDF(o + 112); at[1] = RDF(o + 116); at[2] = RDF(o + 120);
    if (RD32(actor + 0x728) == 4) {                     /* with an enemy on the anchor: single shots, where it is swung */
        uint32_t enemy = RD32(actor + 12), turn = enemy ? RD32(enemy + 0x1C4) : 0;
        if (turn <= 80000 || turn > 100000) return;
        if (count & 1) {
            uint32_t angle = (uint32_t)((int)-RDF(o + 84) >> 8) & 255;
            int i;
            if (count == 1 || count == 5) { R(4) = 12; R(5) = 1; f_8C18C804(c); }
            for (i = 0; i < 4; i++) new_shot(c, 4, 127, at, angle, (float)(22 - i % 3));
        }
        if (count) WR32(o + 0xEC, count >= 9 ? 0 : count + 1);
        return;
    }
    if (!count) return;
    if (s_on == ONION) { onion_fires(c, o, at, count, level); return; }
    if (s_on == NIIGI) { niigi_fires(c, o, at, count, level); return; }
    f_8C0BFABC(c);
    if (!R(0) && count < 16) { count = 16; WR32(o + 0xF4, 0); }         /* let go: the beam ends */
    if (count == 1) { R(4) = 13; R(5) = 1; f_8C18C804(c); }
    if (count < 17) {
        int kind = count == 1 ? HEAD : count == 16 ? TAIL : MIDDLE, side;
        for (side = 0; side < 2; side++) {
            float p[3];
            p[0] = at[0] + (side ? -12.0f : 12.0f); p[1] = at[1]; p[2] = at[2];
            new_piece(c, kind | (side ? 0 : RIGHT), p, level);
            if (kind == MIDDLE) new_piece(c, GLOW | (side ? 0 : RIGHT), p, level);
            p[0] = at[0] + (side ? -10.0f : 8.0f); p[1] -= 4.0f;
            if (!(count & 1)) flash(c, p);
        }
    }
    WR32(o + 0xEC, count >= 32 ? 0 : count + 1);
}

/* Each frame of a piece (r4). */
void h_shot_move(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t o = R(4), p;
    float x, y, way;
    if (RD32(o) < GLOW) { original(c); return; }
    if (RD32(o) >= RING) { her_shot_moves(c, o); return; }
    if (RD32(o) >= BUBBLE) { bubble_moves(c, o); return; }
    way = RDF(o + 64) + RDF(o + 52);
    WRF(o + 64, way);
    x = RDF(PLAYER + 112) + (RD32(o) & RIGHT ? 8.0f : -8.0f);
    y = RDF(PLAYER + 116) - 4.0f + way;
    WRF(o + 36, x); WRF(o + 40, y);
    R(4) = o + 36; R(5) = o + 4;
    f_8C0142B8(c);
    p = R(15) -= 16;
    R(4) = o + 4; R(5) = p + 4; R(6) = p;
    f_8C01DAD8(c);
    WRF(o + 4, RDF(p + 4)); WRF(o + 8, RDF(p));
    R(15) += 16;
    if (x < -320.0f || x > 320.0f || y < -240.0f || y > 240.0f) { R(4) = o; f_8C0F5F60(c); return; }
    if ((int)RD32(o + 72) > 0) {
        p = R(15) -= 8;
        WR32(p, o); WR32(p + 4, o);
        R(4) = 1; R(5) = 0; R(6) = o + 36; R(7) = 0x8C0F7130u; FR(4) = 20.0f;
        f_8C0DA2A0(c);
        R(15) += 8;
        return;
    }
    WRF(o + 40, y - 10.0f);                             /* it has hit */
    p = R(15) -= 4;
    WR32(p, 0);
    R(4) = 13; R(5) = o + 36; R(6) = o + 48; R(7) = 0;
    f_8C0BCB88(c);
    WR32(p, 0);
    R(4) = 1; R(5) = o + 36; R(6) = o + 48; R(7) = 0;
    f_8C0F34B4(c);
    R(15) += 4;
    R(4) = o;
    f_8C0F5F60(c);
}

static void blend(Sh4Ctx *c, uint32_t to) { R(4) = 1; R(5) = to; f_8C010222(c); }       /* 6 as always, 10 only adds light */
static void sprite(Sh4Ctx *c, uint32_t o)
{
    R(4) = o + 76; f_8C01DA00(c);
    R(4) = o + 4; R(5) = 0; R(6) = 35; FR(4) = -2.5f; f_8C17E8E0(c);
}

void h_shot_draw(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t o = R(4);
    if (RD32(o) < GLOW) { original(c); return; }
    if (RD32(o) >= BUBBLE) { sprite(c, o); return; }
    blend(c, 10);
    if ((RD32(o) & 15) != 0) sprite(c, o);
    else {                                              /* the glow: fainter and fainter where she was */
        float x = RDF(o + 4), alpha = 1.0f, red = RDF(o + 80);
        int i;
        uint32_t p = R(15) -= 24;
        for (i = 0; i < s_trail_count; i++) {
            WRF(p + 8, s_trail[i][0] + (RD32(o) & RIGHT ? 8.0f : -8.0f)); WRF(p + 12, RDF(o + 40)); WRF(p + 16, RDF(o + 44));
            R(4) = p + 8; R(5) = p + 4; R(6) = p;
            f_8C01DAD8(c);
            alpha -= 1.0f / (float)s_trail_count;
            WRF(o + 4, RDF(p + 4));
            WRF(o + 76, alpha); WRF(o + 80, alpha); WRF(o + 84, alpha);
            sprite(c, o);
        }
        R(15) += 24;
        WRF(o + 4, x); WRF(o + 76, 1.0f); WRF(o + 80, red); WRF(o + 84, red);
    }
    blend(c, 6);
}

/* a sprite of the guests' third texture: w x h on the screen; u, v from and to, of 256 */
static void picture(int i, int w, int h, int u, int v, int u2, int v2)
{
    uint32_t a = SCRATCH + 8 + 20u * (uint32_t)i;
    int k, q[8];
    q[0] = w; q[1] = h; q[2] = w / 2; q[3] = h / 2; q[4] = u; q[5] = v; q[6] = u2; q[7] = v2;
    for (k = 0; k < 8; k++) WR16(a + 2u * (uint32_t)k, (uint16_t)q[k]);
    WR32(a + 16, 2);
}

static void player_starts(void) { WR32(SCRATCH, 0); s_orb[0] = s_orb[1] = 0; s_pens = s_held = s_used = s_rest = s_open = s_lift = s_wave = 0; }   /* the sprites below are made anew */

/* Each frame of the player (r4). Her bomb is Exelica's: 8C110628 asks who it is. */
void h_player_frame(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t o = R(4);
    if (!s_on) { original(c); return; }
    if (RD32(SCRATCH) != TEXTURES) {
        WR32(SCRATCH, TEXTURES); WR32(SCRATCH + 4, 3);
        if (s_on == ONION) { picture(0, 40, 40, 0, 0, 128, 128); picture(1, 40, 40, 128, 0, 256, 128); }       /* bubble, burst */
        else if (s_on == NIIGI) { picture(0, 40, 20, 0, 0, 128, 64); picture(1, 16, 64, 128, 0, 160, 128); picture(2, 16, 64, 160, 0, 192, 128); picture(3, 18, 23, 0, 128, 40, 180); picture(5, 5, 5, 20, 184, 28, 192); picture(6, 10, 10, 0, 184, 16, 200); }
        else { texanim(0, 8, 72, 40, 104); texanim(1, 72, 0, 104, 40); }
        if (s_on == FAINTEAR) { texanim(2, 32, 0, 64, 40); texanim(3, 0, 0, 32, 40); }
    }
    if (s_on == NIIGI) {
        static unsigned t;
        int n = (int)(t++ >> 2 & 3), u = 64 + 96 * (n & 1), v = 130 + 62 * (n >> 1);
        picture(4, 86, 54, u, v, u + 96, v + 60);       /* the umbrella's pattern runs */
        niigi_frame(c, o);
        R(4) = o;
    }
    s_as_exelica = RD32(o + 0xA8) == 9;
    if (s_as_exelica) WR32(o + 0xB4, 0);
    original(c);
    if (s_as_exelica) WR32(o + 0xB4, 1);
    s_as_exelica = 0;
    if (s_on == NIIGI) niigi_umbrella(c, o);
    memmove(s_trail[1], s_trail[0], sizeof s_trail - sizeof s_trail[0]);
    s_trail[0][0] = RDF(o + 112); s_trail[0][1] = RDF(o + 116);
    if (s_trail_count < 8) s_trail_count++;
}

/* Draw the player in flight (r4): two motions at +0x88, a frame of each at +0x90, and how far
   from the one to the other at +0x98. Niigi and her cat have a motion of their own. */
void h_player_draw(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t o = R(4) + 0x88, was[5], cat = RD32(MOTIONS + 4 * 10);
    int i, lift = s_on == NIIGI && s_lift && RD32(R(4) + 0xA8) < 8 && SH4_IS_RAM(cat);
    if (lift) {
        for (i = 0; i < 5; i++) was[i] = RD32(o + 4u * (uint32_t)i);
        WR32(o, cat); WR32(o + 4, cat);
        i = s_wave % (2 * WAVES);
        WRF(o + 8, (float)(s_lift != LIFTED ? s_lift : LIFTED + (i < WAVES ? i : 2 * WAVES - i))); WRF(o + 12, RDF(o + 8)); WRF(o + 16, 0.0f);
    }
    original(c);
    if (lift) for (i = 0; i < 5; i++) WR32(o + 4u * (uint32_t)i, was[i]);
}

/* ---- enemies ----
 * A new enemy (8C0EA400, r4: what it is to be; +0x1B4 its health). The PS2 version gives them
 * 1.7 times the health against her, and in these twelve routines a factor of their own: the
 * bosses and the largest. (There the routine divides by 1.7 first.) */
void h_new_enemy(Sh4Ctx *c, Sh4Fn original)
{
    static const struct { uint32_t from, to; float factor; } own[] = {
        { 0x8C062040u, 0x8C0627B8u, 3.0f }, { 0x8C069C1Cu, 0x8C069D64u, 2.0f }, { 0x8C06B3ECu, 0x8C06B94Cu, 1.2f },
        { 0x8C0B1C24u, 0x8C0B1EF2u, 3.0f }, { 0x8C0CE9C0u, 0x8C0CF2C0u, 2.0f }, { 0x8C125FACu, 0x8C126BC4u, 3.2f },
        { 0x8C12EB94u, 0x8C12F648u, 2.6f }, { 0x8C13439Cu, 0x8C13493Au, 3.0f }, { 0x8C13F444u, 0x8C13FB28u, 3.4f },
        { 0x8C160D28u, 0x8C1611EAu, 2.9f }, { 0x8C165C74u, 0x8C166384u, 2.2f }, { 0x8C175A3Cu, 0x8C17629Au, 1.9f } };
    uint32_t at = R(4) + 0x1B4u, health = RD32(at), more;
    float factor = 1.7f;
    int i;
    if (s_on != FAINTEAR || !RD32(RD32(PLAY_DATA) + 40) || (int)health <= 0 || health > 100000000u) { original(c); return; }       /* not in the tutorial */
    for (i = 0; i < (int)(sizeof own / sizeof own[0]); i++) if (c->pr >= own[i].from && c->pr <= own[i].to + 2) factor = own[i].factor;
    more = (uint32_t)((float)(int)health * factor);
    WR32(at, more);
    original(c);
    if (RD32(at) == more) WR32(at, health);             /* the next one made from it starts from the same */
    else WR32(at, health > 1 ? health / 2 : 1);         /* the easiest setting has halved it */
}

/* ---- stage clear ---- (8C16F22C loads the picture; hers stand in for Crueltear's) */
void h_clear_load(Sh4Ctx *c, Sh4Fn original)
{
    s_hand_out = s_on;
    original(c);
    s_hand_out = 0;
}

/* ---- rankings ----
 * The save knows her scores as Crueltear's. Which of them are hers is kept apart, in a small
 * save of our own: ranking, score and stage of each (256 times the guest's number is added to the stage: 1 Onion Mastori, 2 Niigi). On
 * the screens such a row gets her strip
 * and name, and the first place her picture. */
#define RANKINGS   (RD32(0x8C26C0A4u))  /* 80 bytes each; a row: stage, character, name, score */
#define RANK_NAMES 0x8C27D844u          /* the screens' 6 textures, as TEXNAMES; 4 Exelica, 5 Crueltear */
#define RANK_SHEET 0x8C1B86ECu          /* their sprites (NJS_TEXANIM) */
#define MARKS_NAME "FAINTEAR.DAT"
static struct { uint32_t table, score, stage; } s_mark[64];
static int s_marks = -1, s_row_whose;
static struct { uint32_t names, set; } s_rank[WHO];
static uint32_t s_rank_table;

static int marked(int i) { uint32_t who = FAINTEAR + (s_mark[i].stage >> 8); return who < WHO ? (int)who : FAINTEAR; }

static int row_whose(uint32_t table, uint32_t row)      /* 0 = the game's own two */
{
    uint32_t r = RANKINGS + 80 * table + 16 * row;
    int i;
    if (s_marks < 0) {
        long n = faintear_available() ? plat_save_load(MARKS_NAME, s_mark, sizeof s_mark) : 0;
        s_marks = n > 0 ? (int)(n / (long)sizeof s_mark[0]) : 0;
    }
    if (table > 15 || row > 4 || !SH4_IS_RAM(r) || RD32(r + 4) != 1) return 0;
    for (i = 0; i < s_marks; i++) if (s_mark[i].table == table && s_mark[i].score == RD32(r + 12) && (s_mark[i].stage & 255) == RD32(r)) return marked(i);
    return 0;
}

/* A new score goes into a ranking. */
void h_rank_add(Sh4Ctx *c, Sh4Fn original)
{
    uint8_t before[7 * 80], *now;
    int i;
    if (!s_on) { original(c); return; }
    memcpy(before, SH4_RAMP(RANKINGS), sizeof before);
    original(c);
    now = SH4_RAMP(RANKINGS);
    for (i = 0; i < 35; i++) if (memcmp(now + 16 * i, before + 16 * i, 16)) {           /* the first that differs is the new one */
        uint32_t r = RANKINGS + 16u * (uint32_t)i;
        if (row_whose((uint32_t)i / 5, (uint32_t)i % 5) == s_on) break;
        if (s_marks >= 64) { memmove(s_mark, s_mark + 1, sizeof s_mark - sizeof s_mark[0]); s_marks = 63; }
        s_mark[s_marks].table = (uint32_t)i / 5; s_mark[s_marks].score = RD32(r + 12); s_mark[s_marks].stage = RD32(r) | (uint32_t)(s_on - FAINTEAR) << 8;
        s_marks++;
        plat_save_store(MARKS_NAME, s_mark, (long)(s_marks * (int)sizeof s_mark[0]));
        break;
    }
}

/* Whose is a row? (r4 the ranking, r5 the row). The screens ask just before they draw what depends on it. */
void h_rank_who(Sh4Ctx *c, Sh4Fn original)
{
    s_rank_table = R(4);
    s_row_whose = row_whose(R(4), R(5));
    original(c);
}

/* Load and free the screens' textures; hers too: her strip and name as a texture of the game's,
 * but her large picture only in our own memory, since the title screen leaves no room for it in
 * the texture memory. It changes places with Crueltear's when it is the one to be shown. */
#define PICTURE 0x80000L                /* 512 x 512, 16 bits */
static uint8_t *s_picture[WHO];
static int s_shown;                     /* whose is the one in the texture memory; 0 = Crueltear's */

#define LARGE (RANK_NAMES + 12 * 5 + 8)
static void show_picture(int who)
{
    if (!s_picture[who]) who = 0;
    if (who == s_shown) return;
    if (s_shown) turn_picture(LARGE, s_picture[s_shown], PICTURE);
    if (who) turn_picture(LARGE, s_picture[who], PICTURE);
    s_shown = who;
}

void h_rank_load(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t t, result;
    int i, who;
    original(c);
    result = R(0);
    memset(s_rank, 0, sizeof s_rank);
    s_shown = 0;
    row_whose(0, 0);                                    /* reads the marks */
    for (who = FAINTEAR; who < WHO; who++) {
        const PackFile *f = available(who) ? find(who, 0x904) : 0;
        int any = s_on == who;                          /* only if a score of theirs is there, or coming */
        for (i = 0; i < s_marks; i++) if (marked(i) == who) any = 1;
        if (!f || !any) continue;
        R(4) = 36 + 12;
        f_8C0329D2(c);
        if (!(t = R(0))) continue;
        memset(SH4_RAMP(t), 0, 36 + 12);
        WR32(t, '_'); WR32(t + 32, 0x903);
        s_hand_out = who;
        R(4) = t; R(5) = t + 36; R(6) = 1;
        f_8C0C9638(c);
        s_rank[who].set = R(0);
        s_hand_out = 0;
        s_rank[who].names = t + 36;
        if ((s_picture[who] = (uint8_t *)malloc(PICTURE)) != 0
            && plat_file_read(s_fd[who], (long)f->offset + 32, s_picture[who], PICTURE) != PICTURE) { free(s_picture[who]); s_picture[who] = 0; }
    }
    R(0) = result;
}
void h_rank_free(Sh4Ctx *c, Sh4Fn original)
{
    int who;
    show_picture(0);
    original(c);
    for (who = WHO - 1; who >= FAINTEAR; who--) if (s_rank[who].names) {
        R(4) = s_rank[who].set; f_8C0C93C4(c);
        R(4) = s_rank[who].names - 36; f_8C032AA0(c);
        s_rank[who].names = 0;
        free(s_picture[who]); s_picture[who] = 0;
    }
}

static void swap_words(uint32_t a, uint32_t b) { uint32_t t = RD32(a); WR32(a, RD32(b)); WR32(b, t); }

/* Draw sprite r4 of the sheet: 7 is Crueltear's name, 9 her strip. */
void h_rank_sprite(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t n = R(4), a = RANK_SHEET + 20 * n, page, names = s_rank[s_row_whose].names, was[2];
    if (!names || (n != 7 && n != 9)) { original(c); return; }
    s_row_whose = 0;
    page = RANK_NAMES + 12 * (n == 9) + 8;
    was[0] = RD32(a + 8); was[1] = RD32(a + 12);
    if (n == 7) { WR32(a + 8, 160u << 16); WR32(a + 12, 224u << 16 | 168); }            /* u, v from and to, of 256 */
    else { WR32(a + 8, 0); WR32(a + 12, 128u << 16 | 200); }
    swap_words(page, names + 8);
    original(c);
    swap_words(page, names + 8);
    WR32(a + 8, was[0]); WR32(a + 12, was[1]);
}

/* Draw the large picture beside a ranking: who is first in it. */
void h_rank_picture(Sh4Ctx *c, Sh4Fn original)
{
    show_picture(row_whose(s_rank_table, 0));
    original(c);
}
