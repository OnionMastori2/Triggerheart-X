/* njfast.c - Ninja's busiest drawing routines, written directly.
 *
 * On the SH-4 they push every vertex through the store queues as a 32-byte block; the
 * recompiled code did the same a register at a time, and sdk/ta.c took the blocks apart
 * again. Together that was about half of the processor time in a stage. These do the same
 * arithmetic and hand whole strips to ta.c. When something isn't as expected (data not in
 * main RAM, a strip to a buffer instead of the TA, another vertex format) the recompiled
 * original runs instead.
 *
 *   8C01CC48  vertices to screen, one light: x, y, 1/z, intensity (16 bytes each)
 *   8C01C7E4  strips of those with 16-bit UVs   -> TA vertex type 7
 *   8C01B444  strips of those without texture   -> TA vertex type 2
 *   8C0141DC  points as TA sprites (particles)
 */
#include <string.h>
#include "sh4rt.h"
#include "ta.h"

void sh4_report(const char *what, uint32_t a, uint32_t b);
int g_nj_original;                        /* test host: run the recompiled originals */

#define NVERT_TOTAL 0x8C1FD844u           /* Ninja's statistics */
#define NTRI_TOTAL  0x8C1FD840u
#define SCREEN_XF   0x8C1FD7C8u           /* scale x, y, centre x, y */

static int ram_range(uint32_t a, uint32_t n) { return SH4_IS_RAM(a) && (a & 0xFFFFFFu) + n <= 0x1000000u; }
static uint8_t *ram(uint32_t a) { return (uint8_t *)SH4_RAMP(a); }

void h_nj_light(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t a = R(4), src, dst, n, i, near_count = 0;
    const float *q, *s, *k;
    float *d;
    float lx, ly, lz, li_[3];
    __m128 c0, c1, c2, c3, scale, centre, amb, l0, l1, l2, minus1;
    int j;
    if (g_nj_original || !ram_range(a, 36) || ((c->fpscr & (FPSCR_SZ | FPSCR_PR)) != 0)) { original(c); return; }
    n = RD32(a + 20); src = RD32(a + 24); dst = RD32(a + 32);
    if (!n || n > 0x8000u || !ram_range(src, n * 24)) { original(c); return; }
    if ((dst & 0xFC000000u) == 0xE0000000u) dst = sh4_sq_target(dst, n * 16);
    if (!dst || !ram_range(dst, n * 16)) { original(c); return; }
    q = (const float *)ram(a);
    k = (const float *)ram(SCREEN_XF);
    lx = q[0]; ly = q[1]; lz = q[2];
    for (j = 0; j < 3; j++) {                             /* the light's direction in the model's space, times its strength */
        __m128 t = _mm_mul_ss(SS(lx), SS(XF(j * 4)));
        t = _mm_add_ss(t, _mm_mul_ss(SS(ly), SS(XF(j * 4 + 1))));
        t = _mm_add_ss(t, _mm_mul_ss(SS(lz), SS(XF(j * 4 + 2))));
        SS_PUT(li_[j], _mm_mul_ss(t, SS(q[3])));
    }
    l0 = SS(li_[0]); l1 = SS(li_[1]); l2 = SS(li_[2]); amb = SS(q[4]);
    /* columns of the matrix, x and y already times the screen scale */
    scale = _mm_set_ps(0.0f, 1.0f, k[1], k[0]); centre = _mm_set_ps(0.0f, 0.0f, k[3], k[2]);
    c0 = _mm_mul_ps(_mm_loadu_ps(&XF(0)), scale); c1 = _mm_mul_ps(_mm_loadu_ps(&XF(4)), scale);
    c2 = _mm_mul_ps(_mm_loadu_ps(&XF(8)), scale); c3 = _mm_mul_ps(_mm_loadu_ps(&XF(12)), scale);
    minus1 = _mm_set_ss(-1.0f);
    s = (const float *)ram(src); d = (float *)ram(dst);
    i = 0;
    if (n >= 4) {                                         /* four vertices at a time: one register for all the x and so on */
        __m128 m[12], cx = _mm_load1_ps(&k[2]), cy = _mm_load1_ps(&k[3]), L0 = _mm_shuffle_ps(l0, l0, 0), L1 = _mm_shuffle_ps(l1, l1, 0);
        const __m128 L2 = _mm_shuffle_ps(l2, l2, 0), A = _mm_shuffle_ps(amb, amb, 0), M1 = _mm_set1_ps(-1.0f);
        static const uint8_t bits[16] = { 0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4 };
        const __m128 col[4] = { c0, c1, c2, c3 };
        for (j = 0; j < 4; j++) {
            m[j] = _mm_shuffle_ps(col[j], col[j], 0x00);
            m[4 + j] = _mm_shuffle_ps(col[j], col[j], 0x55);
            m[8 + j] = _mm_shuffle_ps(col[j], col[j], 0xAA);
        }
        for (; i + 4 <= n; i += 4, s += 24, d += 16) {
            __m128 a0 = _mm_loadu_ps(s), a1 = _mm_loadu_ps(s + 6), a2 = _mm_loadu_ps(s + 12), a3 = _mm_loadu_ps(s + 18);
            __m128 t0 = _mm_unpacklo_ps(a0, a1), t1 = _mm_unpacklo_ps(a2, a3), t2 = _mm_unpackhi_ps(a0, a1), t3 = _mm_unpackhi_ps(a2, a3);
            __m128 x = _mm_movelh_ps(t0, t1), y = _mm_movehl_ps(t1, t0), z = _mm_movelh_ps(t2, t3), li, iz, X, Y;
            li = _mm_mul_ps(L0, _mm_movehl_ps(t3, t2));   /* normals: x, then y and z */
            t0 = _mm_unpackhi_ps(_mm_loadu_ps(s + 2), _mm_loadu_ps(s + 8)); t1 = _mm_unpackhi_ps(_mm_loadu_ps(s + 14), _mm_loadu_ps(s + 20));
            li = _mm_add_ps(li, _mm_mul_ps(L1, _mm_movelh_ps(t0, t1)));
            li = _mm_max_ps(_mm_add_ps(_mm_add_ps(li, _mm_mul_ps(L2, _mm_movehl_ps(t1, t0))), A), A);
            iz = _mm_add_ps(_mm_add_ps(_mm_mul_ps(m[8], x), _mm_mul_ps(m[9], y)), _mm_add_ps(_mm_mul_ps(m[10], z), m[11]));   /* -w */
            near_count += bits[_mm_movemask_ps(_mm_cmpnlt_ps(iz, M1))];
            iz = _mm_div_ps(M1, iz);
            X = _mm_add_ps(_mm_add_ps(_mm_mul_ps(m[0], x), _mm_mul_ps(m[1], y)), _mm_add_ps(_mm_mul_ps(m[2], z), m[3]));
            Y = _mm_add_ps(_mm_add_ps(_mm_mul_ps(m[4], x), _mm_mul_ps(m[5], y)), _mm_add_ps(_mm_mul_ps(m[6], z), m[7]));
            X = _mm_add_ps(_mm_mul_ps(X, iz), cx); Y = _mm_add_ps(_mm_mul_ps(Y, iz), cy);
            t0 = _mm_unpacklo_ps(X, Y); t1 = _mm_unpacklo_ps(iz, li); t2 = _mm_unpackhi_ps(X, Y); t3 = _mm_unpackhi_ps(iz, li);
            _mm_storeu_ps(d, _mm_movelh_ps(t0, t1)); _mm_storeu_ps(d + 4, _mm_movehl_ps(t1, t0));
            _mm_storeu_ps(d + 8, _mm_movelh_ps(t2, t3)); _mm_storeu_ps(d + 12, _mm_movehl_ps(t3, t2));
        }
    }
    for (; i < n; i++, s += 6, d += 4) {
        __m128 v, z, iz, li;
        v = _mm_add_ps(_mm_mul_ps(c0, _mm_load1_ps(&s[0])), _mm_mul_ps(c1, _mm_load1_ps(&s[1])));
        v = _mm_add_ps(v, _mm_add_ps(_mm_mul_ps(c2, _mm_load1_ps(&s[2])), c3));
        z = _mm_shuffle_ps(v, v, 2);                      /* -w */
        iz = _mm_div_ss(minus1, z);
        if (!_mm_comilt_ss(z, minus1)) near_count++;      /* w <= 1 */
        v = _mm_add_ps(_mm_mul_ps(v, _mm_shuffle_ps(iz, iz, 0)), centre);
        li = _mm_add_ss(_mm_mul_ss(l0, SS(s[3])), _mm_mul_ss(l1, SS(s[4])));
        li = _mm_add_ss(_mm_add_ss(li, _mm_mul_ss(l2, SS(s[5]))), amb);
        li = _mm_max_ss(li, amb);
        _mm_storeu_ps(d, _mm_shuffle_ps(v, _mm_unpacklo_ps(iz, li), 0x44));
    }
    R(6) = near_count;
    R(0) = near_count;
}

/* One vertex' UVs: two 16-bit numbers times the scale. */
static void put_uv(float *o, const int16_t *p, __m128 uvs)
{
    __m128 t = _mm_unpacklo_ps(_mm_cvtsi32_ss(_mm_setzero_ps(), p[0]), _mm_cvtsi32_ss(_mm_setzero_ps(), p[1]));
    _mm_storel_pi((__m64 *)o, _mm_mul_ps(t, uvs));
}
/* Which sides of the screen is it beyond? By the numbers' bits: 0x44200000 = 640, 0x43F00000 = 480. */
static uint32_t beyond(int32_t x, int32_t y)
{
    return (uint32_t)(x < 0) | (uint32_t)(x > 0x44200000) << 1 | (uint32_t)(y < 0) << 2 | (uint32_t)(y > 0x43F00000) << 3;
}

/* A list the game keeps in main RAM until the TA is free for it: the same strips as the
 * 32-byte blocks the TA will get. */
static int strips_to_ram(Sh4Ctx *c, uint32_t count, uint32_t user, int textured)
{
    const int16_t *p = (const int16_t *)ram(R(4));
    const uint8_t *base = ram(R(5));
    uint32_t a = R(7), t = sh4_sq_target(a, 32), total = 0, i;
    __m128 uvs = _mm_load1_ps(&FR(4));
    if (!t || !ram_range(t, 32)) return 0;
    for (i = 0; i < count; i++) {
        int n = *p++, k;
        if (n < 0) n = -n;
        for (k = 0; k < n; k++) {
            const uint32_t *s = (const uint32_t *)(base + (int32_t)p[0] * 16);
            uint32_t *o;
            if (!(a & 0xFFFFFu)) t = sh4_sq_target(a, 32);           /* the next 1 MB page has a mapping of its own */
            if (!t || !SH4_IS_RAM(t)) { sh4_report("Ninja strips: no place for them", a, t); return 1; }
            o = (uint32_t *)ram(t);
            o[0] = k == n - 1 ? 0xF0000000u : 0xE0000000u;
            o[1] = s[0]; o[2] = s[1]; o[3] = s[2]; o[6] = s[3];
            if (textured) {
                float *f = (float *)o;
                put_uv(&f[4], p + 1, uvs); SS_PUT(f[7], _mm_sub_ss(SS(*(const float *)&s[3]), _mm_set_ss(1.0f)));
                p += 3;
            } else { o[4] = o[5] = 0; o[7] = 0xF0000000u; p++; }
            if (k >= 2) p += user;
            a += 32; t += 32;
        }
        total += (uint32_t)n;
    }
    WR32(NVERT_TOTAL, RD32(NVERT_TOTAL) + total);
    WR32(NTRI_TOTAL, RD32(NTRI_TOTAL) + total);
    R(7) = a; R(0) = a;
    return 1;
}

/* Both strip routines. r4 strips, r5 vertices, r6 number of strips | user words << 14,
 * r7 destination, fr4 UV scale. A strip: length (negative: other winding), then per vertex
 * its index and, if textured, u and v; user words after the third and later ones. */
static void strips(Sh4Ctx *c, Sh4Fn original, int textured)
{
    uint32_t count = R(6) & 0x3FFFu, user = (R(6) >> 14) & 3u, total = 0, i;
    int type = textured ? 7 : 2, per = textured ? 3 : 1;
    const int16_t *p;
    const uint8_t *base;
    __m128 uvs = _mm_load1_ps(&FR(4));
    if (g_nj_original || !count || !ram_range(R(4), 4) || !SH4_IS_RAM(R(5)) || (c->fpscr & (FPSCR_SZ | FPSCR_PR)) ||
        (R(7) & 0xFC00001Fu) != 0xE0000000u) { original(c); return; }
    if (sh4_sq_is_ta(R(7))) { if (!ta_direct(type)) { original(c); return; } }
    else { if (!strips_to_ram(c, count, user, textured)) original(c); return; }
    p = (const int16_t *)ram(R(4)); base = ram(R(5));
    for (i = 0; i < count; i++) {
        int n = *p++, k;
        TaVertex *v;
        uint32_t out = 15;
        if (n < 0) n = -n;
        v = ta_strip_direct(n);
        for (k = 0; k < n; k++) {
            const uint32_t *s = (const uint32_t *)(base + (int32_t)p[0] * 16);
            if (v) {
                uint32_t *o = (uint32_t *)&v[k];
                o[0] = s[0]; o[1] = s[1]; o[2] = s[2];
                v[k].base = s[3];                         /* intensity: ta_shade makes the colours */
                if (out) out &= beyond((int32_t)s[0], (int32_t)s[1]);
                if (textured) put_uv(&v[k].u, p + 1, uvs);
                else v[k].u = v[k].v = 0;
            }
            p += per;
            if (k >= 2) p += user;
        }
        if (v) { if (out) ta_strip_cancel(n); else ta_shade(v, n, textured); }      /* wholly beside the screen: not drawn */
        total += (uint32_t)n;
    }
    WR32(NVERT_TOTAL, RD32(NVERT_TOTAL) + total);
    WR32(NTRI_TOTAL, RD32(NTRI_TOTAL) + total);
    R(7) += total * 32u;
    R(0) = R(7);
}
void h_nj_strip_uv(Sh4Ctx *c, Sh4Fn original) { strips(c, original, 1); }
void h_nj_strip(Sh4Ctx *c, Sh4Fn original) { strips(c, original, 0); }

/* 8C0141DC  points as small squares facing the camera (njDrawSprite-like; explosions and the
 * bomb are thousands of them): r4 points (x, y, z), r5 how many, fr4 and fr5 half the size.
 * Each becomes a TA sprite, 64 bytes, in the list at *8C1FDBF4, which moves on. Points nearer
 * or farther than the limits at 8C1FD7F8 are left out; here also those beside the screen. */
#define POINT_LIST  0x8C1FDBF4u
#define POINT_LIMIT 0x8C1FD7F8u            /* farthest, nearest */
#define POINT_SCALE 0x8C1FD7E0u
void h_nj_points(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t n = R(5), a = RD32(POINT_LIST), t, i;
    const float *p, *k = (const float *)ram(SCREEN_XF), *lim = (const float *)ram(POINT_LIMIT);
    __m128 c0, c1, c2, c3, scale, centre, size, far_, near_, minus1 = _mm_set_ss(-1.0f);
    if (g_nj_original || !n || n > 0x10000u || !ram_range(R(4), n * 12) || (c->fpscr & (FPSCR_SZ | FPSCR_PR)) ||
        (a & 0xFC00001Fu) != 0xE0000000u || !(t = sh4_sq_target(a, n * 64)) || !ram_range(t, n * 64)) { original(c); return; }
    p = (const float *)ram(R(4));
    scale = _mm_set_ps(0.0f, 1.0f, k[1], k[0]); centre = _mm_set_ps(0.0f, 0.0f, k[3], k[2]);
    c0 = _mm_mul_ps(_mm_loadu_ps(&XF(0)), scale); c1 = _mm_mul_ps(_mm_loadu_ps(&XF(4)), scale);
    c2 = _mm_mul_ps(_mm_loadu_ps(&XF(8)), scale); c3 = _mm_mul_ps(_mm_loadu_ps(&XF(12)), scale);
    size = _mm_mul_ps(_mm_unpacklo_ps(SS(FR(4)), SS(FR(5))), _mm_load1_ps((const float *)ram(POINT_SCALE)));
    far_ = SS(lim[0]); near_ = SS(lim[1]);
    for (i = 0; i < n; i++, p += 3) {
        union { float f[4]; uint32_t u[4]; } lo, hi;     /* x - w, y - h; x + w, y + h */
        uint32_t *o, iz;
        __m128 v, w, z, h;
        v = _mm_add_ps(_mm_mul_ps(c0, _mm_load1_ps(&p[0])), _mm_mul_ps(c1, _mm_load1_ps(&p[1])));
        v = _mm_add_ps(v, _mm_add_ps(_mm_mul_ps(c2, _mm_load1_ps(&p[2])), c3));
        z = _mm_shuffle_ps(v, v, 2);                      /* -w */
        w = _mm_sub_ss(_mm_setzero_ps(), z);
        if (_mm_comigt_ss(near_, w) || _mm_comigt_ss(w, far_)) continue;
        w = _mm_div_ss(minus1, z);
        _mm_store_ss((float *)&iz, w);
        w = _mm_shuffle_ps(w, w, 0);
        v = _mm_add_ps(_mm_mul_ps(v, w), centre); h = _mm_mul_ps(size, w);
        _mm_storeu_ps(lo.f, _mm_sub_ps(v, h)); _mm_storeu_ps(hi.f, _mm_add_ps(v, h));
        if ((int32_t)hi.u[0] < 0 || (int32_t)hi.u[1] < 0 || (int32_t)lo.u[0] > 0x44200000 || (int32_t)lo.u[1] > 0x43F00000) continue;
        o = (uint32_t *)ram(t);
        o[0] = 0xF0000000u;
        o[1] = lo.u[0]; o[2] = hi.u[1]; o[3] = iz;
        o[4] = lo.u[0]; o[5] = lo.u[1]; o[6] = iz;
        o[7] = hi.u[0]; o[8] = lo.u[1]; o[9] = iz;
        o[10] = hi.u[0]; o[11] = hi.u[1]; o[12] = 0;
        o[13] = 0x00003F80u; o[14] = 0; o[15] = 0x3F800000u;
        a += 64; t += 64;
    }
    R(1) = a;
    WR32(POINT_LIST, a);
}
