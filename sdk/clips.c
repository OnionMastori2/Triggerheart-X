/* clips.c - voices and sound effects for the native screens, mixed over their music.
 * A clip is an ADX or AHX file in memory (one channel), decoded a little ahead of playing. */
#include <stdlib.h>
#include <string.h>
#include "platform.h"
#include "native.h"

#define RING 32768u                     /* 0.7 s at 48 kHz: covers a slow disc read; a power of 2 */
typedef struct {
    uint8_t *d; long len, at;
    Ahx *ahx;
    int rate, h1, h2, c1, c2, ended;
    long loop_at, loop_end;             /* ADX loop, in bytes; loop_end 0 = none */
    volatile int on;
    volatile unsigned wr, rd;
    unsigned frac;
    short ring[RING];
} Clip;
static Clip *s_clip[CLIPS];
int g_clip_gain = 256;                  /* of 256 */

static long be(const uint8_t *p) { return (long)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static void fill(Clip *c, unsigned most)
{
    unsigned end = c->wr + most;
    short out[1152];
    int n, i;
    while (!c->ended && RING - (c->wr - c->rd) > 1200 && (int)(end - c->wr) > 0) {
        if (c->ahx) {
            if (!(n = ahx_decode(c->ahx, out))) { c->ended = 1; break; }
        } else {
            const uint8_t *q;
            int scale;
            if (c->loop_end && c->at >= c->loop_end) c->at = c->loop_at;
            if (c->at + 18 > c->len || c->d[c->at] & 0x80) { c->ended = 1; break; }
            q = c->d + c->at; c->at += 18;
            scale = (q[0] << 8 | q[1]) + 1;
            for (i = 0; i < 32; i++) {
                int v = i & 1 ? q[2 + i / 2] & 15 : q[2 + i / 2] >> 4;
                if (v & 8) v -= 16;
                v = v * scale + ((c->c1 * c->h1 + c->c2 * c->h2) >> 12);
                v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
                c->h2 = c->h1; c->h1 = v;
                out[i] = (short)v;
            }
            n = 32;
        }
        for (i = 0; i < n; i++) c->ring[(c->wr + (unsigned)i) & (RING - 1)] = out[i];
        c->wr += (unsigned)n;
    }
}

int clip_start(int which, uint8_t *d, long len)
{
    Clip *c;
    long samples;
    clip_stop(which);
    if (len < 48 || !(c = (Clip *)calloc(1, sizeof *c))) { free(d); return 0; }
    c->d = d; c->len = len;
    if (!(c->ahx = ahx_open(d, len, &c->rate, &samples))) {
        if (d[0] != 0x80 || d[1] || d[4] != 3 || d[5] != 18 || d[6] != 4 || d[7] != 1) { free(d); free(c); return 0; }
        c->at = (d[2] << 8 | d[3]) + 4;
        c->rate = (int)be(d + 8);
        c->c1 = c->rate > 40000 ? 7400 : 6687; c->c2 = c->rate > 40000 ? -3342 : -2729;     /* 500 Hz high pass, at 48 and 24 kHz */
        if (d[18] == 4 && c->at >= 0x40 && be(d + 0x24) == 1) { c->loop_at = be(d + 0x2C); c->loop_end = be(d + 0x34); }
        if (c->loop_at >= c->loop_end || c->loop_end > len) c->loop_end = 0;
    }
    fill(c, which == CLIP_PLAYER ? 2304 : RING);
    c->on = 1;
    plat_audio_lock(); s_clip[which] = c; plat_audio_unlock();
    return 1;
}

void clip_stop(int which)
{
    Clip *c;
    plat_audio_lock(); c = s_clip[which]; s_clip[which] = 0; plat_audio_unlock();
    if (!c) return;
    if (c->ahx) ahx_close(c->ahx);
    free(c->d); free(c);
}

int clip_playing(int which)
{
    Clip *c = s_clip[which];
    return c && !(c->ended && c->wr - c->rd < 2);
}

void clips_pump(void) { int i; for (i = 0; i < CLIPS; i++) if (s_clip[i]) fill(s_clip[i], i == CLIP_PLAYER ? 1152 : RING); }

void clips_mix(int *acc, int frames, int out_rate)
{
    int i, f;
    for (i = 0; i < CLIPS; i++) {
        Clip *c = s_clip[i];
        unsigned step;
        if (!c) continue;
        step = (unsigned)(((unsigned long long)c->rate << 16) / (unsigned)out_rate);
        for (f = 0; f < frames; f++) {
            int a, b;
            if ((int)(c->wr - c->rd) < 2) break;
            a = c->ring[c->rd & (RING - 1)]; b = c->ring[(c->rd + 1) & (RING - 1)];
            a = (a + (((b - a) * (int)(c->frac >> 1)) >> 15)) * g_clip_gain >> 8;
            acc[2 * f] += a; acc[2 * f + 1] += a;
            c->frac += step; c->rd += c->frac >> 16; c->frac &= 0xFFFF;
        }
    }
}
