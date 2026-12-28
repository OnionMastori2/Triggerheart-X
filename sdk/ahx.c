/* ahx.c - decodes CRI's AHX, the voices of the PS2 version's story scenes.
 *
 * AHX is MPEG-2 audio layer II, one channel, in a header like ADX's: +2 where the sound
 * starts (less 4), +8 sampling rate, +12 number of samples, all big-endian. The frames
 * leave out layer II's padding: each ends with its last sample, rounded up to a byte. The
 * frame headers are always the same and don't tell the real rate. Written from the
 * standard (ISO 13818-3 / 11172-3), for this one form of it.
 */
#include <stdlib.h>
#include <string.h>
#include "native.h"

struct Ahx {
    const uint8_t *p, *end;
    unsigned bits; int have;
    long left;
    int at;                             /* position in v */
    float v[1024];
    float cosines[128];                 /* cos(n pi / 64) */
    float scale[64];                    /* scale factors: 2 ^ (1 - n / 3) */
};

/* The synthesis window (the standard's table 3-B.3) times 32768, first half and the middle;
 * the second half mirrors it with the sign changed except at multiples of 64. */
static const int s_window[257] = {
     0, -1, -1, -1, -1, -1, -1, -2, -2, -2, -2, -3, -3, -4, -4, -5, -5, -6, -7, -7, -8, -9, -10, -11, -13, -14, -16, -17, -19, -21, -24, -26,
   -29, -31, -35, -38, -41, -45, -49, -53, -58, -63, -68, -73, -79, -85, -91, -97, -104, -111, -117, -125, -132, -139, -147, -154, -161, -169, -176, -183, -190, -196, -202, -208,
   213, 218, 222, 225, 227, 228, 228, 227, 224, 221, 215, 208, 200, 189, 177, 163, 146, 127, 106, 83, 57, 29, -2, -36, -72, -111, -153, -197, -244, -294, -347, -401,
  -459, -519, -581, -645, -711, -779, -848, -919, -991, -1064, -1137, -1210, -1283, -1356, -1428, -1498, -1567, -1634, -1698, -1759, -1817, -1870, -1919, -1962, -2001, -2032, -2057, -2075, -2085, -2087, -2080, -2063,
  2037, 2000, 1952, 1893, 1822, 1739, 1644, 1535, 1414, 1280, 1131, 970, 794, 605, 402, 185, -45, -288, -545, -814, -1095, -1388, -1692, -2006, -2330, -2663, -3004, -3351, -3705, -4063, -4425, -4788,
 -5153, -5517, -5879, -6237, -6589, -6935, -7271, -7597, -7910, -8209, -8491, -8755, -8998, -9219, -9416, -9585, -9727, -9838, -9916, -9959, -9966, -9935, -9863, -9750, -9592, -9389, -9139, -8840, -8492, -8092, -7640, -7134,
  6574, 5959, 5288, 4561, 3776, 2935, 2037, 1082, 70, -998, -2122, -3300, -4533, -5818, -7154, -8540, -9975, -11455, -12980, -14548, -16155, -17799, -19478, -21189, -22929, -24694, -26482, -28289, -30112, -31947, -33791, -35640,
 -37489, -39336, -41176, -43006, -44821, -46617, -48390, -50137, -51853, -53534, -55178, -56778, -58333, -59838, -61289, -62684, -64019, -65290, -66494, -67629, -68692, -69679, -70590, -71420, -72169, -72835, -73415, -73908, -74313, -74630, -74856, -74992,
  75038 };

static unsigned get(Ahx *a, int n)
{
    while (a->have < n) { a->bits = a->bits << 8 | (a->p < a->end ? *a->p : 0); a->p++; a->have += 8; }
    a->have -= n;
    return a->bits >> a->have & ((1u << n) - 1);
}

Ahx *ahx_open(const uint8_t *d, long len, int *rate, long *samples)
{
    Ahx *a;
    long head;
    int i;
    double c, s, x = 1, y = 0;
    if (len < 64 || d[0] != 0x80 || d[1] || (d[4] != 0x11 && d[4] != 0x10) || d[7] != 1) return 0;
    head = (d[2] << 8 | d[3]) + 4;
    if (head >= len || !(a = (Ahx *)calloc(1, sizeof *a))) return 0;
    *rate = d[8] << 24 | d[9] << 16 | d[10] << 8 | d[11];
    *samples = a->left = (long)d[12] << 24 | d[13] << 16 | d[14] << 8 | d[15];
    a->p = d + head; a->end = d + len;
    c = 0.99879545620517239; s = 0.049067674327418015;      /* pi / 64 */
    for (i = 0; i < 128; i++) { double t = x * c - y * s; a->cosines[i] = (float)x; y = x * s + y * c; x = t; }
    for (x = 2, i = 0; i < 63; i++, x *= 0.79370052598409974) a->scale[i] = (float)x;
    return a;
}

/* 32 subband samples in, 32 sound samples out */
static void synth(Ahx *a, const float *in, short *out)
{
    float *v = a->v + (a->at = (a->at - 64) & 1023);
    int i, k;
    for (i = 0; i < 64; i++) {
        float t = 0;
        for (k = 0; k < 32; k++) if (in[k] != 0) t += in[k] * a->cosines[((16 + i) * (2 * k + 1)) & 127];
        v[i] = t;
    }
    for (i = 0; i < 32; i++) {
        float t = 0;
        int n;
        for (k = 0; k < 16; k++) {
            int d = i + 32 * k, m = d <= 256 ? d : 512 - d, w = s_window[m];
            if (d > 256 && m & 63) w = -w;
            t += a->v[(a->at + 128 * (k >> 1) + (k & 1 ? 96 : 0) + i) & 1023] * (float)w;
        }
        n = (int)(t * 0.5f);
        out[i] = (short)(n > 32767 ? 32767 : n < -32768 ? -32768 : n);
    }
}

int ahx_decode(Ahx *a, short *out)
{
    static const unsigned char steps4[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 }, steps3[8] = { 0, 1, 2, 4, 5, 6, 7, 8 };
    /* quantiser: 1: 3 steps, 2: 5, 3: 7, 4: 9, then 15, 31, ... 16383 */
    static const unsigned char bits[16] = { 0, 5, 7, 3, 10, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14 };
    unsigned char alloc[30], sel[30], sf[30][3];
    int sb, gr, k, n;
    if (a->left <= 0 || a->end - a->p < 8) return 0;
    a->have = 0;
    if (a->p[0] != 0xFF || (a->p[1] & 0xF0) != 0xF0) return 0;          /* "(c)CRI": the end */
    a->p += 4;
    for (sb = 0; sb < 30; sb++)
        alloc[sb] = sb < 4 ? steps4[get(a, 4)] : sb < 11 ? steps3[get(a, 3)] : (unsigned char)("\0\1\2\4"[get(a, 2)]);
    for (sb = 0; sb < 30; sb++) if (alloc[sb]) sel[sb] = (unsigned char)get(a, 2);
    for (sb = 0; sb < 30; sb++) {
        if (!alloc[sb]) continue;
        sf[sb][0] = (unsigned char)get(a, 6);
        sf[sb][1] = sel[sb] == 0 || sel[sb] == 3 ? (unsigned char)get(a, 6) : sf[sb][0];
        sf[sb][2] = sel[sb] == 0 || sel[sb] == 1 ? (unsigned char)get(a, 6) : sf[sb][1];
    }
    for (gr = 0; gr < 12; gr++) {
        float x[3][32];
        memset(x, 0, sizeof x);
        for (sb = 0; sb < 30; sb++) {
            int q = alloc[sb], levels;
            unsigned s[3];
            float f;
            if (!q) continue;
            f = a->scale[sf[sb][gr >> 2]];
            if (q == 1 || q == 2 || q == 4) {
                unsigned c = get(a, bits[q]);
                levels = 2 * q + 1;
                s[0] = c % (unsigned)levels; c /= (unsigned)levels; s[1] = c % (unsigned)levels; s[2] = c / (unsigned)levels;
            } else {
                levels = (1 << bits[q]) - 1;
                for (k = 0; k < 3; k++) s[k] = get(a, bits[q]);
            }
            f /= (float)levels;
            for (k = 0; k < 3; k++) x[k][sb] = (float)(2 * (int)s[k] - (levels - 1)) * f;
        }
        for (k = 0; k < 3; k++) synth(a, x[k], out + 96 * gr + 32 * k);
    }
    n = a->left < 1152 ? (int)a->left : 1152;
    a->left -= n;
    return n;
}

void ahx_close(Ahx *a) { free(a); }
