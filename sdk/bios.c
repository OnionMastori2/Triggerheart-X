/* bios.c - native Dreamcast BIOS system calls (README §5.4).
 *
 * Game and library code reach the BIOS through vectors in low RAM:
 *   8C0000B0 sysinfo, 8C0000B4 font ROM, 8C0000B8 flash ROM, 8C0000BC GD-ROM,
 *   8C0000E0 system/menu.
 * Each vector holds an address the code jumps to, with a selector in r7.
 * sdk_init() puts addresses of our own into the vectors and registers native
 * handlers for them, so every syscall lands here.
 */
#include <string.h>
#include "sh4rt.h"
#include "platform.h"
#include "sdk.h"
#include "ta.h"

void sh4_register_native(uint32_t addr, Sh4Fn fn);
void sh4_report(const char *what, uint32_t a, uint32_t b);   /* runtime fault report */

/* Addresses the vectors point to: unused low RAM, never executed as SH-4 code. */
enum {
    BIOS_SYSINFO = 0x8C001000u, BIOS_FONTROM = 0x8C001010u, BIOS_FLASHROM = 0x8C001020u,
    BIOS_GDROM   = 0x8C001030u, BIOS_MENU    = 0x8C001040u,
    BIOS_SYSID   = 0x8C001100u      /* sysinfo data block (machine ID etc.) */
};

static void wr32(uint32_t a, uint32_t v) { *(uint32_t *)SH4_RAMP(a) = v; }

/* ---- flash ROM ----------------------------------------------------------- */
/* 128 KB image. Partitions (offset, size) as on the Dreamcast:
 *   0 factory/system 1A000 2000, 1 reserved 18000 2000, 2 user block 1C000 4000,
 *   3 settings 10000 8000, 4 block 2 00000 10000.
 * The factory partition identifies a Japanese console (this is the Japanese
 * release). Partitions 2 and 3 are block partitions: a magic block
 * ("KATANA_FLASH____" + partition number), 64-byte blocks (+0 block ID, +62
 * CRC-16), and an allocation bitmap at the end (a cleared bit = block in use).
 * Shinobi scans partition 2 for the system settings block (ID 5) and loops when the
 * partition is not formatted, so both are formatted here and partition 2 gets a
 * settings block: Japanese, stereo, the platform's clock. */
static uint8_t s_flash[0x20000];
static const uint32_t s_part[5][2] = {
    { 0x1A000, 0x2000 }, { 0x18000, 0x2000 }, { 0x1C000, 0x4000 }, { 0x10000, 0x8000 }, { 0x00000, 0x10000 }
};

static uint16_t flash_crc(const uint8_t *b)        /* over bytes 0-61, as the BIOS */
{
    int i, k;
    unsigned n = 0xFFFF;
    for (i = 0; i < 62; i++) {
        n ^= (unsigned)b[i] << 8;
        for (k = 0; k < 8; k++) n = (n & 0x8000) ? ((n << 1) ^ 0x1021) : (n << 1);
    }
    return (uint16_t)(~n & 0xFFFF);
}
static void flash_format(int part)
{
    uint8_t *p = s_flash + s_part[part][0];
    uint32_t bits = (s_part[part][1] / 64 + 511) & ~511u;       /* bitmap size, bits */
    memcpy(p, "KATANA_FLASH____", 16);
    p[16] = (uint8_t)part;
    p[17] = 0;
    (void)bits;
}
/* Put a data block at block number n (1-based after the magic block). */
static void flash_put_block(int part, int n, uint8_t blk[64])
{
    uint8_t *p = s_flash + s_part[part][0];
    uint32_t bmbytes = ((s_part[part][1] / 64 + 511) & ~511u) / 8;
    uint16_t crc = flash_crc(blk);
    blk[62] = (uint8_t)crc; blk[63] = (uint8_t)(crc >> 8);
    memcpy(p + 64 * n, blk, 64);
    p[s_part[part][1] - bmbytes + (n - 1) / 8] &= (uint8_t)~(0x80u >> ((n - 1) % 8));
}
static void flash_init(void)
{
    uint8_t blk[64];
    uint32_t now = (uint32_t)plat_rtc_seconds();
    memset(s_flash, 0xFF, sizeof s_flash);
    /* factory partition: "00000" = region Japan, then broadcast/language codes */
    memcpy(s_flash + 0x1A000, "00000Dreamcast  ", 16);
    flash_format(2);
    /* partition 3 (game data, Sega flash manager fmMng) stays erased: fmMng formats it */
    memset(blk, 0xFF, sizeof blk);                  /* system settings, block ID 5 */
    blk[0] = 5; blk[1] = 0;
    blk[2] = (uint8_t)now; blk[3] = (uint8_t)(now >> 8); blk[4] = (uint8_t)(now >> 16); blk[5] = (uint8_t)(now >> 24);
    blk[6] = 0;                                     /* unknown */
    blk[7] = 0;                                     /* language: Japanese */
    blk[8] = 0;                                     /* stereo */
    blk[9] = 0;                                     /* auto-start */
    blk[10] = blk[11] = blk[12] = blk[13] = 0;
    flash_put_block(2, 1, blk);
}

#if !defined(_XBOX)
#include <stdio.h>
#include <stdlib.h>
#endif
static void SH4_CALL bios_flashrom(Sh4Ctx *c)
{
#if !defined(_XBOX)
    static int n;
    if (getenv("TH_TRACE_FLASH") && (n++ < 20 || R(7) >= 2))
        fprintf(stderr, "   flashrom %u (%08X, %08X, %08X)\n", (unsigned)R(7), (unsigned)R(4), (unsigned)R(5), (unsigned)R(6));
#endif
    switch (R(7)) {
    case 0: {                                   /* FLASHROM_INFO(partition, int info[2]) */
        uint32_t p = R(4);
        if (p > 4) { R(0) = 0xFFFFFFFFu; return; }
        WR32(R(5), s_part[p][0]); WR32(R(5) + 4, s_part[p][1]);
        R(0) = 0;
        return;
    }
    case 1: {                                   /* FLASHROM_READ(offset, dst, size) */
        uint32_t off = R(4), dst = R(5), n = R(6), i;
        if (off >= sizeof s_flash) { R(0) = 0xFFFFFFFFu; return; }
        if (n > sizeof s_flash - off) n = (uint32_t)sizeof s_flash - off;
        for (i = 0; i < n; i++) WR8(dst + i, s_flash[off + i]);
        R(0) = n;
        return;
    }
    case 2: {                                   /* FLASHROM_WRITE(offset, src, size): flash can only clear bits */
        uint32_t off = R(4), src = R(5), n = R(6), i;
        if (off >= sizeof s_flash) { R(0) = 0xFFFFFFFFu; return; }
        if (n > sizeof s_flash - off) n = (uint32_t)sizeof s_flash - off;
        for (i = 0; i < n; i++) s_flash[off + i] &= (uint8_t)RD8(src + i);
        R(0) = n;
        return;
    }
    case 3: {                                   /* FLASHROM_DELETE(offset): erase the partition starting there */
        int p;
        for (p = 0; p < 5; p++) if (s_part[p][0] == R(4)) { memset(s_flash + s_part[p][0], 0xFF, s_part[p][1]); R(0) = 0; return; }
        R(0) = 0xFFFFFFFFu;
        return;
    }
    }
    sh4_report("flashrom syscall", R(7), R(4));
}

/* ---- sysinfo ------------------------------------------------------------- */
static void SH4_CALL bios_sysinfo(Sh4Ctx *c)
{
    switch (R(7)) {
    case 0:                                     /* SYSINFO_INIT: prepare the ID block */
        memset(SH4_RAMP(BIOS_SYSID), 0, 0x20);
        memcpy(SH4_RAMP(BIOS_SYSID), "THXXBOX1", 8);   /* 8-byte machine ID */
        R(0) = 0;
        return;
    case 3:                                     /* SYSINFO_ID: pointer to the ID block */
        R(0) = BIOS_SYSID;
        return;
    }
    sh4_report("sysinfo syscall", R(7), R(4));
}

#include "fontrom.h"
/* One byte of our stand-in font; off = offset from A0100000, where the font starts at +0x20.
 * Characters the game never prints read as blank. */
unsigned fontrom_byte(uint32_t off)
{
    unsigned lo = 0, hi = g_fontrom_count;
    static const FontGlyph *last;
    if (off < 0x20u) return 0;
    off -= 0x20u;
    if (last && off - last->offset < last->bytes) return g_fontrom_bits[last->data + off - last->offset];
    while (lo < hi) {
        unsigned m = (lo + hi) / 2;
        const FontGlyph *g = &g_fontrom_index[m];
        if (off < g->offset) hi = m;
        else if (off - g->offset >= g->bytes) lo = m + 1;
        else { last = g; return g_fontrom_bits[g->data + off - g->offset]; }
    }
    return 0;
}

/* Font ROM (vector 8C0000B4, function in r1): 0 = address of the BIOS font, 1 = lock,
 * 2 = unlock. The game's debug print task keeps the address.
 * Reads of the area come back to fontrom_byte through the runtime. */
static void SH4_CALL bios_fontrom(Sh4Ctx *c)
{
    if (R(1) == 0) R(0) = 0xA0100020u;
    else if (R(1) <= 2) R(0) = 0;
    else sh4_report("fontrom syscall", R(7), R(1));
}
static void SH4_CALL bios_gdrom(Sh4Ctx *c)   { sh4_report("gdrom syscall", R(7), R(6)); }
/* The game leaves for the system menu when it can't load something it needs. */
static void SH4_CALL bios_menu(Sh4Ctx *c)    { sh4_report("the game gave up loading (system menu call)", R(4), R(7)); }

int xbox_text_patch(uint32_t image, uint32_t size);   /* sdk/xbox_text.c */

void sdk_init(void)
{
    xbox_text_patch(0x8C010000u, 0x1F0000u);
    { void xbox_menu_init(void); xbox_menu_init(); }     /* sdk/xbox_menu.c */
    { void enhanced_init(void); enhanced_init(); }       /* sdk/enhanced.c */
    flash_init();
    {   /* The BIOS leaves the disc's boot header (IP.BIN, 32 KB) at 8C008000; the
         * game and Shinobi read the product number and other fields from it. */
        int fd = plat_file_open("IP.BIN");
        if (fd >= 0) {
            plat_file_read(fd, 0, SH4_RAMP(0x8C008000u), 0x8000);
            plat_file_close(fd);
        } else sh4_report("IP.BIN missing from the disc folder", 0, 0);
    }
    ta_frame_reset();
    sh4_set_ta_hook(ta_input);
    { void maple_dma(uint32_t table); sh4_set_maple_hook(maple_dma); }
    { void thread_init(void); thread_init(); }   /* thread switches from interrupts (sdk/thread.c) */   /* controllers (README §5.6.1) */
    wr32(0x8C0000B0u, BIOS_SYSINFO);  sh4_register_native(BIOS_SYSINFO, bios_sysinfo);
    wr32(0x8C0000B4u, BIOS_FONTROM);  sh4_register_native(BIOS_FONTROM, bios_fontrom);
    wr32(0x8C0000B8u, BIOS_FLASHROM); sh4_register_native(BIOS_FLASHROM, bios_flashrom);
    wr32(0x8C0000BCu, BIOS_GDROM);    sh4_register_native(BIOS_GDROM, bios_gdrom);
    wr32(0x8C0000E0u, BIOS_MENU);     sh4_register_native(BIOS_MENU, bios_menu);
}
