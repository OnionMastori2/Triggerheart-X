/* shot.c - Manatee one-shot sound effects, natively (README §5.4).
 *
 * The game plays its effects through Manatee's shot ports (sdShotPlay and friends):
 * 56 ports, five one-shot banks ('SOSB', from DATA03.BIN's 'SMLT') loaded into sound
 * RAM. The SH-4 side of the library stays recompiled; each call ends up as a command
 * block handed to 8C03E87C, which on the Dreamcast queues it for the ARM7 driver. That
 * function is native: it starts and sets voices here, and snd_mix (sdk/mwsnd.c) adds
 * them to CRI's music and voice.
 *
 * Command block: +0 command, then byte parameters from +4:
 *   17  shot play    port, bank, shot, priority << 3
 *   21  shot volume  port, volume + 128
 *   22  shot pan     port, pan + 128
 *
 * Bank: 'SOSB', version, size, shot count, then one offset per shot to a 64-byte 'SOSP'
 * block holding an AICA channel's registers: +4 format and start address (from the
 * bank), +10 loop end in samples; +44 the sample's own note. Shots play note 60, so note
 * 72 (115 of the 118 effects) means half of 44,100 Hz and note 60 (the other 3) full
 * rate. All are 4-bit ADPCM, played once at full level with instant attack, so that is
 * all this player does.
 *
 * Volume: 127 = full, one step = 0.375 dB (the AICA's total level). The scale comes from
 * CRI's mwSndSetVol (8C0452B4), which maps -95.9..0 dB onto -127..127.
 */
#include <string.h>
#include "sh4rt.h"
#include "platform.h"

#define SHOT_PORTS 64

typedef struct {
    volatile int playing;
    uint32_t addr, pos, len;              /* sound-RAM byte address; position and length in samples */
    uint32_t rate, frac;                  /* 16.16 samples per output frame, and the phase */
    int sig, step, prev;                  /* ADPCM decoder: this sample and the one before */
    int vol, pan;                         /* as set by the game */
    int gl, gr;                           /* 1.15 gains */
} Shot;
static Shot s_shot[SHOT_PORTS];
static int s_ready;

/* 32768 * 10^(-0.375 n / 20): halved every 16 steps (6 dB), the AICA's scale */
static int gain_steps(int n)
{
    static const int frac[16] = { 32768, 31379, 30048, 28774, 27554, 26386, 25268, 24196,
                                  23170, 22188, 21247, 20347, 19484, 18658, 17867, 17109 };
    if (n <= 0) return 32768;
    if (n >= 240) return 0;
    return frac[n & 15] >> (n >> 4);
}
/* 16.16 playback rate for a sample whose own note is `note` when note 60 is played */
static uint32_t note_rate(int note)
{
    static const uint32_t semi[12] = { 65536, 69433, 73562, 77936, 82570, 87480, 92682, 98193, 104032, 110218, 116772, 123715 };
    int d = 60 - note, oct = 0;
    while (d < 0) { d += 12; oct--; }
    while (d >= 12) { d -= 12; oct++; }
    if (oct < -8 || oct > 2) return 65536;
    return oct < 0 ? semi[d] >> -oct : semi[d] << oct;
}
/* Pan: the AICA attenuates the far side by 3 dB per step, 15 steps (the last = silent). */
static void set_gain(Shot *s)
{
    int n = 127 - s->vol, p = s->pan * 15 / 127, l = 0, r = 0;
    if (p > 0) l = p >= 15 ? 240 : p * 8;
    if (p < 0) r = p <= -15 ? 240 : -p * 8;
    if (s->pan <= -128) l = r = 0;        /* the game's MONO setting pans everything hard left for a
                                             one-speaker cable; here mono plays on both sides */
    s->gl = gain_steps(n + l);
    s->gr = gain_steps(n + r);
}
static void ready(void)
{
    int i;
    if (s_ready) return;
    s_ready = 1;
    for (i = 0; i < SHOT_PORTS; i++) { s_shot[i].vol = 127; s_shot[i].pan = 0; set_gain(&s_shot[i]); }
}

/* 8C03E87C(r4 = command block): returns 0 (queued). */
void n_sdHostCmd(Sh4Ctx *c)
{
    uint32_t cmd = RD32(R(4)), a = R(4) + 4;
    Shot *s = &s_shot[RD8(a) & (SHOT_PORTS - 1)];
    ready();
    if (cmd == 17) {
        /* sdShotPlay (8C043518) has just looked the bank up: its sound-RAM address is
         * the first word of its stack frame. */
        uint32_t bank = RD32(R(15)) & 0x1FFFFFu, shot = RD8(a + 2) & 0xFFu, sosp;
        if (bank + 16 + 4 * shot + 4 <= 0x200000u && !memcmp(g_aram + bank, "SOSB", 4) &&
            shot < *(uint32_t *)(g_aram + bank + 12)) {
            sosp = bank + *(uint32_t *)(g_aram + bank + 16 + 4 * shot);
            if (sosp + 64 <= 0x200000u && !memcmp(g_aram + sosp, "SOSP", 4)) {
                const uint16_t *w = (const uint16_t *)(g_aram + sosp + 4);
                uint32_t addr = bank + (((uint32_t)(w[0] & 0x7Fu) << 16) | w[1]), len = w[3];
                plat_audio_lock();
                if (addr + (len + 1) / 2 <= 0x200000u) {
                    s->addr = addr; s->len = len; s->pos = 0;
                    s->sig = s->prev = 0; s->step = 127;
                    s->rate = note_rate((int)(w[20] & 0x7F));
                    s->frac = 0x10000;               /* decode the first sample at once */
                    s->playing = 1;
                }
                plat_audio_unlock();
            }
        }
    } else if (cmd == 21 || cmd == 22) {
        int v = (int)(RD8(a + 1) & 0xFFu) - 128;
        plat_audio_lock();
        if (cmd == 21) s->vol = v; else s->pan = v;
        set_gain(s);
        plat_audio_unlock();
    }
#if !defined(_XBOX)
    {
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        if (getenv("TH_TRACE_SHOT")) printf("   sd cmd %u: %02X %02X %02X %02X pr %08X\n", (unsigned)cmd,
            (unsigned)(RD8(a) & 0xFF), (unsigned)(RD8(a + 1) & 0xFF), (unsigned)(RD8(a + 2) & 0xFF), (unsigned)(RD8(a + 3) & 0xFF), (unsigned)c->pr);
    }
#endif
    R(0) = 0;
}

/* Add the playing effects to a 32-bit stereo mix (called by snd_mix, audio lock held). */
void shot_mix(int *mix, int frames)
{
    static const short scale[8] = { 230, 230, 230, 230, 307, 409, 512, 614 };
    int i, k;
    for (i = 0; i < SHOT_PORTS; i++) {
        Shot *s = &s_shot[i];
        const uint8_t *src = g_aram + s->addr;
        if (!s->playing) continue;
        for (k = 0; k < frames; k++) {
            int n, d, v;
            while (s->frac >= 0x10000u) {
                s->frac -= 0x10000u;
                if (s->pos >= s->len) { s->playing = 0; break; }
                n = (src[s->pos >> 1] >> ((s->pos & 1) << 2)) & 15;
                s->pos++;
                s->prev = s->sig;
                d = (s->step * (2 * (n & 7) + 1)) >> 3;
                if (d > 32767) d = 32767;
                s->sig += (n & 8) ? -d : d;
                if (s->sig > 32767) s->sig = 32767; else if (s->sig < -32768) s->sig = -32768;
                s->step = (s->step * scale[n & 7]) >> 8;
                if (s->step < 127) s->step = 127; else if (s->step > 24576) s->step = 24576;
            }
            if (!s->playing) break;
            v = s->prev + (((s->sig - s->prev) * (int)(s->frac >> 2)) >> 14);     /* linear, as the AICA */
            s->frac += s->rate;
            mix[2 * k]     += (v * s->gl) >> 15;
            mix[2 * k + 1] += (v * s->gr) >> 15;
        }
    }
}
