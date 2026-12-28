/* mwsnd.c - CRI's MWSND sound-output interface, natively (README §5.4).
 *
 * CRI's ring-buffer audio (RNA, under ADX) plays through "ports" reached via a
 * table of functions at 8C0F2D38. The originals sit on Manatee's sd* layer and the
 * ARM7 driver, neither of which runs here. Each port natively: a few channels, a
 * ring buffer per channel, and a play position that advances with real time at the
 * port's sampling rate.
 *
 * Output: Trns copies CRI's decoded PCM into the port's rings; snd_mix (called by
 * the platform's audio thread, 44,100 Hz stereo) mixes every playing port and
 * advances its play position by what it consumed, so CRI's streaming follows the
 * audio hardware's clock. Until a platform attaches a mixer, positions follow the
 * platform clock instead (and nothing is heard).
 *
 * Handles are the original instances (pool at 8C11B12C, 8 x 104 bytes): CRI calls
 * through word 0, the interface table (8C0F2D3C); word 4 is non-zero while in use. Entry meanings come from the originals (docs/native-coverage.md)
 * and are being confirmed with TH_TRACE_MWSND on the test host.
 */
#include <string.h>
#include "sh4rt.h"
#include "game_addrs.h"
#include "platform.h"
#include "movie.h"

void sh4_report(const char *what, uint32_t a, uint32_t b);
unsigned long long sh4_clock_us(void);

#define MW_PORTS        8
#define MW_POOL         GA_MW_POOL
#define MW_INST         104u
#define MW_IFACE        GA_MW_IFACE
#define MW_BUF_BYTES    0x4000u          /* per channel, as the original */
#define MW_RING_MAX     0x4000u          /* samples per channel at 8 bits */
#define MIX_RATE        44100u

typedef struct {
    int used, nch, bits, playing;
    uint32_t sfreq, vol, pan[2], exprm[4];
    unsigned long long start_us;          /* clock mode: play position = time since start */
    uint32_t pos_at_start;
    volatile uint32_t pos;                /* mixer mode: next sample to play */
    uint32_t frac;                        /* 16.16 fraction of pos */
    short ring[2][MW_RING_MAX];           /* decoded PCM, as written by Trns */
} Port;
static Port s_port[MW_PORTS];
static volatile int s_mixer;              /* a platform audio thread calls snd_mix */

static Port *port_of(uint32_t h)
{
    uint32_t i = (h - MW_POOL) / MW_INST;
    if (h < MW_POOL || (h - MW_POOL) % MW_INST || i >= MW_PORTS || !s_port[i].used) return 0;
    return &s_port[i];
}
static uint32_t buf_samples(const Port *p) { return MW_BUF_BYTES * 8u / (uint32_t)(p->bits ? p->bits : 16); }
static uint32_t play_pos(const Port *p)
{
    unsigned long long us, n;
    if (s_mixer) return p->pos;
    if (!p->playing) return p->pos_at_start;
    us = sh4_clock_us() - p->start_us;
    n = us * p->sfreq / 1000000ull;
    return (uint32_t)((p->pos_at_start + n) % buf_samples(p));
}

#if !defined(_XBOX)
#include <stdio.h>
#include <stdlib.h>
static void trace(const char *name, Sh4Ctx *c, uint32_t ret)
{
    static int n;
    if (getenv("TH_TRACE_MWSND") && n++ < 20000)
        fprintf(stderr, "   mwsnd %-12s r4 %08X r5 %08X r6 %08X r7 %08X st %08X -> %08X\n", name,
                (unsigned)R(4), (unsigned)R(5), (unsigned)R(6), (unsigned)R(7), (unsigned)RD32(R(15)), (unsigned)ret);
}
#else
#define trace(n, c, r) ((void)0)
#endif

/* +0 OpenPort(r4 = channels, 1 or 2) -> handle, 0 on failure */
void n_mwSndOpenPort(Sh4Ctx *c)
{
    int i;
    uint32_t h = 0;
    if ((int)R(4) >= 1 && (int)R(4) <= 2)
        for (i = 0; i < MW_PORTS; i++)
            if (!s_port[i].used) {
                memset(&s_port[i], 0, sizeof s_port[i]);
                s_port[i].used = 1; s_port[i].nch = (int)R(4); s_port[i].bits = 16;
                s_port[i].sfreq = 44100; s_port[i].vol = 0; s_port[i].pan[0] = s_port[i].pan[1] = 0;
                h = MW_POOL + MW_INST * (uint32_t)i;
                memset(SH4_RAMP(h), 0, MW_INST);
                WR32(h, MW_IFACE);
                WR32(h + 4, 1);
                break;
            }
    trace("OpenPort", c, h);
    R(0) = h;
}
/* +16 ClosePort(h) */
void n_mwSndClosePort(Sh4Ctx *c)
{
    Port *p = port_of(R(4));
    if (p) { p->used = 0; WR32(R(4) + 4, 0); }
    trace("ClosePort", c, 0);
}
/* +20 Play(h): start from the beginning of the ring */
void n_mwSndPlay(Sh4Ctx *c)
{
    Port *p = port_of(R(4));
    if (p) { plat_audio_lock(); p->playing = 1; p->pos_at_start = 0; p->pos = 0; p->frac = 0; p->start_us = sh4_clock_us(); plat_audio_unlock(); }
    trace("Play", c, 0);
}
/* +24 Stop(h) */
void n_mwSndStop(Sh4Ctx *c)
{
    Port *p = port_of(R(4));
    if (p) { plat_audio_lock(); p->pos_at_start = play_pos(p); p->playing = 0; plat_audio_unlock(); }
    trace("Stop", c, 0);
}
/* +28 ring size in samples (bytes x 8 / bits) */
void n_mwSndGetBufSmpl(Sh4Ctx *c)
{
    Port *p = port_of(R(4));
    R(0) = p ? buf_samples(p) : 0;
    trace("GetBufSmpl", c, R(0));
}
/* +32 SetNumChan(h, n) */
void n_mwSndSetNumChan(Sh4Ctx *c)
{
    Port *p = port_of(R(4));
    if (p && (int)R(5) >= 1 && (int)R(5) <= 2) p->nch = (int)R(5);
    trace("SetNumChan", c, 0);
}
/* +36 GetPlayPos(h, ...) -> sample position in the ring */
void n_mwSndGetPlayPos(Sh4Ctx *c)
{
    Port *p = port_of(R(4));
    R(0) = p ? play_pos(p) : 0;
    trace("GetPlayPos", c, R(0));
}
/* +40/+44 sampling rate, +48/+52 bits per sample */
void n_mwSndSetSfreq(Sh4Ctx *c) { Port *p = port_of(R(4)); if (p) { p->pos_at_start = play_pos(p); p->start_us = sh4_clock_us(); p->sfreq = R(5); } trace("SetSfreq", c, 0); }
void n_mwSndGetSfreq(Sh4Ctx *c) { Port *p = port_of(R(4)); R(0) = p ? p->sfreq : 0; trace("GetSfreq", c, R(0)); }
void n_mwSndSetBits(Sh4Ctx *c)  { Port *p = port_of(R(4)); if (p) p->bits = (int)R(5); trace("SetBits", c, 0); }
void n_mwSndGetBits(Sh4Ctx *c)  { Port *p = port_of(R(4)); R(0) = p ? (uint32_t)p->bits : 0; trace("GetBits", c, R(0)); }
/* +56/+60 volume, +64/+68 pan (h, channel, value), +72/+76 extra parameters */
void n_mwSndSetVol(Sh4Ctx *c)   { Port *p = port_of(R(4)); if (p) p->vol = R(5); trace("SetVol", c, 0); }
void n_mwSndGetVol(Sh4Ctx *c)   { Port *p = port_of(R(4)); R(0) = p ? p->vol : 0; trace("GetVol", c, R(0)); }
void n_mwSndSetPan(Sh4Ctx *c)   { Port *p = port_of(R(4)); if (p && R(5) < 2) p->pan[R(5)] = R(6); trace("SetPan", c, 0); }
void n_mwSndGetPan(Sh4Ctx *c)   { Port *p = port_of(R(4)); R(0) = (p && R(5) < 2) ? p->pan[R(5)] : 0; trace("GetPan", c, R(0)); }
void n_mwSndSetExPrm(Sh4Ctx *c) { Port *p = port_of(R(4)); if (p && R(5) < 4) p->exprm[R(5)] = R(6); trace("SetExPrm", c, 0); }
void n_mwSndGetExPrm(Sh4Ctx *c) { Port *p = port_of(R(4)); R(0) = (p && R(5) < 4) ? p->exprm[R(5)] : 0; trace("GetExPrm", c, R(0)); }
/* +80 Trns(h, channel, ring position, source, samples on the stack): copy decoded
 * PCM into the port's ring. (At position 0 the original also copied the ring's start
 * past its end for the AICA's interpolation; the mixer wraps instead.) */
void n_mwSndTrns(Sh4Ctx *c)
{
    Port *p = port_of(R(4));
    uint32_t ch = R(5), pos = R(6), src = R(7), n = RD32(R(15)), bs, k;
    trace("Trns", c, 0);
    R(0) = 0;
    if (!p || ch > 1) return;
    bs = buf_samples(p);
    if (bs > MW_RING_MAX || n > bs) return;
    for (k = 0; k < n; k++) {
        short v;
        if (p->bits == 8) v = (short)((signed char)*SH4_RAMP(src + k) * 256);
        else { const uint8_t *b = SH4_RAMP(src + 2 * k); v = (short)(b[0] | b[1] << 8); }
        p->ring[ch][(pos + k) % bs] = v;
    }
}
/* +84 (no-op in the original) */
void n_mwSndNop(Sh4Ctx *c)      { trace("Nop", c, 0); }
/* +88 GetTrnsStat: 1 = transfer finished (they finish at once). CRI waits for it
 * before Play and before each further transfer. */
void n_mwSndGetTrnsStat(Sh4Ctx *c) { R(0) = 1; trace("GetTrnsStat", c, 0); }
/* Sound-RAM transfer blocks: 0x100 bytes, 128 samples at 16 bits. CRI's stream
 * code (mwRnaDiscardData 8C046F9C, on stop/pause) uses the next two for its ring
 * bookkeeping. The originals also shuffle data in the AICA's sound RAM, which the
 * native rings don't need; their results feed CRI's stream buffers (SJ), and the
 * old stub (always 0) and the unreplaced original broke those buffers' chunk
 * checks: SJ error -3 -> CRI's error handler, an endless loop (freeze on pause). */
static uint32_t blk_samples(uint32_t h) { Port *p = port_of(h); return p && p->bits ? 0x100u / (uint32_t)p->bits * 8u : 128u; }
/* vtable +88 PadToBlock(h, pos, *out): samples to the next block boundary; *out = pos + that */
void n_mwSndPadToBlock(Sh4Ctx *c)
{
    uint32_t h = R(4), blk = blk_samples(h);
    int32_t pos = (int32_t)R(5), pad = ((int32_t)blk - pos % (int32_t)blk) % (int32_t)blk;
    WR32(h + 68, (uint32_t)pad);
    if (R(6)) WR32(R(6), (uint32_t)(pos + pad));
    R(0) = (uint32_t)pad;
    trace("PadToBlock", c, R(0));
}
/* vtable +92 DiscardBlocks(h, n): n rounded down to whole blocks (0 if under one) */
void n_mwSndDiscardBlocks(Sh4Ctx *c)
{
    uint32_t h = R(4), blk = blk_samples(h);
    int32_t n = (int32_t)R(5), q = n / (int32_t)blk;
    if (q <= 0) R(0) = 0;
    else { WR32(h + 68, (uint32_t)((int32_t)blk - n % (int32_t)blk)); R(0) = (uint32_t)(q * (int32_t)blk); }
    trace("DiscardBlocks", c, R(0));
}

/* ---- mixer (platform audio thread) ---- */

void snd_mixer_attach(void) { s_mixer = 1; }

/* CRI volume: 0.1 dB steps, 0 = full, -960 = silent. Pan -15 (left) .. +15 (right). */
int gain_q12(int vol)
{
    static const unsigned short db_q12[20] = {   /* 10^(-x/20) for x = 0..19 dB, Q12 */
        4096,3651,3254,2900,2584,2303,2053,1830,1631,1453,1295,1154,1029,917,817,728,649,579,516,460 };
    int att = -vol;                     /* tenths of a dB */
    unsigned g = 4096;
    if (att <= 0) return 4096;
    if (att >= 960) return 0;
    while (att >= 200) { g = g * 410 / 4096; att -= 200; }      /* -20 dB */
    g = g * db_q12[att / 10] / 4096;
    return (int)g;
}
static void pan_q12(int pan, int *l, int *r)
{
    if (pan < -15) pan = -15;
    if (pan > 15) pan = 15;
    *l = pan > 0 ? 4096 * (15 - pan) / 15 : 4096;
    *r = pan < 0 ? 4096 * (15 + pan) / 15 : 4096;
}

void shot_mix(int *mix, int frames);

static int s_limit = 32768, s_release;      /* limiter gain, 1.15 */
unsigned long s_limited;                   /* times it had to turn the mix down further */

/* Mix `frames` stereo frames (interleaved L R, 16-bit, 44,100 Hz) into out. */
void snd_mix(short *out, int frames)
{
    static int acc[2 * 512];
    int done = 0, i, f;
    while (done < frames) {
        int n = frames - done > 512 ? 512 : frames - done;
        memset(acc, 0, sizeof(int) * 2 * (size_t)n);
        plat_audio_lock();
        if (movie_mix(acc, n, MIX_RATE)) goto mixed;    /* sdk/movie.c: the game waits, silent */
        for (i = 0; i < MW_PORTS; i++) {
            Port *p = &s_port[i];
            uint32_t bs, step, pos, frac;
            int ch, g, mono;
            if (!p->used || !p->playing || !p->sfreq) continue;
            bs = buf_samples(p);
            if (bs > MW_RING_MAX) continue;
            g = gain_q12((int)p->vol);
            step = (uint32_t)(((unsigned long long)p->sfreq << 16) / MIX_RATE);
            /* The game's MONO setting pans every channel hard left, for a one-speaker cable.
             * Here mono plays on both sides, a stereo pair at half level each. */
            for (mono = 1, ch = 0; ch < p->nch; ch++) if ((int)p->pan[ch] > -15) mono = 0;
            for (ch = 0; ch < p->nch; ch++) {
                const short *rg = p->ring[ch];
                int gl, gr;
                if (mono) gl = gr = 4096 / p->nch;
                else pan_q12((int)p->pan[ch], &gl, &gr);
                gl = gl * g >> 12; gr = gr * g >> 12;
                if (!gl && !gr) continue;
                pos = p->pos; frac = p->frac;
                for (f = 0; f < n; f++) {
                    int a = rg[pos], b = rg[pos + 1 < bs ? pos + 1 : 0];
                    int v = a + (int)(((long long)(b - a) * (int)frac) >> 16);
                    acc[2 * f]     += v * gl >> 12;
                    acc[2 * f + 1] += v * gr >> 12;
                    frac += step;
                    pos = (pos + (frac >> 16)) % bs;
                    frac &= 0xFFFF;
                }
            }
            /* advance once per port (all channels move together) */
            {
                unsigned long long t = (unsigned long long)p->frac + (unsigned long long)step * (unsigned)n;
                p->pos = (uint32_t)((p->pos + (t >> 16)) % bs);
                p->frac = (uint32_t)(t & 0xFFFF);
            }
        }
        shot_mix(acc, n);                      /* Manatee sound effects (sdk/shot.c) */
mixed:
        plat_audio_unlock();
        /* Peak limiter: many effects over loud music can add up to more than 16 bits. Turn
         * the whole mix down for that moment, and back up over about 0.2 s, instead of
         * cutting the tops off (a crackle). Below full scale nothing changes. */
        for (f = 0; f < n; f++) {
            int l = acc[2 * f], r = acc[2 * f + 1], al = l < 0 ? -l : l, ar = r < 0 ? -r : r, pk = al > ar ? al : ar;
            if (s_limit < 32768 && ++s_release >= 4) { s_release = 0; s_limit += 1 + ((32768 - s_limit) >> 11); }
            if (pk > 32767 && (long long)pk * s_limit >> 15 > 32767) { s_limit = (int)((32767ll << 15) / pk); s_limited++; }
            if (s_limit < 32768) { l = (int)((long long)l * s_limit >> 15); r = (int)((long long)r * s_limit >> 15); }
            out[2 * (done + f)] = (short)l;
            out[2 * (done + f) + 1] = (short)r;
        }
        done += n;
    }
}
