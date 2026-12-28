/* thread.c - Shinobi's thread switch, natively (README §5.3).
 *
 * The game runs several cooperative guest threads (Shinobi's peripheral server, a
 * CRI server, ...). On the Dreamcast, 8C03AD70 saves every register into the current
 * thread's context block and restores the next one, stack pointer included, then
 * returns into it with rte. Recompiled code lives on the host stack, so here each
 * guest thread gets its own host fiber:
 *
 *   switch(r4 = pointer to the next context-block pointer):
 *     - the running thread's state (the whole Sh4Ctx) is kept with its fiber, and
 *       its context block is marked as "held by a fiber" (word +0, the pointer the
 *       original restore code reads, gets a sentinel);
 *     - Shinobi's switch hook (*8C11179C) is called as the original does, and the
 *       current-thread variable (*8C0F2C58) is set;
 *     - if the next block is held by a fiber, that fiber resumes where it switched
 *       out; otherwise the block was set up by thread creation, so a new fiber
 *       loads the register frame the original restore code would load and calls the
 *       thread's entry (SPC).
 *
 * Context block (GBR of the thread): +0 restore frame, +4 save frame, +8/+12
 * per-thread data copied in on every switch (16 words), +20 r0. Restore frame:
 * 16 floats bank 1, 16 floats bank 0, r0-r7 of the other bank, 1 unused word,
 * r1-r15, SSR, SPC, GBR, MACH, MACL, PR, FPSCR, FPUL.
 */
#include <string.h>
#include "sh4rt.h"
#include "game_addrs.h"
#include "platform.h"

void sh4_report(const char *what, uint32_t a, uint32_t b);

#define CUR_THREAD   GA_CUR_THREAD      /* current thread: pointer to its context-block pointer */
#define SWITCH_HOOK  GA_SWITCH_HOOK
#define SWITCH_ARG   GA_SWITCH_ARG
#define SENTINEL     0xF1BE0000u      /* +0 of a block whose thread is held by a fiber */
#define MAX_THREADS  32

typedef struct {
    uint32_t   block;                 /* guest context block, 0 = free */
    plat_fiber fiber;
    Sh4Ctx     ctx;                   /* registers while switched out */
#if defined(SH4_CALLSTACK)
    uint32_t   cs[SH4_CALLSTACK_MAX];
    int        cs_depth;
#endif
} Thread;

static Thread s_th[MAX_THREADS];

static Thread *find(uint32_t block)
{
    int i;
    for (i = 0; i < MAX_THREADS; i++) if (s_th[i].block == block) return &s_th[i];
    return 0;
}
static Thread *slot_for(uint32_t block)
{
    Thread *t = find(block);
    int i;
    if (t) return t;
    for (i = 0; i < MAX_THREADS; i++) if (!s_th[i].block) { s_th[i].block = block; return &s_th[i]; }
    sh4_report("thread: too many guest threads", block, 0);
    return 0;
}

/* Whether a fiber is some guest thread's (sdk/crt.c asks before deleting a task's). */
int thread_uses_fiber(plat_fiber f)
{
    int i;
    for (i = 0; i < MAX_THREADS; i++) if (s_th[i].block && s_th[i].fiber == f) return 1;
    return 0;
}
int crt_uses_fiber(plat_fiber f);

static void save_running(Thread *t)
{
    t->ctx = g_ctx;
#if defined(SH4_CALLSTACK)
    memcpy(t->cs, g_callstack, sizeof t->cs); t->cs_depth = g_callstack_depth;
#endif
}
static void load_running(Thread *t)
{
    g_ctx = t->ctx;
#if defined(SH4_CALLSTACK)
    memcpy(g_callstack, t->cs, sizeof t->cs); g_callstack_depth = t->cs_depth;
#endif
}

/* A thread that has never run: load the frame the original restore code would. */
static void thread_start(void *arg)
{
    Thread *t = (Thread *)arg;
    Sh4Ctx *c = &g_ctx;
    uint32_t b = t->block, p = RD32(b), i, sr, fpscr;
    Sh4FBank b0, b1;
    for (i = 0; i < 16; i++) b1.i[i] = RD32(p + 4 * i);
    for (i = 0; i < 16; i++) b0.i[i] = RD32(p + 64 + 4 * i);
    p += 128;
    for (i = 0; i < 8; i++) c->rbank[i] = RD32(p + 4 * i);
    p += 36;                                          /* + one unused word */
    for (i = 1; i < 16; i++) c->r[i] = RD32(p + 4 * (i - 1));
    p += 60;
    sr = RD32(p); c->spc = RD32(p + 4); c->gbr = RD32(p + 8);
    c->mach = RD32(p + 12); c->macl = RD32(p + 16); c->pr = RD32(p + 20);
    fpscr = RD32(p + 24); c->fpul = RD32(p + 28);
    c->r[0] = RD32(b + 20);
    c->fpscr = fpscr;
    if (fpscr & 0x00200000u) { c->fr = b1; c->xf = b0; } else { c->fr = b0; c->xf = b1; }
    c->t = sr & 1; c->s = (sr >> 1) & 1; c->q = (sr >> 8) & 1; c->m = (sr >> 9) & 1;
    c->sr_rest = sr & 0x700083F0u;
#if defined(SH4_CALLSTACK)
    g_callstack_depth = 0;
#endif
    sh4_dispatch(c, c->spc);
    sh4_report("thread: guest thread returned (block, entry)", b, t->ctx.spc);
}

/* Switch from the running thread (its state is *c) to the thread whose context-block
 * pointer is at arg. Returns when some thread switches back to this one. */
static void thread_switch(Sh4Ctx *c, uint32_t arg)
{
    uint32_t cur = RD32(CUR_THREAD), old_block = cur ? RD32(cur) : 0;
    uint32_t next_block, hook, i;
    Thread *me, *next;

    WR32(SWITCH_ARG, arg);
    me = slot_for(old_block);                         /* block 0: the main thread before any switch */
    if (!me) return;
    if (!me->fiber) me->fiber = plat_fiber_self();
    if (old_block) WR32(old_block, SENTINEL | (uint32_t)(me - s_th));

    hook = RD32(SWITCH_HOOK);
    if (hook) {
        Sh4Ctx save = *c;
        c->r[4] = cur; c->r[5] = arg;
        sh4_dispatch(c, hook);
        *c = save;
    }
    WR32(CUR_THREAD, arg);
    next_block = RD32(arg);
    for (i = 0; i < 16; i++)                          /* per-thread data in */
        WR32(RD32(next_block + 8) + 4 * i, RD32(RD32(next_block + 12) + 4 * i));

#if !defined(_XBOX) && defined(SH4_CALLSTACK)
    { extern int g_trace_threads; if (g_trace_threads) { void thread_trace(uint32_t, uint32_t, uint32_t); thread_trace(old_block, next_block, c->pr); } }
#endif
    save_running(me);
    if (next_block == old_block) { load_running(me); return; }
    next = find(next_block);
    if (!next || RD32(next_block) != (SENTINEL | (uint32_t)(next - s_th))) {
        next = slot_for(next_block);                  /* new, or set up again by thread creation */
        if (!next) return;
        {
            plat_fiber old = next->fiber;
            next->fiber = plat_fiber_create(thread_start, next);
            if (old && old != plat_fiber_self() && !thread_uses_fiber(old) && !crt_uses_fiber(old)) plat_fiber_delete(old);
        }
    }
    plat_fiber_switch(next->fiber);
    load_running(me);                                 /* switched back to: carry on after the call */
}

/* 8C03AD70: switch now (r4 = pointer to the next context-block pointer). */
void n_sy_thread_switch(Sh4Ctx *c)
{
    thread_switch(c, R(4));
}

/* 8C03AF70: switch requested from an interrupt handler. The original patches the
 * interrupt's return address so the switch happens at rte, with the interrupted
 * state as the thread switched out. Here the request waits until sh4_irq_poll has
 * restored the interrupted state (thread_irq_exit); outside an interrupt it is done
 * at once. */
static uint32_t s_irq_switch;
void n_sy_thread_switch_irq(Sh4Ctx *c)
{
    WR32(SWITCH_ARG, R(4));
    if (sh4_in_irq()) s_irq_switch = R(4);
    else thread_switch(c, R(4));
}
static void thread_irq_exit(Sh4Ctx *c)
{
    uint32_t arg = s_irq_switch;
    if (!arg) return;
    s_irq_switch = 0;
    thread_switch(c, arg);
}
void thread_init(void) { sh4_set_irq_exit_hook(thread_irq_exit); }

#if !defined(_XBOX)
#include <stdio.h>
int g_trace_threads;
void thread_trace(uint32_t from, uint32_t to, uint32_t pr)
{
    static int n;
    if ((from != to || n < 3) && n++ < 60) fprintf(stderr, "   switch %08X -> %08X (pr %08X)\n", (unsigned)from, (unsigned)to, (unsigned)pr);
}
/* Test host: where every guest thread is. */
void thread_debug_print(void)
{
    int i, k;
    for (i = 0; i < MAX_THREADS; i++) {
        if (!s_th[i].block && !s_th[i].fiber) continue;
        fprintf(stderr, "   thread %d block %08X%s pr %08X r15 %08X", i, (unsigned)s_th[i].block,
                s_th[i].fiber == plat_fiber_self() ? " (running)" : "", (unsigned)s_th[i].ctx.pr, (unsigned)s_th[i].ctx.r[15]);
#if defined(SH4_CALLSTACK)
        fprintf(stderr, " calls:");
        for (k = s_th[i].cs_depth > 10 ? s_th[i].cs_depth - 10 : 0; k < s_th[i].cs_depth && k < SH4_CALLSTACK_MAX; k++)
            fprintf(stderr, " %08X", (unsigned)s_th[i].cs[k]);
#else
        (void)k;
#endif
        fprintf(stderr, "\n");
    }
}
#endif
