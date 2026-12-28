/* movie.h - movie player (sdk/movie.c) and what it needs from the platform. */
#ifndef MOVIE_H
#define MOVIE_H
#ifdef __cplusplus
extern "C" {
#endif
int  movie_play(const char *name);                          /* D:\data\xbox\<name>; 0 = couldn't */
int  movie_mix(int *acc, int frames, int out_rate);         /* snd_mix: 1 = a movie plays, the game is silent */

void music_open(const char *name);                          /* loop an ADX file instead of the game's sound */
void music_pump(void);
void music_close(void);
extern int g_music_volume;                                  /* 0-256; also the movie's sound */

int   plat_movie_open(int w, int h, int slots);             /* picture buffers made (0..slots); the screen goes black */
void *plat_movie_lock(int slot, int *pitch);                /* X8R8G8B8, top down */
void  plat_movie_unlock(int slot);
void  plat_movie_show(int slot, int y0, int y1);            /* full width, stretched to those lines */
void  plat_movie_close(void);
#ifdef __cplusplus
}
#endif
#endif
