/* test_helpers.c - direct checks of runtime/sh4rt.h helpers against independent references. */
#include <stdio.h>
#include <math.h>
#include "../runtime/sh4rt.h"
/* linked with runtime/sh4rt.c; no recompiled functions needed */
typedef struct { uint32_t addr; Sh4Fn fn; } Sh4FnEntry;
const unsigned g_functab_count = 0;
const Sh4FnEntry g_functab[1];

static uint32_t x = 88172645u;
static uint32_t rnd(void) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }

/* reference shifts written from the manual's description, via 64-bit arithmetic */
static uint32_t ref_shad(uint32_t v, uint32_t s) {
    int32_t sh = (int32_t)s;
    if (sh >= 0) return (uint32_t)((uint64_t)v << (sh & 31));
    { int amt = 32 - (sh & 31); if (amt == 32) return (int32_t)v < 0 ? 0xFFFFFFFFu : 0; return (uint32_t)(((int64_t)(int32_t)v) >> amt); }
}
static uint32_t ref_shld(uint32_t v, uint32_t s) {
    int32_t sh = (int32_t)s;
    if (sh >= 0) return (uint32_t)((uint64_t)v << (sh & 31));
    { int amt = 32 - (sh & 31); return amt == 32 ? 0 : v >> amt; }
}
int main(void)
{
    Sh4Ctx *c = &g_ctx; int i, bad = 0; double maxerr = 0;
    for (i = 0; i < 1000000; i++) {
        uint32_t v = rnd(), s = rnd();
        if (sh4_shad(c, v, s) != ref_shad(v, s)) { if (bad++ < 3) printf("shad %08X %08X\n", v, s); }
        if (sh4_shld(c, v, s) != ref_shld(v, s)) { if (bad++ < 3) printf("shld %08X %08X\n", v, s); }
    }
    printf("shad/shld: %d mismatches in 2M\n", bad);
    /* negc: 0 - Rm - T with borrow */
    for (i = 0, bad = 0; i < 1000000; i++) {
        uint32_t m = (i & 7) ? rnd() : 0, t = rnd() & 1; uint64_t r = (uint64_t)0 - m - t;
        c->r[1] = m; c->t = t; sh4_negc(c, 1, 2);
        if (c->r[2] != (uint32_t)r || c->t != (uint32_t)((r >> 32) & 1)) bad++;
    }
    printf("negc: %d mismatches in 1M\n", bad);
    /* ftrc saturation */
    {
        float in[] = { 0.f, 1.9f, -1.9f, 2147483648.f, -2147483904.f, 1e20f, -1e20f, NAN };
        uint32_t want[] = { 0, 1, 0xFFFFFFFFu, 0x7FFFFFFFu, 0x80000000u, 0x7FFFFFFFu, 0x80000000u, 0x80000000u };
        c->fpscr = 0; bad = 0;
        for (i = 0; i < 8; i++) { FR(2) = in[i]; sh4_ftrc(c, 2); if (c->fpul != want[i]) { bad++; printf("ftrc %g -> %08X\n", in[i], c->fpul); } }
        printf("ftrc: %d mismatches in 8\n", bad);
    }
    /* fsca against sin/cos */
    for (i = 0; i < 65536; i += 7) {
        double ang = i * (6.283185307179586 / 65536.0);
        c->fpul = (uint32_t)i; sh4_fsca(c, 4);
        if (fabs(FR(4) - sin(ang)) > maxerr) maxerr = fabs(FR(4) - sin(ang));
        if (fabs(FR(5) - cos(ang)) > maxerr) maxerr = fabs(FR(5) - cos(ang));
    }
    printf("fsca: max error %.2e (hardware is accurate to ~1e-5)\n", maxerr);
    /* double-precision path: DR2 = DR2 + DR4 */
    c->fpscr = FPSCR_PR; sh4_setdr(c, 2, 1.25); sh4_setdr(c, 4, 2.5); sh4_fadd(c, 4, 2);
    printf("fadd PR=1: %s\n", sh4_getdr(c, 2) == 3.75 ? "ok" : "WRONG");
    /* FR bank swap through FPSCR */
    c->fpscr = 0; FR(0) = 1.f; XF(0) = 2.f; sh4_set_fpscr(c, FPSCR_FR);
    printf("frchg bank swap: %s\n", (FR(0) == 2.f && XF(0) == 1.f) ? "ok" : "WRONG");
    return 0;
}
