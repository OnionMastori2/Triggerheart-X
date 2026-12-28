/* sh4rt.c - runtime support for the recompiled SH-4 code (README §5.3).
 *
 * Guest RAM, function dispatch, the slow memory path (hardware registers,
 * store queues), FSCA, traps. Platform specifics (D3D, sound, pads, files)
 * live in the native SDK layer, not here.
 */
#include "sh4rt.h"
#include "../sdk/game_addrs.h"
#include <stdlib.h>
#if !defined(_XBOX)
#include <stdio.h>        /* test host only: RXDK's CRT lacks the modern stdio entry points */
#endif

Sh4Ctx   g_ctx;
uint8_t *g_ram;
#if defined(_M_IX86) || defined(__i386__)
uintptr_t g_ram_p1;
#endif
#if defined(SH4_CALLSTACK)
uint32_t g_callstack[SH4_CALLSTACK_MAX];
int      g_callstack_depth;
int      g_trace_depth;
uint32_t g_trace_ret;
static void (*s_ret_hook)(Sh4Ctx *c);
void sh4_set_ret_hook(void (*hook)(Sh4Ctx *c)) { s_ret_hook = hook; }
void sh4_trace_ret(Sh4Ctx *c) { if (s_ret_hook) s_ret_hook(c); }
static void (*s_trace_hook)(uint32_t addr, int depth);
void sh4_set_trace_hook(void (*hook)(uint32_t, int)) { s_trace_hook = hook; }
void sh4_trace_call(uint32_t addr, int depth) { if (s_trace_hook) s_trace_hook(addr, depth); }
#endif

typedef struct { uint32_t addr; Sh4Fn fn; } Sh4FnEntry;
extern const unsigned   g_functab_count;
extern const Sh4FnEntry g_functab[];

/* Native replacements (SDK layer, syscalls) are looked up before the
 * recompiled table, so a library function can be swapped out by address. */
#define MAX_NATIVE 1024
static struct { uint32_t addr; Sh4Fn fn; } s_native[MAX_NATIVE];
static unsigned s_native_count;

/* sh4_lookup's answers are kept: indirect calls go to the same few places thousands of
 * times a frame. */
#define LOOKUPS 1024
static struct { uint32_t addr; Sh4Fn fn; } s_lookup[LOOKUPS];

void sh4_register_native(uint32_t addr, Sh4Fn fn)
{
    unsigned i;
    memset(s_lookup, 0, sizeof s_lookup);
    for (i = 0; i < s_native_count; i++)
        if (s_native[i].addr == addr) { s_native[i].fn = fn; return; }
    if (s_native_count < MAX_NATIVE) { s_native[s_native_count].addr = addr; s_native[s_native_count].fn = fn; s_native_count++; }
}

static void (*s_fault_hook)(const char *what, uint32_t a, uint32_t b);
void sh4_set_fault_hook(void (*hook)(const char *, uint32_t, uint32_t)) { s_fault_hook = hook; }

static void fault(const char *what, uint32_t a, uint32_t b)
{
    if (s_fault_hook) s_fault_hook(what, a, b);
#if defined(_XBOX)
    for (;;) {}                          /* the platform hook reports; stop here */
#else
    fprintf(stderr, "sh4rt: %s %08X %08X (pc-ish %08X)\n", what, (unsigned)a, (unsigned)b, (unsigned)g_ctx.pr);
    abort();
#endif
}

/* For the native layer: stop with a message (same path as a fault). */
void sh4_report(const char *what, uint32_t a, uint32_t b) { fault(what, a, b); }

static Sh4Fn lookup(uint32_t addr)
{
    unsigned lo = 0, hi = g_functab_count, i;
    addr = (addr & 0x1FFFFFFFu) | 0x80000000u;      /* P1/P2 aliases of the same code */
    if ((addr & 0x1C000000u) == 0x0C000000u) {}       /* (RAM; P1 form used in the table) */
    for (i = 0; i < s_native_count; i++)
        if (s_native[i].addr == addr) return s_native[i].fn;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (g_functab[mid].addr < addr) lo = mid + 1; else hi = mid;
    }
    if (lo < g_functab_count && g_functab[lo].addr == addr) return g_functab[lo].fn;
    return 0;
}

Sh4Fn sh4_lookup(uint32_t addr)
{
    unsigned h = ((addr >> 1) ^ (addr >> 11)) & (LOOKUPS - 1);
    if (s_lookup[h].addr != addr || !s_lookup[h].fn) { Sh4Fn fn = lookup(addr); if (!fn) return 0; s_lookup[h].fn = 0; s_lookup[h].addr = addr; s_lookup[h].fn = fn; }
    return s_lookup[h].fn;
}

void SH4_CALL sh4_dispatch(Sh4Ctx *c, uint32_t addr)
{
    Sh4Fn fn = sh4_lookup(addr);
    if (!fn) fault("dispatch miss", addr, 0);
    fn(c);
}

void sh4_bad_jump(Sh4Ctx *c, uint32_t from, uint32_t to) { (void)c; fault("bad jump", from, to); }
void sh4_trapa(Sh4Ctx *c, uint32_t imm)                  { (void)c; fault("trapa", imm, 0); }
void sh4_sleep(Sh4Ctx *c)                                { (void)c; /* the frame loop is driven natively */ }

/* ---- store queues: two 32-byte buffers at E0000000/E0000020 --------------- */
static uint32_t s_sq[2][8];
static uint32_t s_qacr[2];

void sh4_set_qacr(int i, uint32_t v) { s_qacr[i & 1] = v; }

/* ---- VRAM and the TA input --------------------------------------------------
 * VRAM is plain 8 MB storage (textures, frame buffers). It has two views:
 *   64-bit area 04000000-047FFFFF: linear (the layout textures use)
 *   32-bit area 05000000-057FFFFF: the two 4 MB banks interleaved every 4 bytes
 * Polygon data sent to the TA FIFO (10000000-107FFFFF) goes to a native hook (the
 * TA parser in sdk/ta.c), 32 bytes at a time. The TA texture path (11000000-11FFFFFF)
 * writes VRAM directly. Nothing here renders anything. */
uint8_t *g_vram;
static void (*s_ta_hook)(const uint32_t *blk);
void sh4_set_ta_hook(void (*hook)(const uint32_t *blk)) { s_ta_hook = hook; }

static uint32_t vram_off(uint32_t a, int *ok)
{
    uint32_t p = a & 0x1FFFFFFFu, o;
    *ok = 0;
    if (a >= 0xE0000000u) return 0;
    if (p >= 0x06000000u && p < 0x08000000u) p -= 0x02000000u;                          /* area 1 mirrors 04/05 */
    if (p >= 0x04000000u && p < 0x05000000u) { *ok = 1; return p & 0x7FFFFFu; }          /* 64-bit (and its mirror) */
    if (p >= 0x05000000u && p < 0x06000000u) {                                          /* 32-bit, interleaved */
        o = p & 0x7FFFFFu;
        *ok = 1;
        return ((o & 0x3FFFFCu) << 1) | ((o & 0x400000u) >> 20) | (o & 3u);
    }
    if (p >= 0x11000000u && p < 0x12000000u) { *ok = 1; return p & 0x7FFFFFu; }        /* TA texture path */
    return 0;
}
static int is_ta_poly(uint32_t a) { uint32_t p = a & 0x1FFFFFFFu; return a < 0xE0000000u && p >= 0x10000000u && p < 0x10800000u; }

/* single writes to the TA FIFO are gathered into 32-byte blocks */
static uint32_t s_ta_buf[8];
static int s_ta_fill;
static void ta_word(uint32_t v)
{
    s_ta_buf[s_ta_fill++] = v;
    if (s_ta_fill == 8) { s_ta_fill = 0; if (s_ta_hook) s_ta_hook(s_ta_buf); }
}

/* ---- MMU mappings for store queues --------------------------------------
 * The game turns on the MMU (MMUCR.AT) and maps the store-queue area onto main
 * RAM and the TA FIFO in 1 MB pages. With AT set, a store-queue flush takes its
 * target from these mappings instead of QACR. Only the mappings are kept; no
 * other address translation happens (game code uses untranslated P1 addresses). */
#define TLB_MAX 64
static struct { uint32_t vaddr, paddr, size; } s_tlb[TLB_MAX];
static int s_tlb_count;

int sh4_tlb_add(uint32_t vaddr, uint32_t paddr, uint32_t size)
{
    int i;
    for (i = 0; i < s_tlb_count && s_tlb[i].size; i++) {}   /* reuse a removed entry */
    if (i >= TLB_MAX) return -1;
    s_tlb[i].vaddr = vaddr & ~(size - 1);
    s_tlb[i].paddr = paddr & ~(size - 1);
    s_tlb[i].size = size;
    if (i == s_tlb_count) s_tlb_count++;
    return i;
}
/* Remove the mapping sh4_tlb_add returned this index for (size 0 = unused). */
void sh4_tlb_remove(int index)
{
    if (index >= 0 && index < s_tlb_count) s_tlb[index].size = 0;
}

static int s_mmu_on;                    /* MMUCR.AT (kept by p4_write) */
static int mmu_on(void) { return s_mmu_on; }

void sh4_vram_written(uint32_t off, uint32_t len);
void sh4_pref_sq(uint32_t a)
{
    int q = (a >> 5) & 1, i;
    uint32_t dst, t0;
    if (mmu_on()) {
        static int last;                                  /* the mapping used last: nearly always the one again */
        uint32_t v = a & 0xFFFFFFE0u;
        if (last >= s_tlb_count || v - s_tlb[last].vaddr >= s_tlb[last].size) {
            for (i = 0; i < s_tlb_count; i++)
                if (v - s_tlb[i].vaddr < s_tlb[i].size) break;
            if (i == s_tlb_count) {
#ifndef _XBOX
                for (i = 0; i < s_tlb_count; i++)
                    fprintf(stderr, "   tlb %d: %08X -> %08X size %X\n", i, (unsigned)s_tlb[i].vaddr, (unsigned)s_tlb[i].paddr, (unsigned)s_tlb[i].size);
#endif
                fault("store queue: no MMU mapping", a, 0); return;
            }
            last = i;
        }
        dst = s_tlb[last].paddr + (v - s_tlb[last].vaddr);
    } else {
        dst = (a & 0x03FFFFE0u) | ((s_qacr[q] & 0x1Cu) << 24);
    }
    t0 = 0xA0000000u | (dst & 0x1FFFFFFFu);
    if (is_ta_poly(t0)) {                                 /* polygon data: whole block to the TA parser */
        if (s_ta_hook) s_ta_hook(s_sq[q]);
        return;
    }
    if (SH4_IS_RAM(t0)) { memcpy(SH4_RAMP(t0), s_sq[q], 32); return; }      /* 32 bytes, aligned: never past the end */
    {   /* a texture going to VRAM */
        uint32_t p = t0 & 0x1FFFFFFFu, o = p & 0x7FFFE0u;
        if ((p >= 0x04000000u && p < 0x05000000u) || (p >= 0x11000000u && p < 0x12000000u)) {
            memcpy(g_vram + o, s_sq[q], 32); sh4_vram_written(o, 32); return;
        }
    }
    for (i = 0; i < 8; i++) sh4_slow_w32(t0 + (uint32_t)i * 4u, s_sq[q][i]);
}

uint32_t sh4_sq_target(uint32_t a, uint32_t size)
{
    int i;
    if ((a & 0xFC000000u) != 0xE0000000u) return 0;
    if (!mmu_on()) return size <= 32u ? 0xA0000000u | (((a & 0x03FFFFE0u) | ((s_qacr[(a >> 5) & 1] & 0x1Cu) << 24)) & 0x1FFFFFFFu) | (a & 31u) : 0;
    for (i = 0; i < s_tlb_count; i++)
        if (a - s_tlb[i].vaddr < s_tlb[i].size)
            return a - s_tlb[i].vaddr + size <= s_tlb[i].size ? 0xA0000000u | ((s_tlb[i].paddr + (a - s_tlb[i].vaddr)) & 0x1FFFFFFFu) : 0;
    return 0;
}
int sh4_sq_is_ta(uint32_t a) { uint32_t t = sh4_sq_target(a, 32); return t && is_ta_poly(t); }

/* ---- YUV converter (TA path 10800000-10FFFFFF) ------------------------------
 * Sofdec movies send decoded frames here as macroblocks: YUV420 = 384 bytes (U 8x8,
 * V 8x8, then Y as four 8x8 blocks: top-left, top-right, bottom-left, bottom-right),
 * YUV422 = 512 (U 8x16, V 8x16, Y). Each becomes 16x16 pixels of a YUV422 texture
 * (bytes U Y0 V Y1 per pixel pair) written linearly from TA_YUV_TEX_BASE (148); the
 * frame size comes from TA_YUV_TEX_CTRL (14C: bits 0-5 width / 16 - 1, 8-13 height /
 * 16 - 1, 24 = 422 input). TA_YUV_TEX_CNT (150) counts blocks; after the last one Holly
 * raises "YUV end" (SB_ISTNRM bit 6). As Flycast does. */
static uint8_t  s_yuv_buf[512];
static uint32_t s_yuv_fill, s_yuv_dest, s_yuv_x, s_yuv_y, s_yuv_w, s_yuv_h, s_yuv_blocks;
static void yuv_init(void)
{
    uint32_t ctrl = g_pvrregs[0x14Cu / 4u];
    s_yuv_fill = 0; s_yuv_x = s_yuv_y = 0;
    s_yuv_dest = g_pvrregs[0x148u / 4u] & 0x7FFFFFu;
    g_pvrregs[0x150u / 4u] = 0;
    s_yuv_w = ((ctrl & 0x3Fu) + 1u) * 16u;
    s_yuv_h = (((ctrl >> 8) & 0x3Fu) + 1u) * 16u;
    s_yuv_blocks = (s_yuv_w / 16u) * (s_yuv_h / 16u);
}
static void yuv_block(void)
{
    int is422 = (g_pvrregs[0x14Cu / 4u] >> 24) & 1, x, y;
    const uint8_t *u = s_yuv_buf, *v = s_yuv_buf + (is422 ? 128 : 64), *yy = s_yuv_buf + (is422 ? 256 : 128);
    for (y = 0; y < 16; y++) {
        uint32_t row = s_yuv_dest + (uint32_t)y * s_yuv_w * 2u;
        int cy = is422 ? y : y >> 1;                      /* chroma row */
        for (x = 0; x < 16; x += 2) {
            int blk = (y >= 8 ? 2 : 0) + (x >= 8 ? 1 : 0);
            const uint8_t *py = yy + blk * 64 + (y & 7) * 8 + (x & 7);
            uint8_t *o = g_vram + ((row + (uint32_t)x * 2u) & 0x7FFFFFu);
            o[0] = u[cy * 8 + (x >> 1)]; o[1] = py[0];
            o[2] = v[cy * 8 + (x >> 1)]; o[3] = py[1];
        }
    }
    sh4_vram_written(s_yuv_dest, (s_yuv_w * 2u) * 16u);
    g_pvrregs[0x150u / 4u]++;
    s_yuv_dest += 32u;
    s_yuv_x += 16u;
    if (s_yuv_x >= s_yuv_w) {
        s_yuv_dest += 15u * s_yuv_w * 2u;
        s_yuv_x = 0;
        s_yuv_y += 16u;
        if (s_yuv_y >= s_yuv_h) s_yuv_y = 0;
    }
    if (g_pvrregs[0x150u / 4u] >= s_yuv_blocks) {
        yuv_init();
        sh4_holly_event(6);
    }
}
static void yuv_write(uint32_t v, int size)
{
    int is422 = (g_pvrregs[0x14Cu / 4u] >> 24) & 1, k;
    uint32_t need = is422 ? 512u : 384u;
    if (!s_yuv_blocks) yuv_init();
    for (k = 0; k < size; k++) {
        s_yuv_buf[s_yuv_fill++] = (uint8_t)(v >> (8 * k));
        if (s_yuv_fill >= need) { s_yuv_fill = 0; yuv_block(); }
    }
}
static int is_yuv(uint32_t a) { uint32_t p = a & 0x1FFFFFFFu; return a < 0xE0000000u && p >= 0x10800000u && p < 0x11000000u; }

/* ---- slow memory path ----------------------------------------------------- */
/* Hardware the game touches directly (store queues, PVR/TA, AICA, Maple ...) is
 * meant to be reached only through native SDK functions. Until those exist, the
 * hooks below let the platform layer catch accesses; the default is to fault so
 * every direct hardware access is found. */
typedef uint32_t (*Sh4ReadHook)(uint32_t a, int size);
typedef void     (*Sh4WriteHook)(uint32_t a, uint32_t v, int size);
static Sh4ReadHook  s_rhook;
static Sh4WriteHook s_whook;
void sh4_set_mmio_hooks(Sh4ReadHook r, Sh4WriteHook w) { s_rhook = r; s_whook = w; }

/* ---- SH-4 on-chip control registers (P4, FF000000-FFFFFFFF) ----------------
 * These belong to the CPU itself (cache control, store-queue setup, timers,
 * interrupt controller), not to Dreamcast hardware. They are kept as a small
 * register file so startup code runs; behaviour that matters (timers,
 * interrupts) is provided natively by the Shinobi layer. */
#define P4_SLOTS 256
static struct { uint32_t addr, val; int used; } s_p4[P4_SLOTS];
static uint32_t *p4_slot(uint32_t a)
{
    unsigned h = ((a >> 2) ^ (a >> 13)) & (P4_SLOTS - 1), k;
    for (k = 0; k < P4_SLOTS; k++, h = (h + 1) & (P4_SLOTS - 1)) {
        if (s_p4[h].used && s_p4[h].addr == a) return &s_p4[h].val;
        if (!s_p4[h].used) { s_p4[h].used = 1; s_p4[h].addr = a; s_p4[h].val = 0; return &s_p4[h].val; }
    }
    fault("P4 register file full", a, 0);
    return 0;
}

/* ---- TMU (timer unit) ------------------------------------------------------
 * Three down-counters at Pφ (50 MHz) / 4, 16, 64, 256 or 1024, from the platform's
 * clock. TCNT is worked out when read; on underflow it reloads from TCOR, sets
 * TCR.UNF and, with TCR.UNIE, requests the TMU interrupt (INTEVT 400/420/440,
 * priority from IPRA). TOCR FFD80000, TSTR FFD80004, then per channel n (0x0C each)
 * TCOR FFD80008, TCNT FFD8000C, TCR FFD80010. */
#define TMU_TSTR 0xFFD80004u
#define TMU_REG(ch, r) (0xFFD80008u + 12u * (uint32_t)(ch) + 4u * (uint32_t)(r))   /* r: 0 TCOR, 1 TCNT, 2 TCR */
static unsigned long long (*s_clock_us)(void);
static struct { unsigned long long base; uint32_t cnt; int running; } s_tmu[3];
int g_tmu_armed;
void sh4_set_clock(unsigned long long (*us)(void)) { s_clock_us = us; }

unsigned long long sh4_clock_us(void) { return s_clock_us ? s_clock_us() : 0; }
static unsigned long long cycles_now(void) { return sh4_clock_us() * 50ull; }
static uint32_t tmu_div(int ch)
{
    static const uint32_t d[8] = { 4, 16, 64, 256, 1024, 1024, 1024, 1024 };
    return d[*p4_slot(TMU_REG(ch, 2)) & 7];
}
static void tmu_update(int ch)
{
    unsigned long long now = cycles_now(), ticks;
    uint32_t div = tmu_div(ch);
    if (!s_tmu[ch].running) { s_tmu[ch].base = now; return; }
    ticks = (now - s_tmu[ch].base) / div;
    if (!ticks) return;
    s_tmu[ch].base += ticks * div;
    if (ticks <= s_tmu[ch].cnt) { s_tmu[ch].cnt -= (uint32_t)ticks; return; }
    {
        unsigned long long k = ticks - s_tmu[ch].cnt - 1, period = (unsigned long long)*p4_slot(TMU_REG(ch, 0)) + 1;
        s_tmu[ch].cnt = (uint32_t)(*p4_slot(TMU_REG(ch, 0)) - (uint32_t)(k % period));
        *p4_slot(TMU_REG(ch, 2)) |= 0x100u;        /* UNF */
        if (*p4_slot(TMU_REG(ch, 2)) & 0x20u) { g_irq_check = 1; g_ctx.poll = 0; }
    }
}
static void tmu_armed_update(void)
{
    int ch;
    g_tmu_armed = 0;
    for (ch = 0; ch < 3; ch++)
        if (s_tmu[ch].running && (*p4_slot(TMU_REG(ch, 2)) & 0x20u)) g_tmu_armed = 1;
}
static int tmu_read(uint32_t a, uint32_t *out)
{
    int ch;
    for (ch = 0; ch < 3; ch++)
        if (a == TMU_REG(ch, 1)) { tmu_update(ch); *out = s_tmu[ch].cnt; return 1; }
    if (a >= TMU_REG(0, 0) && a <= TMU_REG(2, 2)) {
        for (ch = 0; ch < 3; ch++) if (a == TMU_REG(ch, 2)) tmu_update(ch);   /* UNF up to date */
    }
    return 0;
}
static int tmu_write(uint32_t a, uint32_t v)
{
    int ch;
    if (a == TMU_TSTR) {
        for (ch = 0; ch < 3; ch++) {
            tmu_update(ch);
            s_tmu[ch].running = (v >> ch) & 1;
            s_tmu[ch].base = cycles_now();
        }
        *p4_slot(a) = v;
        tmu_armed_update();
        return 1;
    }
    for (ch = 0; ch < 3; ch++) {
        if (a == TMU_REG(ch, 1)) { s_tmu[ch].cnt = v; s_tmu[ch].base = cycles_now(); *p4_slot(a) = v; return 1; }
        if (a == TMU_REG(ch, 2)) {
            tmu_update(ch);
            *p4_slot(a) = v;
            s_tmu[ch].base = cycles_now();
            tmu_armed_update();
            return 1;
        }
    }
    return 0;
}
/* Highest-priority TMU interrupt waiting: its level (0 = none) and INTEVT. */
static int tmu_pending(uint32_t *evt)
{
    int ch, best = 0;
    uint32_t ipra = *p4_slot(0xFFD00004u);
    for (ch = 0; ch < 3; ch++) {
        uint32_t tcr;
        if (g_tmu_armed) tmu_update(ch);
        tcr = *p4_slot(TMU_REG(ch, 2));
        if ((tcr & 0x120u) == 0x120u) {
            int lvl = (int)((ipra >> (12 - 4 * ch)) & 15u);
            if (lvl > best) { best = lvl; *evt = 0x400u + 0x20u * (uint32_t)ch; }
        }
    }
    return best;
}

static int p4_read(uint32_t a, uint32_t *out)
{
    if (a < 0xFF000000u) return 0;
    if (tmu_read(a & ~3u, out)) return 1;
    *out = *p4_slot(a & ~3u);
    return 1;
}
static int p4_write(uint32_t a, uint32_t v)
{
    if (a < 0xFF000000u) return 0;
    if (tmu_write(a & ~3u, v)) return 1;
    if (a == 0xFF000038u) sh4_set_qacr(0, v);
    if (a == 0xFF00003Cu) sh4_set_qacr(1, v);
    if ((a & ~3u) == 0xFF000010u) s_mmu_on = (int)(v & 1u);      /* MMUCR.AT */
    *p4_slot(a & ~3u) = v;
    return 1;
}

/* ---- sound RAM and inert bus-control registers --------------------------
 * Sound RAM (2 MB, physical 00800000-009FFFFF) is plain storage: the native sound
 * layer reads samples from it, recompiled code may write it. No AICA behaviour.
 * Holly's bus-control blocks (A05F6800-A05F7FFF: system bus, G1, G2, PVR DMA set-up)
 * are an inert store: writes are kept and read back, nothing happens. Functions that
 * act on that hardware (start a DMA, wait for a FIFO) are replaced natively. PowerVR
 * core registers (A05F8000+), AICA registers and Maple still fault. */
uint8_t *g_aram;                                        /* 2 MB sound RAM */
static uint32_t s_busregs[(0x7FFF - 0x6800 + 1) / 4];
static unsigned long s_bus_writes;

/* PowerVR core registers (A05F8000-A05F9FFF, incl. fog table and palette RAM): an
 * inert store as well. KAMUI2's own set-up writes them; the native renderer reads
 * the palette from here. What acts on them (start render, waits) is native. */
uint32_t g_pvrregs[0x2000 / 4];
static int is_pvrreg(uint32_t a) { uint32_t p = a & 0x1FFFFFFFu; return p >= 0x005F8000u && p <= 0x005F9FFFu && a < 0xE0000000u; }

/* AICA registers (00700000-00710FFF: channels, common, DSP, ARM reset, RTC): an inert
 * store for now. Sound is native (README §5.4); this only lets the driver's set-up
 * code run until its functions are replaced. */
uint8_t g_aicaregs[0x11000];
static int is_aicareg(uint32_t a) { uint32_t p = a & 0x1FFFFFFFu; return p >= 0x00700000u && p < 0x00711000u && a < 0xE0000000u; }

static int is_aram(uint32_t a)    { uint32_t p = a & 0x1FFFFFFFu; return p >= 0x00800000u && p < 0x00A00000u && a < 0xE0000000u; }
static int is_busreg(uint32_t a)  { uint32_t p = a & 0x1FFFFFFFu; return p >= 0x005F6800u && p <= 0x005F7FFFu && a < 0xE0000000u; }

/* G2 DMA (A05F7800 + 32*ch: STAG, STAR, LEN, DIR, TSEL, EN, ST, SUSP). Used to move
 * data between main RAM and sound RAM. Natively the copy happens at once when ST is
 * set, and ST reads back as 0 (finished). Completion interrupts are not raised yet. */
static void g2_dma_start(int ch)
{
    uint32_t *r = &s_busregs[(0x005F7800u - 0x005F6800u + 32u * (uint32_t)ch) >> 2];
    uint32_t g2 = (r[0] & 0x1FFFFFE0u) | 0xA0000000u;      /* AICA side */
    uint32_t sys = (r[1] & 0x1FFFFFE0u) | 0x80000000u;     /* system memory side */
    uint32_t len = r[2] & 0x7FFFFFE0u, i;
    if (r[5] & 1) {
        if (r[3] & 1) { for (i = 0; i < len; i += 4) WR32(sys + i, RD32(g2 + i)); }
        else          { for (i = 0; i < len; i += 4) WR32(g2 + i, RD32(sys + i)); }
    }
    r[6] = 0;
    sh4_holly_event(15 + ch);                       /* AICA/G2 DMA ch end */
}

#define BUS(off) s_busregs[((off) - 0x6800u) >> 2]

/* Channel-2 DMA (SB_C2DSTAT A05F6800 destination, SB_C2DLEN 6804, SB_C2DST 6808): the
 * SH-4 DMAC channel 2 (SAR2 FFA00020, DMATCR2 FFA00028, CHCR2 FFA0002C) streams main
 * RAM to the TA polygon FIFO, the texture path or YUV converter. Natively the data
 * goes there at once; the DMAC shows the transfer as finished and Holly raises
 * "ch2 DMA end" (bit 19). */
/* PVR DMA (SB_PDSTAP A05F7C00 PowerVR side, SB_PDSTAR 7C04 system RAM, SB_PDLEN 7C08,
 * SB_PDDIR 7C0C 0 = to the PowerVR, SB_PDEN 7C14, SB_PDST 7C18): KAMUI2 uploads
 * textures this way. Copied at once; "PVR DMA end" (SB_ISTNRM bit 11) is raised.
 * (Bit 6 is the YUV converter's end: raising that instead left KAMUI2's texture queue
 * waiting for its event 0x11 forever - the freeze loading RESULT\RESULT.PVM.) */
/* Whole runs of texture data: from main RAM to VRAM where that is one straight piece
 * (the 64-bit path and the TA's texture path). 0 = not such a place. */
static int copy_to_vram(uint32_t dst, uint32_t src, uint32_t len)
{
    uint32_t p = dst & 0x1FFFFFFFu, o = p & 0x7FFFFFu;
    if (!((p >= 0x04000000u && p < 0x05000000u) || (p >= 0x11000000u && p < 0x12000000u))) return 0;
    if (!len || o + len > 0x800000u || !SH4_IS_RAM(src) || (src & 0xFFFFFFu) + len > 0x1000000u) return 0;
    memcpy(g_vram + o, SH4_RAMP(src), len);
    sh4_vram_written(o, len);
    return 1;
}

static void pvr_dma_start(void)
{
    uint32_t pvr = BUS(0x7C00u) & 0x1FFFFFE0u, sys = (BUS(0x7C04u) & 0x1FFFFFE0u) | 0x80000000u;
    uint32_t len = BUS(0x7C08u), i;
#ifndef _XBOX
    if (getenv("TH_TRACE_DMA")) fprintf(stderr, "   pvr dma %08X %s %08X len %X\n", (unsigned)sys, BUS(0x7C0Cu) & 1 ? "<-" : "->", (unsigned)pvr, (unsigned)len);
#endif
    if (!(BUS(0x7C0Cu) & 1) && copy_to_vram(pvr, sys, len & ~3u)) len = 0;
    for (i = 0; i + 4 <= len; i += 4) {
        uint32_t pa = 0xA0000000u | ((pvr + i) & 0x1FFFFFFFu);
        if (BUS(0x7C0Cu) & 1) WR32(sys + i, sh4_slow_r32(pa));
        else sh4_slow_w32(pa, RD32(sys + i));
    }
    BUS(0x7C18u) = 0;
    sh4_holly_event(11);
}

static void (*s_maple_hook)(uint32_t table);
void sh4_set_maple_hook(void (*hook)(uint32_t table)) { s_maple_hook = hook; }

static void ch2_dma_start(void)
{
    uint32_t src = (*p4_slot(0xFFA00020u) & 0x1FFFFFE0u) | 0x80000000u;
    uint32_t dst = BUS(0x6800u);
    uint32_t len = BUS(0x6804u), i, blk[8];
    if (!len) len = *p4_slot(0xFFA00028u) * 32u;
#ifndef _XBOX
    if (getenv("TH_TRACE_DMA")) fprintf(stderr, "   ch2 dma %08X -> %08X len %X (DMATCR2 %X)\n", (unsigned)src, (unsigned)dst, (unsigned)len, (unsigned)*p4_slot(0xFFA00028u));
#endif
    if (!copy_to_vram(dst, src, len & ~31u))
    for (i = 0; i + 32 <= len; i += 32) {
        int k;
        for (k = 0; k < 8; k++) blk[k] = RD32(src + i + 4u * (uint32_t)k);
        if (is_ta_poly(0xA0000000u | (dst & 0x1FFFFFFFu))) { if (s_ta_hook) s_ta_hook(blk); }
        else for (k = 0; k < 8; k++) sh4_slow_w32(0xA0000000u | ((dst + i + 4u * (uint32_t)k) & 0x1FFFFFFFu), blk[k]);
    }
    if ((dst & 0x1FFFFFFFu) >= 0x11000000u) BUS(0x6800u) = dst + len;   /* texture path advances */
    BUS(0x6804u) = 0;
    BUS(0x6808u) = 0;
    *p4_slot(0xFFA00020u) += len;
    *p4_slot(0xFFA00028u) = 0;
    *p4_slot(0xFFA0002Cu) |= 2u;                   /* CHCR2.TE */
    sh4_holly_event(19);
}

/* ---- Holly interrupts -----------------------------------------------------
 * SB_ISTNRM (A05F6900) holds normal events, write 1 to clear; SB_ISTEXT (6904) the
 * external ones (none raised yet); SB_ISTERR (6908) errors, write 1 to clear.
 * SB_IML6/4/2 (6930/6920/6910, NRM/EXT/ERR each) route them to IRL levels 6, 4, 2,
 * which the SH-4 sees as INTEVT 0x320, 0x360, 0x3A0. Shinobi's common handler
 * (copied to VBR+0x600) picks the C handler from the table at VBR+0x200 indexed by
 * (INTEVT - 0x200) / 8 and calls it with r4 = INTEVT; that is what is done here,
 * between guest functions, with the interrupted state saved and restored. */
volatile int g_irq_check;
static volatile int s_vblank_ticks;
static void (*s_render_hook)(void);
void sh4_set_render_hook(void (*hook)(void)) { s_render_hook = hook; }

static uint32_t asic_pending(int level)        /* level 6, 4 or 2 */
{
    uint32_t base = level == 6 ? 0x6930u : level == 4 ? 0x6920u : 0x6910u;
    return (BUS(0x6900u) & 0x003FFFFFu & BUS(base)) | (BUS(0x6904u) & BUS(base + 4)) | (BUS(0x6908u) & BUS(base + 8));
}
static void irq_update(void)
{
    if (asic_pending(6) | asic_pending(4) | asic_pending(2)) { g_irq_check = 1; g_ctx.poll = 0; }
}
static int s_irq_busy;
unsigned long g_holly_count[22];        /* events raised per SB_ISTNRM bit (freeze screen) */
void sh4_holly_event(int bit)
{
    if (bit >= 0 && bit < 22) g_holly_count[bit]++;
#ifndef _XBOX
    static int trace = -1;
    if (trace < 0) trace = getenv("TH_TRACE_HOLLY") != 0;
    if (trace && bit != 7 && bit != 8 && bit != 9 && bit != 10 && bit != 21) fprintf(stderr, "   holly event %d\n", bit);
#endif
    BUS(0x6900u) |= 1u << bit;
    irq_update();
}
void sh4_vblank_tick(void) { s_vblank_ticks++; g_irq_check = 1; }

static void (*s_irq_exit_hook)(Sh4Ctx *c);
int sh4_in_irq(void) { return s_irq_busy; }
void sh4_set_irq_exit_hook(void (*hook)(Sh4Ctx *c)) { s_irq_exit_hook = hook; }

void sh4_irq_tick(Sh4Ctx *c)
{
    static unsigned n;
    c->poll = 64;
    if (g_irq_check || (g_tmu_armed && !(++n & 15u))) sh4_irq_poll(c);
}
void sh4_irq_poll(Sh4Ctx *c)
{
#define busy s_irq_busy
    static int last_ticks;
    int guard;
    if (busy) return;
    busy = 1;
    g_irq_check = 0;
    if (s_vblank_ticks != last_ticks) {             /* VBlank in, then out */
        last_ticks = s_vblank_ticks;
        BUS(0x6900u) |= (1u << 3) | (1u << 4);
    }
    for (guard = 0; guard < 8; guard++) {
        static const int levels[3] = { 6, 4, 2 };
        static const uint32_t evts[3] = { 0x320u, 0x360u, 0x3A0u };
        uint32_t imask = (c->sr_rest >> 4) & 15u, evt = 0, handler;
        int i;
        uint32_t tevt = 0;
        int tlvl, hlvl = 0;
        if (c->sr_rest & SR_BL) break;
        for (i = 0; i < 3; i++)
            if (asic_pending(levels[i])) { hlvl = levels[i]; evt = evts[i]; break; }
        tlvl = tmu_pending(&tevt);
        if (tlvl > hlvl) { hlvl = tlvl; evt = tevt; }
        if (!evt) break;
        if ((uint32_t)hlvl <= imask) { g_irq_check = 1; break; }   /* masked: try again later */
        handler = RD32(c->vbr + 0x200u + ((evt - 0x200u) >> 3));
        if (!handler) break;
        {
            Sh4Ctx save = *c;
            *p4_slot(0xFF000028u) = evt;            /* INTEVT */
            WR32(GA_SY_INTEVT_COPY, evt);                 /* Shinobi's copy of INTEVT */
            c->r[15] = (c->r[15] - 0x200u) & ~7u;   /* the handler's frame, below the interrupted one */
            c->r[4] = evt;
            sh4_set_sr(c, sh4_get_sr(c) | 0xF0u);
            sh4_dispatch(c, handler);
            *c = save;
        }
        if (s_irq_exit_hook) {                      /* e.g. a thread switch asked for at rte */
            busy = 0;
            s_irq_exit_hook(c);
            busy = 1;
        }
    }
    if (asic_pending(6) | asic_pending(4) | asic_pending(2)) g_irq_check = 1;
    busy = 0;
#undef busy
}

/* VRAM page versions (4 KB pages): bumped on every write so the renderer can tell
 * when a cached texture changed. */
uint32_t g_vram_ver[2048];
static uint32_t s_vram_gen;
/* The renderer wrote [off, off+len) of VRAM (storage offsets): textures there change. */
void sh4_vram_written(uint32_t off, uint32_t len)
{
    uint32_t p;
    if (!len) return;
    for (p = off >> 12; p <= (off + len - 1) >> 12; p++) g_vram_ver[p & 2047] = ++s_vram_gen;
}

/* F0000000-F7FFFFFF: the SH-4's cache and TLB arrays (instruction/operand cache
 * address and data arrays, ITLB/UTLB). Code writes them to flush or invalidate the
 * caches; the recompiled code has none, and the MMU mappings the game makes go through
 * native sy_mmu_map / sy_mmu_unmap. Reads give 0 (an invalid entry), writes do nothing. */
static int is_cache_array(uint32_t a) { return a >= 0xF0000000u && a < 0xF8000000u; }

unsigned fontrom_byte(uint32_t off);      /* sdk/bios.c */
static uint32_t slow_read(uint32_t a, int size)
{
    uint32_t v;
    if (is_cache_array(a)) return 0;
    if (p4_read(a, &v)) return v;
    if (is_aram(a)) {
        uint8_t *p = g_aram + ((a & 0x1FFFFFFFu) - 0x00800000u);
        return size == 1 ? *p : size == 2 ? *(uint16_t *)p : *(uint32_t *)p;
    }
    if (is_busreg(a)) {
        uint32_t off = (a & 0x1FFFFFFFu) - 0x005F6800u;
        if (off == 0x100u)                          /* ISTNRM: bit 30 = any EXT, bit 31 = any ERR */
            return (BUS(0x6900u) & 0x3FFFFFFFu) | (BUS(0x6904u) ? 0x40000000u : 0) | (BUS(0x6908u) ? 0x80000000u : 0);
        return s_busregs[off >> 2];
    }
    if (is_pvrreg(a)) return g_pvrregs[((a & 0x1FFFFFFFu) - 0x005F8000u) >> 2];
    if (is_aicareg(a)) {
        uint8_t *p = g_aicaregs + ((a & 0x1FFFFFFFu) - 0x00700000u);
        return size == 1 ? *p : size == 2 ? *(uint16_t *)p : *(uint32_t *)p;
    }
    {
        int ok; uint32_t o = vram_off(a, &ok);
        if (ok) { uint8_t *q = g_vram + o; return size == 1 ? *q : size == 2 ? *(uint16_t *)q : *(uint32_t *)q; }
    }
    if ((a & 0xFC000000u) == 0xE0000000u)            /* store queue (reads return buffer) */
        return s_sq[(a >> 5) & 1][(a >> 2) & 7];
    if (a >= 0x8C000000u && a < 0x8C010000u && size == 4)   /* low RAM: BIOS vectors, sysvars */
        return *(uint32_t *)(g_ram + (a & 0xFFFFFFu));
    if ((a & 0x1FF00000u) == 0x00100000u) {                  /* BIOS font ROM (sdk/bios.c) */
        uint32_t v = 0; int i;
        for (i = 0; i < size; i++) v |= (uint32_t)fontrom_byte((a & 0xFFFFFu) + (uint32_t)i) << 8 * i;
        return v;
    }
    if (s_rhook) return s_rhook(a, size);
    fault("read", a, (uint32_t)size);
    return 0;
}
static void slow_write(uint32_t a, uint32_t v, int size)
{
    if (is_cache_array(a)) return;
    if (p4_write(a, v)) return;
    if (is_aram(a)) {
        uint8_t *p = g_aram + ((a & 0x1FFFFFFFu) - 0x00800000u);
        if (size == 1) *p = (uint8_t)v; else if (size == 2) *(uint16_t *)p = (uint16_t)v; else *(uint32_t *)p = v;
        return;
    }
    if (is_busreg(a)) {
        uint32_t off = (a & 0x1FFFFFFFu) - 0x005F6800u;
        s_bus_writes++;
        if (off == 0x100u || off == 0x108u) { s_busregs[off >> 2] &= ~v; return; }   /* write 1 to clear */
        if (off == 0x104u) return;                                                     /* ISTEXT: read-only */
        s_busregs[off >> 2] = v;
        if (off >= 0x110u && off < 0x13Cu) irq_update();
        if (off == 0x08u && (v & 1)) ch2_dma_start();
#ifndef _XBOX
        if (off >= 0x1400u && off < 0x1420u && getenv("TH_TRACE_DMA")) fprintf(stderr, "   pvr-dma reg %08X = %08X\n", (unsigned)(0xA05F6800u + off), (unsigned)v);
#endif
        if (off == 0x1418u && (v & 1) && (BUS(0x7C14u) & 1)) pvr_dma_start();   /* SB_PDST */
        if (off == 0x418u && (v & 1)) {                 /* SB_MDST: Maple DMA */
            if (s_maple_hook) s_maple_hook(BUS(0x6C04u));
            s_busregs[off >> 2] = 0;
            sh4_holly_event(12);
        }
        if (off >= 0x1000u && off < 0x1080u && (off & 31u) == 0x18u && (v & 1)) g2_dma_start((int)((off - 0x1000u) >> 5));
        return;
    }
    if (is_pvrreg(a)) {
        uint32_t r = ((a & 0x1FFFFFFFu) - 0x005F8000u) >> 2;
        if (r == 0 || r == 1) return;                         /* ID and revision are read-only */
#if !defined(_XBOX)
        {   /* TH_TRACE_PVR: display and render-target register writes */
            static int tr = -1, n;
            if (tr < 0) tr = getenv("TH_TRACE_PVR") != 0;
            if (tr && n < 4000 && ((r >= 0x40u / 4 && r <= 0x5Cu / 4) || (r >= 0x60u / 4 && r <= 0x6Cu / 4) ||
                                   r == 0x0E8u / 4 || r == 0x0ECu / 4 || r == 0x0F0u / 4 || r == 0x0F4u / 4 ||
                                   r == 0x118u / 4 || r == 0x14u / 4 || r == 0x088u / 4 || r == 0x08Cu / 4 || r == 0x080u / 4 || r == 0x084u / 4 || r == 0x0B0u / 4 || r == 0x0B4u / 4 || r == 0x0B8u / 4 || r == 0x0C0u / 4 || r == 0x0C4u / 4 || r == 0x0C8u / 4)) {
                n++;
                fprintf(stderr, "   pvr %03X <- %08X%s\n", (unsigned)(r * 4), (unsigned)v, g_pvrregs[r] == v ? " (same)" : "");
            }
        }
#endif
#if !defined(_XBOX)
        if (getenv("TH_TRACE_SCENE") && (r == 0x144u / 4 || r == 0x128u / 4 || r == 0x20u / 4 || r == 0x14u / 4))
            fprintf(stderr, "   reg %03X <- %08X irq %d\n", (unsigned)(r * 4), (unsigned)v, sh4_in_irq());
#endif
        g_pvrregs[r] = v;
        if (r == 0x148u / 4u) yuv_init();                     /* TA_YUV_TEX_BASE: a new frame */
        if (r == 0x144u / 4u && (v & 0x80000000u)) { void ta_list_init(void); ta_list_init(); }   /* TA_LIST_INIT (sdk/ta.c) */
        if (r == 0x14u / 4u) {                                /* STARTRENDER */
            if (s_render_hook) s_render_hook();
            sh4_holly_event(2); sh4_holly_event(1); sh4_holly_event(0);   /* TSP, ISP, video end of render */
        }
        return;
    }
    if (is_aicareg(a)) {
        uint8_t *p = g_aicaregs + ((a & 0x1FFFFFFFu) - 0x00700000u);
        if (size == 1) *p = (uint8_t)v; else if (size == 2) *(uint16_t *)p = (uint16_t)v; else *(uint32_t *)p = v;
        return;
    }
    {
        int ok; uint32_t o = vram_off(a, &ok);
        if (ok) {
            uint8_t *q = g_vram + o;
            if (size == 1) *q = (uint8_t)v; else if (size == 2) *(uint16_t *)q = (uint16_t)v; else *(uint32_t *)q = v;
            g_vram_ver[(o >> 12) & 2047] = ++s_vram_gen;
            return;
        }
    }
    if (is_ta_poly(a) && size == 4) { ta_word(v); return; }
    if (is_yuv(a)) { yuv_write(v, size); return; }
    if ((a & 0xFC000000u) == 0xE0000000u) {
        if (size == 4) s_sq[(a >> 5) & 1][(a >> 2) & 7] = v;
        else fault("store-queue partial write", a, v);
        return;
    }
    if (s_whook) { s_whook(a, v, size); return; }
    fault("write", a, v);
}
uint32_t sh4_slow_r8(uint32_t a)  { if (SH4_IS_RAM(a)) return *SH4_RAMP(a); return slow_read(a, 1) & 0xFFu; }
uint32_t sh4_slow_r16(uint32_t a) { if (SH4_IS_RAM(a)) return *(uint16_t *)SH4_RAMP(a); return slow_read(a, 2) & 0xFFFFu; }
uint32_t sh4_slow_r32(uint32_t a) { if (SH4_IS_RAM(a)) return *(uint32_t *)SH4_RAMP(a); return slow_read(a, 4); }
void sh4_slow_w8(uint32_t a, uint32_t v)  { if (SH4_IS_RAM(a)) { *SH4_RAMP(a) = (uint8_t)v; return; } slow_write(a, v & 0xFFu, 1); }
void sh4_slow_w16(uint32_t a, uint32_t v) { if (SH4_IS_RAM(a)) { *(uint16_t *)SH4_RAMP(a) = (uint16_t)v; return; } slow_write(a, v & 0xFFFFu, 2); }
void sh4_slow_w32(uint32_t a, uint32_t v)
{
    if ((a & 0xFC000000u) == 0xE0000000u) { s_sq[(a >> 5) & 1][(a >> 2) & 7] = v; return; }     /* store queue: by far the most */
    if (SH4_IS_RAM(a)) { *(uint32_t *)SH4_RAMP(a) = v; return; }
    slow_write(a, v, 4);
}

/* ---- FSCA ----------------------------------------------------------------- */
/* FPUL bits 15..0 are the angle (65536 = 2*pi). The hardware uses a table with
 * 1/1024-turn resolution; results here come from a table built the same way, so
 * they match within the hardware's precision. (Bit-exact table: README §10 R4.) */
static float s_sin[0x10000 / 64 + 1];
static int   s_sin_ready;
static void build_sin(void)
{
    int i;
    for (i = 0; i <= 0x10000 / 64; i++) s_sin[i] = (float)sin(i * (6.283185307179586 / 1024.0));
    s_sin_ready = 1;
}
void sh4_fsca(Sh4Ctx *c, int n)
{
    uint32_t ang = g_ctx.fpul & 0xFFFFu;
    __m128 f, s0, c0;
    unsigned i, j;
    if (!s_sin_ready) build_sin();
    i = ang >> 6; f = _mm_mul_ss(_mm_cvtsi32_ss(_mm_setzero_ps(), (int)(ang & 63)), _mm_set_ss(1.0f / 64.0f));
    j = (i + 256) & 1023;                              /* cos = sin(x + 90 deg) */
    s0 = SS(s_sin[i]); c0 = SS(s_sin[j]);
    SS_PUT(FR(n), _mm_add_ss(s0, _mm_mul_ss(_mm_sub_ss(SS(s_sin[i + 1]), s0), f)));
    SS_PUT(FR(n + 1), _mm_add_ss(c0, _mm_mul_ss(_mm_sub_ss(SS(s_sin[j + 1]), c0), f)));
}

void SH4_CALL sh4_ftrc_double(Sh4Ctx *c, int n)
{
    double d = sh4_getdr(c, n);
    if (d != d) c->fpul = 0x80000000u;
    else if (d >= 2147483647.0) c->fpul = 0x7FFFFFFFu;
    else if (d <= -2147483648.0) c->fpul = 0x80000000u;
    else c->fpul = (uint32_t)(int32_t)d;
}
/* A function compiled for the usual FPU mode was entered in another one (debug builds). */
void sh4_bad_fpu(Sh4Ctx *c) { fault("function entered with FPSCR.PR/SZ set (needs the general FPU form)", c->pr, c->fpscr); }

/* ---- startup ---------------------------------------------------------- */
int g_alt;      /* set by the platform before sh4_init: the image is the English version (recomp.py --alt) */
int sh4_init(const void *image, uint32_t size, uint32_t load_addr)
{
    if (!g_ram) g_ram = (uint8_t *)calloc(1, 16u << 20);
    if (!g_aram) g_aram = (uint8_t *)calloc(1, 2u << 20);
    if (!g_vram) g_vram = (uint8_t *)calloc(1, 8u << 20);
    if (!g_ram || !g_aram || !g_vram) return -1;
#if defined(_M_IX86) || defined(__i386__)
    g_ram_p1 = (uintptr_t)g_ram - 0x8C000000u;
#endif
#if !defined(_XBOX)
    if (getenv("TH_DIRTY")) {                /* memory as a console might leave it */
        uint32_t i, x = (uint32_t)atoi(getenv("TH_DIRTY")) * 2654435761u + 1u;
        for (i = 0x10000; i < (16u << 20); i += 4) { x = x * 1664525u + 1013904223u; *(uint32_t *)(g_ram + i) = x; }
        for (i = 0; i < (2u << 20); i += 4) { x = x * 1664525u + 1013904223u; *(uint32_t *)(g_aram + i) = x; }
        for (i = 0; i < (8u << 20); i += 4) { x = x * 1664525u + 1013904223u; *(uint32_t *)(g_vram + i) = x; }
    }
#endif
    /* read-only identification registers in the bus-control block */
    s_busregs[(0x005F689Cu - 0x005F6800u) >> 2] = 0x11;
    g_pvrregs[0] = 0x17FD11DBu;                              /* PowerVR2 (CLX2) ID */
    g_pvrregs[1] = 0x00000011u;                              /* revision */   /* SB_SBREV: Holly revision (>= 10 skips
                                                              KAMUI2's early-chip workaround) */
    memset(&g_ctx, 0, sizeof g_ctx);
    memcpy(g_ram + (load_addr & 0xFFFFFFu), image, size);
    g_ctx.sr_rest = 0x400000F0u;                       /* MD=1, IMASK=15 (as after boot ROM) */
    g_ctx.fpscr = 0x00040001u;
    g_ctx.r[15] = 0x8C00F400u;                         /* boot stack; the startup code resets it */
    g_ctx.vbr = 0x8C00F400u;                           /* as left by the boot code: Shinobi copies its
                                                          (never-run) handler code to VBR+0x100/0x400/0x600 */
    return 0;
}
