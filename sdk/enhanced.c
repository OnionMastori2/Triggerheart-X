/* enhanced.c - optional extras from the player's own PS2 disc (Triggerheart Exelica
 * Enhanced). So far the music: when tools/enhanced/extract_enhanced.py has put the PS2's
 * arrangements in D:\data\xbox\enhanced, the AUDIO TYPE row of the options menu goes
 * STEREO, STEREO / ENHANCED, MONAURAL, MONAURAL / ENHANCED. With ENHANCED chosen,
 * the PS2's anime opening (OPENING.SFD) also plays where the game's own intro does, which it
 * replaces. Without the files nothing changes anywhere. With them ENHANCED is on until
 * switched off; the choice is kept in its own small save file, so the game's save stays
 * as it is.
 */
#include <string.h>
#include "sh4rt.h"
#include "platform.h"
#include "movie.h"

void maple_press(unsigned short buttons);       /* sdk/maple.c */

#define AUDIO_LABELS  0x8C1CE0B0u       /* 2 pointers: STEREO, MONAURAL */
#define GAME_DATA     0x8C24FD0Cu       /* -> game data; +0xC8 audio type (0 stereo, 1 mono) */
#define NAME_ENHANCED "ENHANCED.DAT"
#define TEXT          0x8C001C00u       /* unused BIOS work area, after sdk/gdfs.c's tables */

extern int g_alt;                       /* 1 = English */
static int s_have, s_on, s_in_options, s_gallery;
static int s_track = -1;                /* looping track playing now */

void SH4_CALL f_8C04D3F8(Sh4Ctx *c);    /* ADXT_StartFname(adxt, fname) */
void SH4_CALL f_8C18C6E4(Sh4Ctx *c);    /* play a looping track(n) */

static int track_file(int n, char *name)
{
    static const unsigned char have[] = { 0, 1, 10, 13, 14, 15, 16, 18, 19, 20, 22, 24, 26, 28 };
    unsigned i;
    for (i = 0; i < sizeof have; i++) if (have[i] == n) {
        strcpy(name, "ENHANCED\\T00.ADX");
        name[10] = (char)('0' + n / 10); name[11] = (char)('0' + n % 10);
        return 1;
    }
    return 0;
}

static uint32_t put_text(uint32_t a, const char *s)
{
    memcpy(SH4_RAMP(a), s, strlen(s) + 1);
    return a;
}
static void labels(void)
{
    if (!s_have) return;
    WR32(AUDIO_LABELS, put_text(TEXT, s_on ? "STEREO / ENHANCED" : "STEREO"));
    WR32(AUDIO_LABELS + 4, put_text(TEXT + 32, s_on ? "MONAURAL / ENHANCED" : "MONAURAL"));
}

void enhanced_init(void)
{
    char v = 0, name[32];
    int h;
    track_file(20, name);
    h = plat_file_open_override(name);
    { int gallery_available(void); s_gallery = gallery_available(); }
    s_have = h >= 0; s_on = s_have; s_track = -1;
    if (!s_have) return;
    plat_file_close(h);
    if (plat_save_load(NAME_ENHANCED, &v, 1) == 1) s_on = v == 1;
    labels();
}

/* ADXT_StartAfs(adxt, partition, file): music is partition 0, voices partition 1. */
void h_adxt_start_afs(Sh4Ctx *c, Sh4Fn original)
{
    char name[32];
    if (s_have && s_on && R(5) == 0 && track_file((int)R(6), name)) {
        int h = plat_file_open_override(name);      /* a missing one plays the Dreamcast's */
        if (h >= 0) {
            plat_file_close(h);
            R(5) = put_text(TEXT + 64, name);
            f_8C04D3F8(c);
            return;
        }
    }
    original(c);
}

void h_play_loop(Sh4Ctx *c, Sh4Fn original) { s_track = (int)R(4); original(c); }

#define TRACK_INTRO 3                   /* played once, with the game's intro after the logos */
void h_play_once(Sh4Ctx *c, Sh4Fn original)
{
    s_track = -1;
    if (s_have && s_on && R(4) == TRACK_INTRO && movie_play("ENHANCED\\OPENING.SFD"))
        maple_press(0x08);              /* the opening stands in for the intro: Start goes on to the title */
    original(c);
}

void h_options_screen(Sh4Ctx *c, Sh4Fn original)
{
    s_in_options = 1;
    original(c);
    s_in_options = 0;
}

/* Apply an audio type (r4): the menu passes the one it meant to set, not what was set. */
void h_apply_audio(Sh4Ctx *c, Sh4Fn original)
{
    if (s_have && s_in_options) R(4) = RD32(RD32(GAME_DATA) + 0xC8u);
    original(c);
}

/* Set the audio type (r4). In the options menu a change steps through four choices. */
void h_set_audio(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t now = RD32(RD32(GAME_DATA) + 0xC8u);
    if (s_have && s_in_options && R(4) != now) {
        char v;
        s_on = !s_on;
        if (s_on) R(4) = now;                       /* same speakers, the other music */
        labels();
        v = (char)s_on;
        plat_save_store(NAME_ENHANCED, &v, 1);
        original(c);
        if (s_track >= 0) {                         /* hear it at once */
            Sh4Ctx save = *c;
            R(4) = (uint32_t)s_track;
            f_8C18C6E4(c);
            *c = save;
        }
        return;
    }
    original(c);
}

/* ---- main menu: a GALLERY row after TRAINING, as on the PS2 (sdk/gallery.c) ----------
 * The game's menu (8C181E58) has eight rows, SOUND TEST hidden until it is unlocked. Its
 * cursor is at +12 of the menu's data; 8 selects nothing there, so that is GALLERY's
 * number. h_menu_code runs between the game's cursor step and its use of the cursor, and
 * puts 8 between 3 and 4; the two print functions move the rows from the fifth on down a
 * line meanwhile. */
#define MENU_DATA   0x8C29C1A4u         /* -> menu data: +12 cursor, +0x80 sound test unlocked */
#define HELP_9      (0x8C1CDD00u + 8 * 12)      /* the help table's ninth row: another table's start */
#define ROW         8u
void SH4_CALL f_8C0EE114(Sh4Ctx *c);    /* print(x, y, fmt, ...), horizontal screen */
void SH4_CALL f_8C0EE02C(Sh4Ctx *c);    /* the same for the vertical screen */
void SH4_CALL f_8C0EE41C(Sh4Ctx *c);    /* text colour */
void SH4_CALL f_8C17E4C8(Sh4Ctx *c);    /* 1 = horizontal screen */
void SH4_CALL f_8C18C804(Sh4Ctx *c);    /* menu sound(n, 0) */
void SH4_CALL f_8C030A36(Sh4Ctx *c);    /* pad data of a port: +16 = buttons just pressed */
void gallery_run(void);
int  gallery_available(void);

static uint32_t call(Sh4Ctx *c, Sh4Fn fn, uint32_t a, uint32_t b, uint32_t sp0)     /* from native code; sp0: first stack argument */
{
    Sh4Ctx save = *c;
    uint32_t r;
    R(15) -= 4; WR32(R(15), sp0);
    R(4) = a; R(5) = b;
    fn(c);
    r = R(0);
    *c = save;
    return r;
}

static int s_menu;                      /* 1 while the game's menu function runs */
static uint32_t s_cursor;               /* the cursor at its start */
#define FIRST_ROW(wide) ((wide) ? 6u : 4u)      /* text line of ARCADE MODE */
#define GALLERY_POS 4u                          /* GALLERY's place among the rows */

/* The game's check for the sound test's button code; it runs right after the cursor step. */
void h_menu_code(Sh4Ctx *c, Sh4Fn original)
{
    if (s_menu) {
        uint32_t menu = RD32(MENU_DATA), now = RD32(menu + 12);
        if ((s_cursor == 3 && now == 4) || (s_cursor == 4 && now == 3)) now = ROW;
        else if (s_cursor == ROW && now == 7) now = 3;      /* up from 8 */
        else if (s_cursor == ROW && now == 0) now = 4;      /* down from 8 */
        WR32(menu + 12, now);
    }
    original(c);
}
static void menu_line(Sh4Ctx *c, uint32_t first)
{
    if (!s_menu) return;
    if (R(4) == 2 && RD32(RD32(MENU_DATA) + 12) == ROW) { if (R(5) >= first) R(5) = first + GALLERY_POS; }     /* the cursor mark */
    else if ((R(4) == 2 || R(4) == 4) && R(5) >= first + GALLERY_POS && R(5) < first + 8) R(5)++;
}
void h_print_wide(Sh4Ctx *c, Sh4Fn original) { menu_line(c, FIRST_ROW(1)); original(c); }
void h_print_tall(Sh4Ctx *c, Sh4Fn original) { menu_line(c, FIRST_ROW(0)); original(c); }

void h_main_menu(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t menu = RD32(MENU_DATA), keep[3];
    int i, wide, press;
    static int wait;                    /* the press that opened the gallery stays in the pad data for a moment */
    if (!s_gallery || !SH4_IS_RAM(menu)) { original(c); return; }
    for (i = 0; i < 3; i++) keep[i] = RD32(HELP_9 + 4u * (uint32_t)i);
    WR32(HELP_9, put_text(TEXT + 96, g_alt ? "View the artwork of" : "\x82o\x82r\x82Q\x94\xC5\x82\xCC\x83\x43\x83\x89\x83\x58\x83\x67\x82\xF0"));
    WR32(HELP_9 + 4, put_text(TEXT + 128, g_alt ? "Triggerheart Exelica Enhanced." : "\x89{\x97\x97\x82\xB5\x82\xDC\x82\xB7"));
    WR32(HELP_9 + 8, put_text(TEXT + 176, ""));
    s_cursor = RD32(menu + 12);
    s_menu = 1;
    original(c);
    s_menu = 0;
    for (i = 0; i < 3; i++) WR32(HELP_9 + 4u * (uint32_t)i, keep[i]);
    if (RD32(MENU_DATA) != menu) return;

    wide = call(c, f_8C17E4C8, 0, 0, 0) == 1;
    call(c, f_8C0EE41C, 0xFFA0FFA0u, 0, 0);
    call(c, wide ? f_8C0EE114 : f_8C0EE02C, 4, FIRST_ROW(wide) + GALLERY_POS, put_text(TEXT + 180, "GALLERY"));
    call(c, f_8C0EE41C, 0xFFFFFFFFu, 0, 0);

    press = (RD32(call(c, f_8C030A36, 0, 0, 0) + 16) & 0x0Du) != 0;     /* A, Black, Start: as the other rows */
    if (!press) wait = 0;
    if (!press || wait || RD32(menu + 12) != ROW) return;
    wait = 1;
    call(c, f_8C18C804, 23, 0, 0);
    gallery_run();
    if (s_track >= 0) call(c, f_8C18C6E4, (uint32_t)s_track, 0, 0);     /* the menu's music from the start */
}

/* ---- Story Mode: the PS2 version's scenes (sdk/scene.c) ------------------------------
 * 8C194AD0 sets up play before each stage. What is played is in the game's play data. In English a scene is played once it has been translated. */
#define PLAY_DATA   0x8C24FD0Cu         /* -> +12 state: 0 a new game, 2 the next stage; +40 stage 1-5 (0 tutorial), +44 character, +0xAC mode: 2 = story */
int scene_play(const char *who, const char *name);
int scene_available(const char *who, const char *name);
int faintear_playing(void);             /* sdk/faintear.c: she is character 1 to the game */
int guest_playing(void);                /* she, or one of the guests */
const char *story_of(void);             /* whose scenes then */
void talk_reset(void);                  /* sdk/talk.c: the talks during a stage */

void h_game_start(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t play = RD32(PLAY_DATA);
    talk_reset();
    if (SH4_IS_RAM(play) && RD32(play + 0xAC) == 2) {
        uint32_t stage = RD32(play + 40), state = RD32(play + 12);
        const char *who = guest_playing() ? story_of() : RD32(play + 44) ? "CRU" : "EXE";
        char name[] = "ST0_OP";
        name[2] = (char)('0' + stage);
        if (stage >= 1 && stage <= 5 && (state == 0 || state == 2) && scene_available(who, name)) {
            scene_play(who, name);
            if (stage == 1 && faintear_playing()) { scene_play(who, "PST1_OP"); scene_play(who, "PST1_ED"); }    /* before and after the PS2's prologue stage */
        }
    }
    original(c);
}

/* The four endings (8C18EED4, 8C18F198, 8C18F5B0, 8C18F874: once a frame while one runs):
 * the PS2's scene is played instead, then the ending says it is over and the credits follow.
 * Its data: +0 running, +4 left with the buttons for the title, +8 step, +0xD8 frames in it. */
#define ENDING 0x8C29C664u
void SH4_CALL f_8C18C880(Sh4Ctx *c);    /* stop all sound */
void h_ending(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t e = RD32(ENDING), play = RD32(PLAY_DATA);
    if (SH4_IS_RAM(e) && SH4_IS_RAM(play) && !RD32(e + 8) && !RD32(e + 0xD8)) {
        const char *who = guest_playing() ? story_of() : RD32(play + 44) ? "CRU" : "EXE", *name = RD32(play + 0xF4) ? "T_END" : "N_END";
        if (scene_available(who, name)) {
            call(c, f_8C18C880, 0, 0, 0);
            talk_reset();
            if (scene_play(who, name)) { WR32(e, 0); return; }
        }
    }
    original(c);
}
