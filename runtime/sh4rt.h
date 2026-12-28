/* sh4rt.h - guest state and helpers used by the recompiled SH-4 code (README §5.3).
 *
 * Generated code (generated/funcs_NNN.c) includes only this header. Everything here
 * is plain C that compiles with both MSVC (RXDK) and gcc (test host).
 * Guest and host are both little-endian, so memory needs no byte swapping.
 */
#ifndef SH4RT_H
#define SH4RT_H

#include <stdint.h>
#include <string.h>
#include <math.h>

#if defined(_MSC_VER)
#  define SH4_INLINE static __forceinline
#else
#  define SH4_INLINE static inline __attribute__((always_inline))
#endif

/* Generated functions get the context in a register: on 32-bit x86 this makes
 * every guest-register access a short [reg+disp] instruction instead of a
 * 4-byte absolute address (about a third smaller code; README §6). */
#if defined(_MSC_VER) && defined(_M_IX86)
#  define SH4_CALL __fastcall
#elif defined(__GNUC__) && defined(__i386__)
#  define SH4_CALL __attribute__((fastcall))
#else
#  define SH4_CALL
#endif

/* ---- guest context -------------------------------------------------- */
typedef union { float f[16]; uint32_t i[16]; } Sh4FBank;

typedef struct Sh4Ctx {   /* what the code uses most comes first: within 128 bytes the instructions are shorter */
    uint32_t r[16];
    uint32_t t, pr;
    int32_t  poll;            /* function entries until interrupts are looked at again (SH4_IRQ_CHECK) */
    uint32_t fpul, macl, gbr, fpscr, mach;
    Sh4FBank fr;              /* current FP bank */
    Sh4FBank xf;              /* other FP bank (XMTRX for ftrv) */
    uint32_t s, q, m;         /* SR bits kept separately (and t) */
    uint32_t sr_rest;         /* MD, RB, BL, FD, IMASK (T/S/Q/M bits are zero here) */
    uint32_t rbank[8];        /* the inactive bank of r0-r7 */
    uint32_t vbr, ssr, spc, sgr, dbr;
} Sh4Ctx;

extern Sh4Ctx g_ctx;          /* the one guest context; generated code reaches it through `c` */
extern uint8_t *g_ram;        /* 16 MB, guest 0x0C000000 (P1 0x8C000000) */
extern uint8_t *g_aram;       /* 2 MB sound RAM, guest 0x00800000 (plain storage, no AICA) */
extern uint8_t *g_vram;       /* 8 MB VRAM, linear (64-bit view) layout */
void sh4_vram_written(uint32_t off, uint32_t len);   /* renderer wrote VRAM (render to texture) */
extern uint32_t g_pvrregs[0x2000 / 4];   /* PowerVR register store (A05F8000-A05F9FFF) */
void sh4_set_ta_hook(void (*hook)(const uint32_t *blk));   /* 32-byte TA FIFO blocks */

/* Single-precision arithmetic by SSE intrinsics. Written as plain C, MSVC's /arch:SSE still
 * makes x87 code of nearly all of it, which the console runs well enough but xemu very
 * slowly (every x87 instruction is an 80-bit software calculation there). */
#include <xmmintrin.h>
#define SS(x)       _mm_load_ss(&(x))
#define SS_PUT(x,v) _mm_store_ss(&(x), (v))

#define R(n)    (c->r[(n)])
#define T       (c->t)
#define FR(n)   (c->fr.f[(n)])
#define FRI(n)  (c->fr.i[(n)])
#define XF(n)   (c->xf.f[(n)])
#define XFI(n)  (c->xf.i[(n)])

#define SR_MD   0x40000000u
#define SR_RB   0x20000000u
#define SR_BL   0x10000000u
#define FPSCR_FR 0x00200000u
#define FPSCR_SZ 0x00100000u
#define FPSCR_PR 0x00080000u

/* ---- memory ------------------------------------------------------------ */
/* Main RAM is physical 0x0C000000-0x0FFFFFFF (16 MB, mirrored), reached through
 * P0/P1/P2/P3. Anything else (hardware registers, store queues, VRAM, sound RAM)
 * goes to the slow path in the runtime. */
#define SH4_IS_RAM(a)  ((((a) & 0x1C000000u) == 0x0C000000u) && ((a) < 0xE0000000u))
#define SH4_RAMP(a)    (g_ram + ((a) & 0x00FFFFFFu))

/* The game itself uses P1 addresses (8C000000-8CFFFFFF) nearly always: only those are looked
 * for inline, with one comparison; sh4_slow_* knows the other mirrors as well. */
#define SH4_IS_P1(a)   ((uint32_t)((a) - 0x8C000000u) < 0x01000000u)
#if defined(_M_IX86) || defined(__i386__)
extern uintptr_t g_ram_p1;    /* g_ram - 8C000000 */
#  define SH4_P1(a)    ((uint8_t *)(g_ram_p1 + (a)))
#else
#  define SH4_P1(a)    (g_ram + (uint32_t)((a) - 0x8C000000u))
#endif

uint32_t sh4_slow_r8(uint32_t a);
uint32_t sh4_slow_r16(uint32_t a);
uint32_t sh4_slow_r32(uint32_t a);
void     sh4_slow_w8(uint32_t a, uint32_t v);
void     sh4_slow_w16(uint32_t a, uint32_t v);
void     sh4_slow_w32(uint32_t a, uint32_t v);

SH4_INLINE uint32_t RD8(uint32_t a)  { return SH4_IS_P1(a) ? *(uint8_t  *)SH4_P1(a) : sh4_slow_r8(a); }
SH4_INLINE uint32_t RD16(uint32_t a) { return SH4_IS_P1(a) ? *(uint16_t *)SH4_P1(a) : sh4_slow_r16(a); }
SH4_INLINE uint32_t RD32(uint32_t a) { return SH4_IS_P1(a) ? *(uint32_t *)SH4_P1(a) : sh4_slow_r32(a); }
SH4_INLINE void WR8(uint32_t a, uint32_t v)  { if (SH4_IS_P1(a)) *(uint8_t  *)SH4_P1(a) = (uint8_t)v;  else sh4_slow_w8(a, v); }
SH4_INLINE void WR16(uint32_t a, uint32_t v) { if (SH4_IS_P1(a)) *(uint16_t *)SH4_P1(a) = (uint16_t)v; else sh4_slow_w16(a, v); }
SH4_INLINE void WR32(uint32_t a, uint32_t v) { if (SH4_IS_P1(a)) *(uint32_t *)SH4_P1(a) = v;           else sh4_slow_w32(a, v); }

/* Stack accesses (base register r15) always hit RAM: no hardware check. */
#define RDS8(a)     (*(uint8_t  *)SH4_P1(a))
#define RDS16(a)    (*(uint16_t *)SH4_P1(a))
#define RDS32(a)    (*(uint32_t *)SH4_P1(a))
#define WRS8(a, v)  (*(uint8_t  *)SH4_P1(a) = (uint8_t)(v))
#define WRS16(a, v) (*(uint16_t *)SH4_P1(a) = (uint16_t)(v))
#define WRS32(a, v) (*(uint32_t *)SH4_P1(a) = (uint32_t)(v))

#define SX8(v)   ((uint32_t)(int32_t)(int8_t)(v))
#define SX16(v)  ((uint32_t)(int32_t)(int16_t)(v))

/* ---- debug call stack ------------------------------------------------ */
/* Interrupts (README §5.3): Holly's ASIC interrupts are delivered between guest
 * functions. Anything that may make one deliverable (a Holly event, the platform's
 * vertical blank) sets g_irq_check; function entry and SR writes then call
 * sh4_irq_poll, which runs the game's own handler from the vector table. */
extern volatile int g_irq_check;
void sh4_irq_poll(Sh4Ctx *c);
void sh4_holly_event(int bit);          /* raise SB_ISTNRM bit (0-21) */
extern unsigned long g_holly_count[22]; /* events raised per bit (freeze screen) */
void sh4_vblank_tick(void);             /* platform: a vertical blank happened (any thread) */
void sh4_set_render_hook(void (*hook)(void));   /* STARTRENDER written (A05F8014) */
int  sh4_in_irq(void);                  /* inside an interrupt handler run by sh4_irq_poll */
void sh4_set_irq_exit_hook(void (*hook)(Sh4Ctx *c));   /* after a handler, interrupted state restored */
void sh4_set_maple_hook(void (*hook)(uint32_t table));   /* Maple DMA started (SB_MDST) */
extern int g_tmu_armed;                 /* a TMU interrupt is enabled: poll it now and then */
void sh4_set_clock(unsigned long long (*us)(void));   /* platform: monotonic microseconds */
/* At function entry: one countdown. The look itself every 64 entries is a delay of a few
 * microseconds, and none for what the game's own thread raises (sh4_irq_raise). */
void sh4_irq_tick(Sh4Ctx *c);
#define SH4_IRQ_CHECK(c) do { if (--(c)->poll < 0) sh4_irq_tick(c); } while (0)

/* Build with SH4_CALLSTACK defined to record the guest call chain (function
 * entry addresses) so faults can show how execution got there. Off by default:
 * then the macros cost nothing. */
#if defined(SH4_CALLSTACK)
#  define SH4_CALLSTACK_MAX 256
extern uint32_t g_callstack[SH4_CALLSTACK_MAX];
extern int      g_callstack_depth;
extern int      g_trace_depth;          /* > 0: log every call up to this depth */
void sh4_trace_call(uint32_t addr, int depth);
#  define SH4_ENTER(a) do { if (g_callstack_depth < SH4_CALLSTACK_MAX) g_callstack[g_callstack_depth] = (a); \
                            g_callstack_depth++; if (g_callstack_depth <= g_trace_depth) sh4_trace_call((a), g_callstack_depth); \
                            SH4_IRQ_CHECK(c); } while (0)
extern uint32_t g_trace_ret;            /* debug: report r0 when this function returns */
void sh4_trace_ret(Sh4Ctx *c);
#  define SH4_RET      do { if (g_trace_ret && g_callstack_depth > 0 && g_callstack_depth <= SH4_CALLSTACK_MAX && \
                            g_callstack[g_callstack_depth - 1] == g_trace_ret) sh4_trace_ret(c); \
                            g_callstack_depth--; return; } while (0)
#else
#  define SH4_ENTER(a) SH4_IRQ_CHECK(c)
#  define SH4_RET      return
#endif

/* ---- setjmp / longjmp ---------------------------------------------------
 * The game's setjmp (8C05B4B0) is called through a host setjmp taken at the call
 * site (recomp.py); its longjmp (8C05B29C) is native and jumps back there, after
 * which sh4_jmp_landed reloads the registers from the guest jmp_buf. */
#include <setjmp.h>
jmp_buf *sh4_jmp_slot(Sh4Ctx *c, uint32_t guest_buf);
void sh4_jmp_landed(Sh4Ctx *c, uint32_t guest_buf);
void n_crt_longjmp(Sh4Ctx *c);

/* ---- control flow ------------------------------------------------------ */
typedef void (SH4_CALL *Sh4Fn)(Sh4Ctx *c);
void SH4_CALL sh4_dispatch(Sh4Ctx *c, uint32_t addr);       /* call guest function at addr */
void sh4_bad_jump(Sh4Ctx *c, uint32_t from, uint32_t to);
void sh4_trapa(Sh4Ctx *c, uint32_t imm);
void sh4_sleep(Sh4Ctx *c);
void sh4_pref_sq(uint32_t addr);            /* store-queue flush */
uint32_t sh4_sq_target(uint32_t addr, uint32_t size);   /* where a store-queue address range goes (P2 address), 0 = not one place */
int  sh4_sq_is_ta(uint32_t addr);          /* ... is it the TA's polygon input? */
#define sh4_pref(c, a) do { uint32_t p_ = (a); if ((p_ & 0xFC000000u) == 0xE0000000u) sh4_pref_sq(p_); } while (0)   /* else a cache hint */

/* ---- status register --------------------------------------------------- */
SH4_INLINE uint32_t sh4_get_sr(Sh4Ctx *c) {
    return c->sr_rest | (c->m << 9) | (c->q << 8) | (c->s << 1) | c->t;
}
SH4_INLINE void sh4_set_sr(Sh4Ctx *c, uint32_t v) {
    uint32_t old = c->sr_rest;
    uint32_t oldbank = (old & SR_MD) && (old & SR_RB);
    uint32_t newbank = (v & SR_MD) && (v & SR_RB);
    if (oldbank != newbank) {               /* swap r0-r7 with the other bank */
        int i; for (i = 0; i < 8; i++) { uint32_t x = c->r[i]; c->r[i] = c->rbank[i]; c->rbank[i] = x; }
    }
    c->t = v & 1; c->s = (v >> 1) & 1; c->q = (v >> 8) & 1; c->m = (v >> 9) & 1;
    c->sr_rest = v & 0x700083F0u;        /* MD RB BL FD IMASK */
    if (((old ^ v) & 0x100000F0u) && g_irq_check) sh4_irq_poll(c);   /* mask lowered: deliver */
}

/* ---- integer helpers -------------------------------------------------- */
SH4_INLINE void sh4_addc(Sh4Ctx *c, int m, int n) {
    uint32_t a = R(n), b = R(m), s = a + b, r = s + T;
    T = (s < a) | (r < s); R(n) = r;
}
SH4_INLINE void sh4_subc(Sh4Ctx *c, int m, int n) {
    uint32_t a = R(n), b = R(m), d = a - b, r = d - T;
    T = (a < b) | (d < r); R(n) = r;
}
SH4_INLINE void sh4_addv(Sh4Ctx *c, int m, int n) {
    int32_t a = (int32_t)R(n), b = (int32_t)R(m); uint32_t r = (uint32_t)a + (uint32_t)b;
    T = ((a >= 0) == (b >= 0)) && (((int32_t)r >= 0) != (a >= 0)); R(n) = r;
}
SH4_INLINE void sh4_subv(Sh4Ctx *c, int m, int n) {
    int32_t a = (int32_t)R(n), b = (int32_t)R(m); uint32_t r = (uint32_t)a - (uint32_t)b;
    T = ((a >= 0) != (b >= 0)) && (((int32_t)r >= 0) != (a >= 0)); R(n) = r;
}
SH4_INLINE void sh4_negc(Sh4Ctx *c, int m, int n) {
    uint32_t v = R(m), r = 0u - v - T;
    T = (v != 0) | (r > 0u - v) ; R(n) = r;
}
SH4_INLINE void sh4_div0s(Sh4Ctx *c, int m, int n) {
    c->q = R(n) >> 31; c->m = R(m) >> 31; T = c->q ^ c->m;
}
SH4_INLINE void sh4_div0u(Sh4Ctx *c) { c->q = c->m = T = 0; }
SH4_INLINE void sh4_div1(Sh4Ctx *c, int m, int n) {      /* SH-4 software manual, DIV1 */
    uint32_t old_q = c->q, tmp0, tmp2 = R(m), tmp1;
    c->q = R(n) >> 31;
    R(n) = (R(n) << 1) | T;
    tmp0 = R(n);
    if (!old_q) {
        if (!c->m) { R(n) -= tmp2; tmp1 = (R(n) > tmp0); c->q = c->q ? (tmp1 == 0) : tmp1; }
        else          { R(n) += tmp2; tmp1 = (R(n) < tmp0); c->q = c->q ? tmp1 : (tmp1 == 0); }
    } else {
        if (!c->m) { R(n) += tmp2; tmp1 = (R(n) < tmp0); c->q = c->q ? (tmp1 == 0) : tmp1; }
        else          { R(n) -= tmp2; tmp1 = (R(n) > tmp0); c->q = c->q ? tmp1 : (tmp1 == 0); }
    }
    T = (c->q == c->m);
}
SH4_INLINE void sh4_dmuls(Sh4Ctx *c, int m, int n) {
    int64_t r = (int64_t)(int32_t)R(n) * (int64_t)(int32_t)R(m);
    c->mach = (uint32_t)((uint64_t)r >> 32); c->macl = (uint32_t)r;
}
SH4_INLINE void sh4_dmulu(Sh4Ctx *c, int m, int n) {
    uint64_t r = (uint64_t)R(n) * (uint64_t)R(m);
    c->mach = (uint32_t)(r >> 32); c->macl = (uint32_t)r;
}
SH4_INLINE void sh4_macl(Sh4Ctx *c, int m, int n) {      /* mac.l @Rm+,@Rn+ */
    int64_t a = (int32_t)RD32(R(n)), b; int64_t acc, r;
    R(n) += 4; b = (int32_t)RD32(R(m)); R(m) += 4;
    acc = (int64_t)(((uint64_t)c->mach << 32) | c->macl);
    r = acc + a * b;
    if (c->s) {                            /* saturate to 48 bits */
        if (r > (int64_t)0x00007FFFFFFFFFFFLL) r = 0x00007FFFFFFFFFFFLL;
        if (r < -(int64_t)0x0000800000000000LL) r = -(int64_t)0x0000800000000000LL;
    }
    c->mach = (uint32_t)((uint64_t)r >> 32); c->macl = (uint32_t)r;
}
SH4_INLINE void sh4_macw(Sh4Ctx *c, int m, int n) {      /* mac.w @Rm+,@Rn+ */
    int32_t a = (int16_t)RD16(R(n)), b; int64_t acc;
    R(n) += 2; b = (int16_t)RD16(R(m)); R(m) += 2;
    if (c->s) {                            /* 32-bit saturating, MACH bit 0 flags overflow */
        int64_t r = (int64_t)(int32_t)c->macl + (int64_t)a * b;
        if (r > 0x7FFFFFFFLL) { r = 0x7FFFFFFFLL; c->mach |= 1; }
        else if (r < -0x80000000LL) { r = -0x80000000LL; c->mach |= 1; }
        c->macl = (uint32_t)r;
    } else {
        acc = (int64_t)(((uint64_t)c->mach << 32) | c->macl) + (int64_t)a * b;
        c->mach = (uint32_t)((uint64_t)acc >> 32); c->macl = (uint32_t)acc;
    }
}
SH4_INLINE uint32_t sh4_shad(Sh4Ctx *c, uint32_t v, uint32_t s) { (void)c;
    int32_t sh = (int32_t)s;
    if (sh >= 0) return v << (sh & 31);
    if ((sh & 31) == 0) return (uint32_t)((int32_t)v >> 31);
    return (uint32_t)((int32_t)v >> ((~sh & 31) + 1));
}
SH4_INLINE uint32_t sh4_shld(Sh4Ctx *c, uint32_t v, uint32_t s) { (void)c;
    int32_t sh = (int32_t)s;
    if (sh >= 0) return v << (sh & 31);
    if ((sh & 31) == 0) return 0;
    return v >> ((~sh & 31) + 1);
}
SH4_INLINE uint32_t sh4_cmpstr(Sh4Ctx *c, uint32_t a, uint32_t b) { (void)c;
    uint32_t x = a ^ b;
    return !(x & 0xFF000000u) || !(x & 0x00FF0000u) || !(x & 0x0000FF00u) || !(x & 0x000000FFu);
}

/* ---- FPU ------------------------------------------------------------- */
#define FP_PR  (c->fpscr & FPSCR_PR)
#define FP_SZ  (c->fpscr & FPSCR_SZ)

SH4_INLINE double sh4_getdr(Sh4Ctx *c, int n) {          /* DRn = FRn (high word) : FRn+1 */
    uint64_t v = ((uint64_t)FRI(n) << 32) | FRI(n + 1); double d; memcpy(&d, &v, 8); return d;
}
SH4_INLINE void sh4_setdr(Sh4Ctx *c, int n, double d) {
    uint64_t v; memcpy(&v, &d, 8); FRI(n) = (uint32_t)(v >> 32); FRI(n + 1) = (uint32_t)v;
}
SH4_INLINE void sh4_swap_fbanks(Sh4Ctx *c) {
    int i;
    for (i = 0; i < 16; i += 4) {
        __m128 a = _mm_loadu_ps(&c->fr.f[i]), b = _mm_loadu_ps(&c->xf.f[i]);
        _mm_storeu_ps(&c->fr.f[i], b); _mm_storeu_ps(&c->xf.f[i], a);
    }
}
SH4_INLINE void sh4_fadd_s(Sh4Ctx *c, int m, int n) { SS_PUT(FR(n), _mm_add_ss(SS(FR(n)), SS(FR(m)))); }
SH4_INLINE void sh4_fsub_s(Sh4Ctx *c, int m, int n) { SS_PUT(FR(n), _mm_sub_ss(SS(FR(n)), SS(FR(m)))); }
SH4_INLINE void sh4_fmul_s(Sh4Ctx *c, int m, int n) { SS_PUT(FR(n), _mm_mul_ss(SS(FR(n)), SS(FR(m)))); }
SH4_INLINE void sh4_fdiv_s(Sh4Ctx *c, int m, int n) { SS_PUT(FR(n), _mm_div_ss(SS(FR(n)), SS(FR(m)))); }
SH4_INLINE void sh4_fcmpeq_s(Sh4Ctx *c, int m, int n) { T = (uint32_t)_mm_movemask_ps(_mm_cmpeq_ss(SS(FR(n)), SS(FR(m)))) & 1u; }
SH4_INLINE void sh4_fcmpgt_s(Sh4Ctx *c, int m, int n) { T = (uint32_t)_mm_comigt_ss(SS(FR(n)), SS(FR(m))); }
SH4_INLINE void sh4_fneg_s(Sh4Ctx *c, int n)  { FRI(n) ^= 0x80000000u; }
SH4_INLINE void sh4_fabs_s(Sh4Ctx *c, int n)  { FRI(n) &= 0x7FFFFFFFu; }
SH4_INLINE void sh4_fsqrt_s(Sh4Ctx *c, int n) { SS_PUT(FR(n), _mm_sqrt_ss(SS(FR(n)))); }
SH4_INLINE void sh4_float_s(Sh4Ctx *c, int n) { SS_PUT(FR(n), _mm_cvtsi32_ss(_mm_setzero_ps(), (int)c->fpul)); }
SH4_INLINE void sh4_ftrc_s(Sh4Ctx *c, int n) {           /* saturating truncate; the SSE one gives 80000000 for all it can't do */
    uint32_t v = (uint32_t)_mm_cvttss_si32(SS(FR(n)));
    if (v == 0x80000000u && !(FRI(n) >> 31) && FRI(n) <= 0x7F800000u) v = 0x7FFFFFFFu;
    c->fpul = v;
}
SH4_INLINE void sh4_set_fpscr(Sh4Ctx *c, uint32_t v) {
    if ((c->fpscr ^ v) & FPSCR_FR) sh4_swap_fbanks(c);
    c->fpscr = v & 0x003FFFFFu;
}

#define FOP2(name, op) \
SH4_INLINE void name(Sh4Ctx *c, int m, int n) { \
    if (!FP_PR) name##_s(c, m, n); else sh4_setdr(c, n, sh4_getdr(c, n) op sh4_getdr(c, m)); }
FOP2(sh4_fadd, +)
FOP2(sh4_fsub, -)
FOP2(sh4_fmul, *)
FOP2(sh4_fdiv, /)
#undef FOP2
SH4_INLINE void sh4_fcmpeq(Sh4Ctx *c, int m, int n) { if (!FP_PR) sh4_fcmpeq_s(c, m, n); else T = sh4_getdr(c, n) == sh4_getdr(c, m); }
SH4_INLINE void sh4_fcmpgt(Sh4Ctx *c, int m, int n) { if (!FP_PR) sh4_fcmpgt_s(c, m, n); else T = sh4_getdr(c, n) > sh4_getdr(c, m); }
SH4_INLINE void sh4_fmac(Sh4Ctx *c, int m, int n)  { SS_PUT(FR(n), _mm_add_ss(_mm_mul_ss(SS(FR(0)), SS(FR(m))), SS(FR(n)))); }
SH4_INLINE void sh4_fneg(Sh4Ctx *c, int n)  { if (!FP_PR) FRI(n) ^= 0x80000000u; else FRI(n & 14) ^= 0x80000000u; }
SH4_INLINE void sh4_fabs(Sh4Ctx *c, int n)  { if (!FP_PR) FRI(n) &= 0x7FFFFFFFu; else FRI(n & 14) &= 0x7FFFFFFFu; }
SH4_INLINE void sh4_fsqrt(Sh4Ctx *c, int n) { if (!FP_PR) sh4_fsqrt_s(c, n); else sh4_setdr(c, n, sqrt(sh4_getdr(c, n))); }
SH4_INLINE void sh4_fsrra(Sh4Ctx *c, int n) { SS_PUT(FR(n), _mm_div_ss(_mm_set_ss(1.0f), _mm_sqrt_ss(SS(FR(n))))); }
SH4_INLINE void sh4_float(Sh4Ctx *c, int n) {
    if (!FP_PR) sh4_float_s(c, n); else sh4_setdr(c, n, (double)(int32_t)c->fpul);
}
void SH4_CALL sh4_ftrc_double(Sh4Ctx *c, int n);
SH4_INLINE void sh4_ftrc(Sh4Ctx *c, int n) { if (!FP_PR) sh4_ftrc_s(c, n); else sh4_ftrc_double(c, n); }
SH4_INLINE void sh4_fcnvsd(Sh4Ctx *c, int n) { float f; memcpy(&f, &c->fpul, 4); sh4_setdr(c, n, (double)f); }
SH4_INLINE void sh4_fcnvds(Sh4Ctx *c, int n) { float f = (float)sh4_getdr(c, n); memcpy(&c->fpul, &f, 4); }
SH4_INLINE void sh4_fipr(Sh4Ctx *c, int m, int n) {
    __m128 p = _mm_mul_ps(_mm_loadu_ps(&FR(m)), _mm_loadu_ps(&FR(n))), r;
    r = _mm_add_ss(p, _mm_shuffle_ps(p, p, 1));
    r = _mm_add_ss(r, _mm_shuffle_ps(p, p, 2));
    SS_PUT(FR(n + 3), _mm_add_ss(r, _mm_shuffle_ps(p, p, 3)));
}
SH4_INLINE void sh4_ftrv(Sh4Ctx *c, int n) {             /* FVn = XMTRX * FVn (XF column-major) */
    __m128 r = _mm_mul_ps(_mm_loadu_ps(&XF(0)), _mm_load1_ps(&FR(n)));
    r = _mm_add_ps(r, _mm_mul_ps(_mm_loadu_ps(&XF(4)), _mm_load1_ps(&FR(n + 1))));
    r = _mm_add_ps(r, _mm_mul_ps(_mm_loadu_ps(&XF(8)), _mm_load1_ps(&FR(n + 2))));
    _mm_storeu_ps(&FR(n), _mm_add_ps(r, _mm_mul_ps(_mm_loadu_ps(&XF(12)), _mm_load1_ps(&FR(n + 3)))));
}
void sh4_fsca(Sh4Ctx *c, int n);                         /* uses the hardware sine table (runtime) */
int  sh4_tlb_add(uint32_t vaddr, uint32_t paddr, uint32_t size);   /* MMU mapping (store queues) */
void sh4_tlb_remove(int index);                                     /* ... and its removal */

/* FPSCR known at recompile time (tools/recomp/lift.py, fix_fpu): the _s forms above. */
#if defined(SH4_CALLSTACK)
#  define SH4_FPU_FIXED(c) do { if ((c)->fpscr & (FPSCR_PR | FPSCR_SZ)) sh4_bad_fpu(c); } while (0)
#else
#  define SH4_FPU_FIXED(c) ((void)0)
#endif
void sh4_bad_fpu(Sh4Ctx *c);

/* fmov with SZ: in 64-bit mode an odd register number means XDn-1. */
SH4_INLINE uint32_t *sh4_fpair(Sh4Ctx *c, int n) { return (n & 1) ? &c->xf.i[n & 14] : &c->fr.i[n]; }
SH4_INLINE void sh4_fmov_rr(Sh4Ctx *c, int m, int n) {
    if (!FP_SZ) FRI(n) = FRI(m);
    else { uint32_t *s = sh4_fpair(c, m), *d = sh4_fpair(c, n); d[0] = s[0]; d[1] = s[1]; }
}
SH4_INLINE uint32_t sh4_fmov_load(Sh4Ctx *c, int n, uint32_t a) {      /* returns bytes moved */
    if (!FP_SZ) { FRI(n) = RD32(a); return 4; }
    { uint32_t *d = sh4_fpair(c, n); d[0] = RD32(a); d[1] = RD32(a + 4); return 8; }
}
SH4_INLINE uint32_t sh4_fmov_store(Sh4Ctx *c, int m, uint32_t a) {
    if (!FP_SZ) { WR32(a, FRI(m)); return 4; }
    { uint32_t *s = sh4_fpair(c, m); WR32(a, s[0]); WR32(a + 4, s[1]); return 8; }
}
SH4_INLINE uint32_t sh4_fmov_size(Sh4Ctx *c) { return FP_SZ ? 8u : 4u; }
/* 64-bit mode known at recompile time */
SH4_INLINE void sh4_fmov64_rr(Sh4Ctx *c, int m, int n) { uint32_t *s = sh4_fpair(c, m), *d = sh4_fpair(c, n); d[0] = s[0]; d[1] = s[1]; }
SH4_INLINE uint32_t sh4_fmov64_load(Sh4Ctx *c, int n, uint32_t a) { uint32_t *d = sh4_fpair(c, n); d[0] = RD32(a); d[1] = RD32(a + 4); return 8; }
SH4_INLINE uint32_t sh4_fmov64_store(Sh4Ctx *c, int m, uint32_t a) { uint32_t *s = sh4_fpair(c, m); WR32(a, s[0]); WR32(a + 4, s[1]); return 8; }

#endif /* SH4RT_H */
