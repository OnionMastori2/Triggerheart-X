/* crt.c - native versions of the compiler's run-time helpers in 1ST_READ.BIN.
 *
 * 8C05B844 / 8C05B850: small block copy (Hitachi "__movstr" style). r0 = byte count
 * (a multiple of 4), r2 = source, r1 = destination. The original jumps into an
 * unrolled chain of loads and stores through a table at 8C085C54; the two entry
 * points differ only in which register the first load goes to (for odd and even word
 * counts). r3 is preserved; r0 is left clobbered, as callers expect.
 */
#include <stdint.h>
#include "sh4rt.h"
#include "game_addrs.h"
#include "platform.h"

static void block_copy(Sh4Ctx *c)
{
    uint32_t n = R(0), s = R(2), d = R(1), i;
    for (i = 0; i + 4 <= n; i += 4) WR32(d + i, RD32(s + i));
    R(0) = n >= 4 ? RD32(s + n - 4) : 0;
}

void n_crt_movstr(Sh4Ctx *c)     { block_copy(c); }
void n_crt_movstr_odd(Sh4Ctx *c) { block_copy(c); }

/* setjmp / longjmp (see sh4rt.h). The game also uses them as coroutines for its
 * tasks: a task setjmps its own buffer and longjmps into another task's, and a new
 * task's buffer is filled in by hand (stack, entry) without a setjmp. So a longjmp
 * either jumps on the same host stack, resumes the fiber that took the setjmp, or
 * starts a new fiber for a buffer that was never setjmp'd.
 *
 * Guest jmp_buf Guest jmp_buf layout, as 8C05B4B0 writes it:
 *   +0 r15  +4 r14  +8 pr  +12..+48 r13..r4  +52 r3 +56 r2 +60 r1 +64 r0
 *   +68 mach +72 macl +76 gbr  +80..+140 fr0..fr15  +144 fpul  +148 fpscr
 * The longjmp value goes through the global 8C17C114, as in the original. */
#define MAX_JMP     32
#define LONGJMP_VAL GA_LONGJMP_VAL
void sh4_report(const char *what, uint32_t a, uint32_t b);

/* sp / pr: what the guest setjmp stored in the buffer. A buffer that no longer holds
 * them was filled in by hand for a new task (the Snack Hunter exit re-creates the
 * backup library's per-drive tasks in the same buffers): its longjmp starts a new
 * fiber rather than resuming the old task's. */
static struct { uint32_t buf, sp, pr; jmp_buf jb; int depth; plat_fiber fiber; } s_jmp[MAX_JMP];
static uint32_t s_resume_buf;                /* buffer a resumed fiber is to land at */

jmp_buf *sh4_jmp_slot(Sh4Ctx *c, uint32_t guest_buf)
{
    int i, free_i = -1;
    (void)c;
    for (i = 0; i < MAX_JMP; i++) {
        if (s_jmp[i].buf == guest_buf) { free_i = i; break; }
        if (!s_jmp[i].buf && free_i < 0) free_i = i;
    }
    if (free_i < 0) { sh4_report("setjmp: too many jmp_bufs", guest_buf, 0); free_i = 0; }
    s_jmp[free_i].buf = guest_buf;
    s_jmp[free_i].sp = RD32(guest_buf);
    s_jmp[free_i].pr = RD32(guest_buf + 8);
    s_jmp[free_i].fiber = plat_fiber_self();
#if defined(SH4_CALLSTACK)
    s_jmp[free_i].depth = g_callstack_depth;
#endif
    return &s_jmp[free_i].jb;
}

void sh4_jmp_landed(Sh4Ctx *c, uint32_t b)
{
    uint32_t i, v = RD32(LONGJMP_VAL);
    for (i = 0; i < 16; i++) c->fr.i[i] = RD32(b + 80 + 4 * i);
    c->fpul = RD32(b + 144);
    c->fpscr = RD32(b + 148);
    c->gbr = RD32(b + 76); c->macl = RD32(b + 72); c->mach = RD32(b + 68);
    c->r[1] = RD32(b + 60); c->r[2] = RD32(b + 56); c->r[3] = RD32(b + 52);
    for (i = 5; i <= 13; i++) c->r[i] = RD32(b + 44 - 4 * (i - 5));
    c->r[14] = RD32(b + 4); c->r[4] = RD32(b + 48); c->r[15] = RD32(b);
    c->pr = RD32(b + 8);
    c->r[0] = v ? v : 1;
#if defined(SH4_CALLSTACK)
    for (i = 0; i < MAX_JMP; i++) if (s_jmp[i].buf == b) { g_callstack_depth = s_jmp[i].depth; break; }
#endif
}

/* Whether a fiber is still recorded for some jmp_buf (sdk/thread.c asks too). */
int crt_uses_fiber(plat_fiber f)
{
    int i;
    for (i = 0; i < MAX_JMP; i++) if (s_jmp[i].buf && s_jmp[i].fiber == f) return 1;
    return 0;
}
int thread_uses_fiber(plat_fiber f);

static int jmp_find(uint32_t b)
{
    int i;
    for (i = 0; i < MAX_JMP; i++) if (s_jmp[i].buf == b) return i;
    return -1;
}

/* A task whose buffer was never setjmp'd: start it on a fiber of its own. */
static void task_start(void *arg)
{
    uint32_t b = (uint32_t)(uintptr_t)arg;
    sh4_jmp_landed(&g_ctx, b);
#if defined(SH4_CALLSTACK)
    g_callstack_depth = 0;
#endif
    sh4_dispatch(&g_ctx, g_ctx.pr);
    sh4_report("task: entry returned (jmp_buf)", b, 0);
}

/* 8C05B29C longjmp(r4 = jmp_buf, r5 = value) */
void n_crt_longjmp(Sh4Ctx *c)
{
    uint32_t b = R(4);
    int i = jmp_find(b);
    plat_fiber self = plat_fiber_self();
    WR32(LONGJMP_VAL, R(5));
    if (i >= 0 && (RD32(b) != s_jmp[i].sp || RD32(b + 8) != s_jmp[i].pr)) {
        plat_fiber old = s_jmp[i].fiber;
        s_jmp[i].buf = 0;                             /* set up again by hand: a new task */
        i = -1;
        if (old != self && !crt_uses_fiber(old) && !thread_uses_fiber(old)) plat_fiber_delete(old);   /* the old task's */
    }
    if (i >= 0 && s_jmp[i].fiber == self) longjmp(s_jmp[i].jb, 1);
    s_resume_buf = b;
    if (i >= 0) plat_fiber_switch(s_jmp[i].fiber);
    else plat_fiber_switch(plat_fiber_create(task_start, (void *)(uintptr_t)b));
    /* Resumed by a longjmp to a buffer this fiber setjmp'd. */
    i = jmp_find(s_resume_buf);
    if (i >= 0 && s_jmp[i].fiber == plat_fiber_self()) longjmp(s_jmp[i].jb, 1);
    sh4_report("longjmp: resumed without a matching setjmp", s_resume_buf, 0);
}
