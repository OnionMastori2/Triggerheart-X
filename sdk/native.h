/* native.h - what the native screens (gallery.c, scene.c) share. */
#ifndef NATIVE_H
#define NATIVE_H
#include <stdint.h>
#define W 640
#define H 480

unsigned fontrom_byte(uint32_t off);                /* sdk/bios.c: the console font */
unsigned long render_trim(unsigned long bytes);     /* sdk/render.c: free cached textures */

/* "GGXArchiver1.00" files (gallery.c) */
typedef struct { char name[32]; uint32_t size, packed; long offset; } Entry;
int  ggx_table(int fd, Entry *e, int max);          /* sorted by name; the number of files */
long ggx_unpack(int fd, const Entry *e, uint8_t *out, long skip, long n);

/* a palettised TIM2; pal: alpha 0-255, RGB */
typedef struct { uint8_t *data; int w, h, bits; const uint8_t *pix; uint32_t pal[256]; } Tim;
int tim_load(Tim *t, int fd, const Entry *e);

uint32_t mix(uint32_t d, uint32_t s, uint32_t a);   /* d + (s - d) * a / 256 */
void draw_text(uint32_t *p, int pitch, int x, int y, const char *s, uint32_t color);

/* Buttons newly pressed on any controller, with repeat for the directions; g_pad_held: held now.
 * The stick counts as the D-pad. */
enum { P_B = 2, P_A = 4, P_START = 8, P_UP = 0x10, P_DOWN = 0x20, P_LEFT = 0x40, P_RIGHT = 0x80, P_L = 0x10000, P_R = 0x20000 };
unsigned pad_pressed(void);
extern unsigned g_pad_held;

/* scene.c: play a story scene ("EXE", "ST1_OP"). 0 = it can't be played, 1 = played, 2 = skipped */
int scene_play(const char *who, const char *name);
int scene_available(const char *who, const char *name);
int guest_face(Tim *t, char who, int num);          /* a portrait of Onion Mastori ('O') or Niigi ('N'), 64 x 128 */

/* clips.c: voices and effects over the music of sdk/movie.h */
enum { CLIP_VOICE, CLIP_SE, CLIP_PLAYER, CLIPS };    /* CLIP_PLAYER: Faintear in the game; decoded a little every frame */
int  clip_start(int which, uint8_t *data, long len);    /* ADX or AHX; takes over (frees) data */
void clip_stop(int which);
int  clip_playing(int which);
extern int g_clip_gain;                             /* volume, of 256 */
void clips_pump(void);                              /* once a frame */
void clips_mix(int *acc, int frames, int out_rate); /* sdk/movie.c, audio lock held */

/* ahx.c */
typedef struct Ahx Ahx;
Ahx *ahx_open(const uint8_t *data, long len, int *rate, long *samples);
int  ahx_decode(Ahx *a, short *out);                /* the next 1152 samples; 0 = the end */
void ahx_close(Ahx *a);
#endif
