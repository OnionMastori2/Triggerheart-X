/* movie.c - plays a Sofdec movie (.SFD) straight from the player's disc files.
 *
 * An SFD is an MPEG program stream with MPEG-1 video (stream E0) and an ADX file cut into
 * packets as its sound (stream C0). The video goes through sdk/pl_mpeg.h, the ADX is
 * decoded here into a ring that snd_mix plays instead of the game while a movie runs. The
 * sound is the clock: a picture is shown when the sound has got to it, and when decoding
 * falls behind, B pictures (which nothing depends on) are left out until it has caught up.
 *
 * Everything is allocated for the movie and freed after it: about 1.5 MB, and three
 * textures of 0.7 MB on the platform's side.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "platform.h"
#include "movie.h"
#include "native.h"
/* The game's cached textures make room when memory is short; what still fails is checked. */
static void *roomy(size_t n)
{
    void *p = malloc(n);
    if (!p) { render_trim((unsigned long)n + (1ul << 20)); p = malloc(n); }
    return p;
}
void faintear_rest(void);                /* sdk/faintear.c: free the voices of the added characters */
#define PLM_MALLOC(n) roomy(n)
#define PLM_REALLOC(p, n) realloc(p, n)
#define PLM_FREE(p) free(p)
#define PLM_NO_STDIO
#define PL_MPEG_IMPLEMENTATION
#include "pl_mpeg.h"

#define READ_SIZE   65536
#define VIDEO_AHEAD (192 * 1024)        /* keep this much video buffered (largest picture: 110 KB) */
#define FIFO_SIZE   (256 * 1024)        /* ADX data waiting to be decoded */
#define RING_FRAMES 65536u              /* decoded sound: 1.4 s at 48 kHz; a power of 2 */
#define SLOTS       3                   /* pictures decoded ahead */
#define LATENCY     0.06                /* the platform mixes this far ahead of what is heard (s) */

static short *volatile s_ring;          /* set = snd_mix plays the movie */
static volatile unsigned s_wr, s_rd;    /* frames written / played since the start */
static unsigned s_frac;
static int s_rate;
int g_music_volume = 256;               /* of 256 */

int talk_clips(void);
int faintear_clips(void);
/* snd_mix's audio thread, in place of the game's sound (audio lock held). */
int movie_mix(int *acc, int frames, int out_rate)
{
    const short *ring = s_ring;
    unsigned step;
    int f;
    if (!ring) { if (talk_clips() || faintear_clips()) clips_mix(acc, frames, out_rate); return 0; }     /* voices over the game's sound (sdk/talk.c, sdk/faintear.c) */
    clips_mix(acc, frames, out_rate);
    if (!s_rate) return 1;                                  /* not started: silence */
    step = (unsigned)(((unsigned long long)s_rate << 16) / (unsigned)out_rate);
    for (f = 0; f < frames; f++) {
        unsigned a = s_rd & (RING_FRAMES - 1), b = (s_rd + 1) & (RING_FRAMES - 1);
        if ((int)(s_wr - s_rd) < 2) break;                  /* ran dry: silence, the clock waits */
        acc[2 * f]     += (ring[2 * a]     + (((ring[2 * b]     - ring[2 * a])     * (int)(s_frac >> 1)) >> 15)) * g_music_volume >> 8;
        acc[2 * f + 1] += (ring[2 * a + 1] + (((ring[2 * b + 1] - ring[2 * a + 1]) * (int)(s_frac >> 1)) >> 15)) * g_music_volume >> 8;
        s_frac += step;
        s_rd += s_frac >> 16;
        s_frac &= 0xFFFF;
    }
    return 1;
}

typedef struct {
    int fd, eof, ended;                     /* ended: the ADX end marker came */
    long pos, size;
    uint8_t *in;  int in_len, in_pos;       /* file data being split into packets */
    uint8_t *fifo; int fifo_len;
    int ch, started, c1, c2;                /* ADX */
    int hist[2][2];
    plm_buffer_t *vbuf;
    plm_video_t *video;
} Movie;

/* The next n bytes of the file (n <= READ_SIZE / 2), or NULL at the end. */
static uint8_t *take(Movie *m, int n, int consume)
{
    if (m->in_len - m->in_pos < n) {
        long want, got;
        memmove(m->in, m->in + m->in_pos, (size_t)(m->in_len - m->in_pos));
        m->in_len -= m->in_pos; m->in_pos = 0;
        want = READ_SIZE - m->in_len;
        if (want > m->size - m->pos) want = m->size - m->pos;
        got = want > 0 ? plat_file_read(m->fd, m->pos, m->in + m->in_len, want) : 0;
        if (got > 0) { m->pos += got; m->in_len += (int)got; }
        if (m->in_len < n) return 0;
    }
    if (consume) { m->in_pos += n; return m->in + m->in_pos - n; }
    return m->in + m->in_pos;
}

/* Take one pack or packet off the file and queue its data. 0 = the end. */
static int demux(Movie *m)
{
    uint8_t *p = take(m, 6, 0);
    int id, len, i;
    if (!p) return 0;
    if (p[0] || p[1] || p[2] != 1 || p[3] < 0xB9) { m->in_pos++; return 1; }    /* look for the next one */
    id = p[3];
    if (id == 0xB9) return 0;
    if (id == 0xBA) return take(m, 12, 1) != 0;             /* pack header (MPEG-1) */
    len = p[4] << 8 | p[5];
    if (len > READ_SIZE / 2 - 6 || !(p = take(m, 6 + len, 1))) return 0;
    if (id != 0xE0 && id != 0xC0) return 1;                 /* system header, padding, Sofdec's notes */
    p += 6;
    for (i = 0; i < len && p[i] == 0xFF; i++) {}            /* stuffing */
    if (i < len && (p[i] & 0xC0) == 0x40) i += 2;           /* buffer size */
    if (i < len && (p[i] & 0xF0) == 0x20) i += 5;           /* time stamps: both streams start at 0 */
    else if (i < len && (p[i] & 0xF0) == 0x30) i += 10;
    else i++;
    if (i >= len) return 1;
    if (id == 0xE0) plm_buffer_write(m->vbuf, p + i, (size_t)(len - i));
    else if (m->fifo_len + len - i <= FIFO_SIZE) { memcpy(m->fifo + m->fifo_len, p + i, (size_t)(len - i)); m->fifo_len += len - i; }
    return 1;
}

/* cos() without the maths library: its argument here is 2 pi 500 / rate, about 0.07 */
static double small_cos(double x) { double q = x * x; return 1 - q / 2 * (1 - q / 12 * (1 - q / 30)); }
static double root(double v) { double r = v > 1 ? v : 1; int i; for (i = 0; i < 40; i++) r = (r + v / r) / 2; return r; }

/* Decode queued ADX into the ring while there is room. */
static void sound(Movie *m)
{
    int used = 0;
    if (!m->started) {
        int head, cut;
        double a, b, c;
        if (m->fifo_len < 32) return;
        head = (m->fifo[2] << 8 | m->fifo[3]) + 4;
        if (m->fifo_len < head) return;
        if (m->fifo[0] != 0x80 || m->fifo[5] != 18 || m->fifo[6] != 4 || m->fifo[7] < 1 || m->fifo[7] > 2 || m->fifo[19]) { m->fifo_len = 0; return; }
        m->ch = m->fifo[7];
        s_rate = m->fifo[8] << 24 | m->fifo[9] << 16 | m->fifo[10] << 8 | m->fifo[11];
        cut = m->fifo[16] << 8 | m->fifo[17];
        a = root(2) - small_cos(6.283185307179586 * cut / s_rate); b = root(2) - 1;
        c = (a - root((a + b) * (a - b))) / b;
        m->c1 = (int)(c * 2 * 4096); m->c2 = (int)(-(c * c) * 4096);
        m->started = 1;
        used = head;
    }
    while (m->fifo_len - used >= 18 * m->ch && s_wr - s_rd < RING_FRAMES - 64) {
        short out[2][32];
        int c, i;
        if (m->fifo[used] & 0x80) { m->fifo_len = used = 0; m->ended = 1; break; }        /* end marker */
        for (c = 0; c < m->ch; c++) {
            const uint8_t *q = m->fifo + used + 18 * c;
            int scale = (q[0] << 8 | q[1]) + 1, h1 = m->hist[c][0], h2 = m->hist[c][1];
            for (i = 0; i < 32; i++) {
                int n = i & 1 ? q[2 + i / 2] & 15 : q[2 + i / 2] >> 4, v;
                if (n & 8) n -= 16;
                v = n * scale + ((m->c1 * h1 + m->c2 * h2) >> 12);
                v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
                h2 = h1; h1 = v;
                out[c][i] = (short)v;
            }
            m->hist[c][0] = h1; m->hist[c][1] = h2;
        }
        for (i = 0; i < 32; i++) {
            unsigned w = (s_wr + (unsigned)i) & (RING_FRAMES - 1);
            s_ring[2 * w] = out[0][i]; s_ring[2 * w + 1] = out[m->ch - 1][i];
        }
        s_wr += 32;
        used += 18 * m->ch;
    }
    if (used) { m->fifo_len -= used; memmove(m->fifo, m->fifo + used, (size_t)m->fifo_len); }
}

/* Y'CbCr (video range, BT.601) to X8R8G8B8. */
static void to_rgb(const plm_frame_t *f, uint8_t *dst, int pitch, int w, int h)
{
    int x, y;
    for (y = 0; y < h; y++, dst += pitch) {
        const uint8_t *py = f->y.data + y * (int)f->y.width, *pb = f->cb.data + (y >> 1) * (int)f->cb.width, *pr = f->cr.data + (y >> 1) * (int)f->cr.width;
#ifdef PLM_MMX
        const __m64 z = _mm_setzero_si64(), k16 = _mm_set1_pi16(16), k128 = _mm_set1_pi16(128), ff = _mm_set1_pi8(-1);
        const __m64 ky = _mm_set1_pi16(9539), krv = _mm_set1_pi16(13075), kgu = _mm_set1_pi16(3209), kgv = _mm_set1_pi16(6660), kbu = _mm_set1_pi16(16525);
        for (x = 0; x < w; x += 8) {
            __m64 cb = _mm_slli_pi16(_mm_sub_pi16(_mm_unpacklo_pi8(_mm_cvtsi32_si64(*(const int *)(pb + x / 2)), z), k128), 3);
            __m64 cr = _mm_slli_pi16(_mm_sub_pi16(_mm_unpacklo_pi8(_mm_cvtsi32_si64(*(const int *)(pr + x / 2)), z), k128), 3);
            __m64 rv = _mm_mulhi_pi16(cr, krv), bu = _mm_mulhi_pi16(cb, kbu), g = _mm_add_pi16(_mm_mulhi_pi16(cb, kgu), _mm_mulhi_pi16(cr, kgv));
            __m64 l = *(const __m64 *)(py + x);
            __m64 l0 = _mm_mulhi_pi16(_mm_slli_pi16(_mm_sub_pi16(_mm_unpacklo_pi8(l, z), k16), 3), ky);
            __m64 l1 = _mm_mulhi_pi16(_mm_slli_pi16(_mm_sub_pi16(_mm_unpackhi_pi8(l, z), k16), 3), ky);
            __m64 R = _mm_packs_pu16(_mm_add_pi16(l0, _mm_unpacklo_pi16(rv, rv)), _mm_add_pi16(l1, _mm_unpackhi_pi16(rv, rv)));
            __m64 G = _mm_packs_pu16(_mm_sub_pi16(l0, _mm_unpacklo_pi16(g, g)), _mm_sub_pi16(l1, _mm_unpackhi_pi16(g, g)));
            __m64 B = _mm_packs_pu16(_mm_add_pi16(l0, _mm_unpacklo_pi16(bu, bu)), _mm_add_pi16(l1, _mm_unpackhi_pi16(bu, bu)));
            __m64 bg0 = _mm_unpacklo_pi8(B, G), bg1 = _mm_unpackhi_pi8(B, G), ra0 = _mm_unpacklo_pi8(R, ff), ra1 = _mm_unpackhi_pi8(R, ff);
            __m64 *o = (__m64 *)(dst + 4 * x);
            o[0] = _mm_unpacklo_pi16(bg0, ra0); o[1] = _mm_unpackhi_pi16(bg0, ra0);
            o[2] = _mm_unpacklo_pi16(bg1, ra1); o[3] = _mm_unpackhi_pi16(bg1, ra1);
        }
#else
        for (x = 0; x < w; x++) {
            int l = ((py[x] - 16) * 76309) >> 16, cb = pb[x / 2] - 128, cr = pr[x / 2] - 128;
            dst[4 * x] = plm_clamp(l + ((cb * 132201) >> 16)); dst[4 * x + 1] = plm_clamp(l - ((cb * 25674 + cr * 53278) >> 16));
            dst[4 * x + 2] = plm_clamp(l + ((cr * 104597) >> 16)); dst[4 * x + 3] = 255;
        }
#endif
    }
    PLM_EMMS();
}

static int skip_pressed(int *held)
{
    int port, now = 0;
    for (port = 0; port < 4; port++) {
        PlatPad p;
        plat_pad_read(port, &p);
        if (p.buttons & (0x08 | 0x04)) now = 1;             /* Start or A */
    }
    if (*held) { *held = now; return 0; }                   /* wait for a new press */
    return now;
}

/* Play a movie to its end, or until Start or A. 0 if it can't be played. */
int movie_play(const char *name)
{
    Movie *m;
    int shown = 0, dropped = 0, held = 1, w = 0, h = 0, slots = 0, ok = 0;
    int head = 0, count = 0, done = 0, still = 0;           /* queue of decoded pictures */
    double due[SLOTS], base = 0;                            /* base: added when the sound isn't running */
    unsigned last_rd = 0;
    faintear_rest();
    render_trim(4ul << 20);                                 /* all in all it takes that much */
    if (!(m = (Movie *)calloc(1, sizeof *m))) return 0;
    m->fd = plat_file_open_override(name);
    if (m->fd < 0) { free(m); return 0; }
    m->size = plat_file_size(m->fd);
    m->in = (uint8_t *)roomy(READ_SIZE);
    m->fifo = (uint8_t *)roomy(FIFO_SIZE);
    m->vbuf = plm_buffer_create_with_capacity(VIDEO_AHEAD + READ_SIZE);
    s_wr = s_rd = s_frac = 0; s_rate = 0;
    {
        short *r = (short *)roomy(RING_FRAMES * 4);
        plat_audio_lock(); s_ring = r; plat_audio_unlock();
    }
    if (m->in && m->fifo && m->vbuf && m->vbuf->bytes && s_ring) {
        while (plm_buffer_get_remaining(m->vbuf) < VIDEO_AHEAD && demux(m)) {}
        m->video = plm_video_create_with_buffer(m->vbuf, 0);
        if (m->video && plm_video_has_header(m->video)) {
            w = plm_video_get_width(m->video); h = plm_video_get_height(m->video);
            slots = (w & 15) || (h & 15) ? 0 : plat_movie_open(w, h, SLOTS);
        }
    }
    if (slots >= 2) {
        double fps = plm_video_get_framerate(m->video), t = 0;
        ok = 1;
        while (!(done && !count)) {
            int did = 0, k;
            /* input: enough video for the next picture, and sound */
            for (k = 0; k < 16 && !m->eof && plm_buffer_get_remaining(m->vbuf) < VIDEO_AHEAD && m->fifo_len < FIFO_SIZE - READ_SIZE / 2; k++) {
                if (!demux(m)) { m->eof = 1; plm_buffer_signal_end(m->vbuf); }
                did = 1;
            }
            sound(m);
            /* the time: what has been heard */
            if (s_rd != last_rd) { last_rd = s_rd; still = 0; }
            t = (s_rate ? (double)s_rd / s_rate : 0) - LATENCY + base;
            /* decode ahead */
            if (count < slots && !done && (m->eof || plm_buffer_get_remaining(m->vbuf) >= VIDEO_AHEAD / 2 || m->fifo_len >= FIFO_SIZE - READ_SIZE / 2)) {
                double next = plm_video_get_time(m->video);
                plm_frame_t *f;
                plm_video_set_skip_b(m->video, next < t - 0.06);
                f = plm_video_decode(m->video);
                if (f) {
                    did = 1;
                    if (plm_video_was_skipped(m->video) || (f->time + 1 / fps < t && count)) dropped++;
                    else {
                        int slot = (head + count) % slots, pitch;
                        uint8_t *p = (uint8_t *)plat_movie_lock(slot, &pitch);
                        if (p) { to_rgb(f, p, pitch, w, h); plat_movie_unlock(slot); }
                        due[slot] = f->time;
                        count++;
                    }
                } else if (m->eof) done = 1;
            }
            /* show the newest picture that is due */
            while (count > 1 && due[(head + 1) % slots] <= t) { head = (head + 1) % slots; count--; dropped++; }
            if (count && due[head] <= t) {
                plat_movie_show(head, 60, 420);              /* 16:9 on the 4:3 screen, as on the PS2 */
                head = (head + 1) % slots; count--; shown++;
                did = 1;
            }
            if (!did || count == slots) {                   /* ahead: wait for the display */
                plat_wait_vblank();
                if (++still > 30) base += 1.0 / 60;         /* half a second without sound: go by the display */
                if (skip_pressed(&held)) break;
            } else if (skip_pressed(&held)) break;
        }
    }
    plat_audio_lock();
    { short *r = s_ring; s_ring = 0; plat_audio_unlock(); free(r); }
    if (slots > 0) plat_movie_close();
    if (m->video) plm_video_destroy(m->video);
    if (m->vbuf) plm_buffer_destroy(m->vbuf);
    free(m->in); free(m->fifo);
    plat_file_close(m->fd);
    free(m);
#if !defined(_XBOX)
    fprintf(stderr, "   movie %s: %dx%d, %d pictures shown, %d dropped\n", name, w, h, shown, dropped);
#endif
    return ok;
}

/* ---- music for the native screens (sdk/gallery.c) -------------------------------
 * One ADX file, over and over, in place of the game's sound. Call music_pump at least
 * once a second. Without the file the game is just silent. */
static Movie *s_music;
void music_open(const char *name)
{
    Movie *m = (Movie *)calloc(1, sizeof *m);
    short *r = (short *)malloc(RING_FRAMES * 4);
    s_wr = s_rd = s_frac = 0; s_rate = 0;
    plat_audio_lock(); s_ring = r; plat_audio_unlock();
    if (!m || !r || !(m->fifo = (uint8_t *)malloc(READ_SIZE))) { if (m) free(m); return; }
    m->fd = plat_file_open_override(name);
    if (m->fd < 0) { free(m->fifo); free(m); return; }
    m->size = plat_file_size(m->fd);
    s_music = m;
    music_pump();
}
void music_pump(void)
{
    Movie *m = s_music;
    int k;
    if (!m) return;
    for (k = 0; k < 8 && s_wr - s_rd < RING_FRAMES - 4096; k++) {
        long want = READ_SIZE / 2 - m->fifo_len, got = 0;
        if (want > m->size - m->pos) want = m->size - m->pos;
        if (want > 0) got = plat_file_read(m->fd, m->pos, m->fifo + m->fifo_len, want);
        if (got > 0) { m->pos += got; m->fifo_len += (int)got; }
        sound(m);
        if (m->ended || (got <= 0 && m->fifo_len < 18 * 2)) {       /* from the top again, after the header */
            uint8_t h[4];
            if (plat_file_read(m->fd, 0, h, 4) != 4) return;
            m->pos = (h[2] << 8 | h[3]) + 4; m->fifo_len = 0; m->ended = 0;
            memset(m->hist, 0, sizeof m->hist);
        }
    }
}
void music_close(void)
{
    short *r;
    plat_audio_lock(); r = s_ring; s_ring = 0; plat_audio_unlock();
    free(r);
    if (s_music) { plat_file_close(s_music->fd); free(s_music->fifo); free(s_music); s_music = 0; }
}
