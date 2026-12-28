/* shinobi.c - native replacements for Shinobi library functions (README §5.4).
 * Each n_* function takes the guest context: arguments in r4-r7 (then the
 * stack, @r15), result in r0. The addresses they replace are in symbols/native.tsv. */
#include "sh4rt.h"
#include "platform.h"

/* 8C02C7E0: wait for the start of vertical blank (polls SPG_STATUS with a
 * TMU0 timeout on the Dreamcast). Returns 0. */
void n_sy_wait_vblank(Sh4Ctx *c)
{
    plat_wait_vblank();
    R(0) = 0;
}

/* 8C03441C: hardware register initialisation (interrupt priorities, serial port,
 * and a {register, value} table at 8C0EA7A8 for system-bus, G2, PowerVR DMA,
 * interrupt masks and Maple). None of that hardware exists on the Xbox. */
void n_sy_hw_init_regs(Sh4Ctx *c)
{
    (void)c;
}

/* 8C031578: invalidate the SH-4 operand cache (runs from the uncached P2 mirror,
 * zeroes the cache address array). 8C030D34: set the cache mode in CCR.
 * The recompiled code runs on the Xbox's own caches: nothing to do. */
void n_sy_cache_invalidate(Sh4Ctx *c) { (void)c; }
void n_sy_cache_config(Sh4Ctx *c)     { (void)c; }

/* 8C032DB0: install an MMU (UTLB) mapping: r4 = physical address, r5 = virtual,
 * r6 = page size code (1 = 1 KB, 2 = 4 KB, 3 = 64 KB, 4 = 1 MB). Returns the
 * entry index. The game maps the store-queue area onto main RAM, the TA FIFO and
 * the YUV converter; the runtime keeps the mappings so store-queue flushes land in
 * the right place (sh4_pref). */
void n_sy_mmu_map(Sh4Ctx *c)
{
    static const uint32_t sizes[5] = { 0, 0x400u, 0x1000u, 0x10000u, 0x100000u };
    int code = (int)(int8_t)R(6);
    uint32_t size = (code >= 1 && code <= 4) ? sizes[code] : 0x1000u;
    R(0) = (uint32_t)sh4_tlb_add(R(5), R(4), size);      /* r4 = physical, r5 = virtual */
}

/* 8C032E42: remove a UTLB mapping: r4 = the entry index n_sy_mmu_map returned (the
 * original clears the entry's valid bit in the UTLB address/data arrays at F6000000 /
 * F7000000, which the runtime doesn't model). 8C032F6E calls it for every store-queue
 * mapping when they are released, e.g. on entering the Kero-chan DX mini-game. */
void n_sy_mmu_unmap(Sh4Ctx *c)
{
    if (R(4) < 64u) sh4_tlb_remove((int)R(4));
}

/* 8C03DF0C: modem detection (reads the modem ID at A0600000/A0600004 over the G2
 * bus). There is no Dreamcast modem on the Xbox and the online features are
 * stubbed (README §5.7): report "not present" the way a failed read does. */
void n_sy_modem_detect(Sh4Ctx *c)
{
    R(0) = 0xFFFFFFFFu;
}

/* 8C03B50C: AV cable detection (bits 8-9 of AICA register 0x2C00: 0 = VGA,
 * 2 = RGB, 3 = composite). Report VGA, so the game chooses its 640x480
 * progressive mode; the Xbox renderer produces 480p or 480i on its own. */
void n_sy_cable_detect(Sh4Ctx *c)
{
    R(0) = 0;
}

/* 8C03347C: read the real-time clock: *r4 = seconds since 1950-01-01 (the AICA
 * RTC counter), returns 0. Native: the platform's local time. */
void n_sy_rtc_read(Sh4Ctx *c)
{
    WR32(R(4), (uint32_t)plat_rtc_seconds());
    R(0) = 0;
}

/* 8C030E3E / 8C03109A / 8C0312EA (and CRI's copy, 8C04E3E2): invalidate, purge or write
 * back the cache lines of r4..r4+r5. Large ranges jump into the uncached P2 mirror. */
void n_sy_cache_range(Sh4Ctx *c) { (void)c; }
