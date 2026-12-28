/* maple.c - native Maple bus (controllers), README §5.6.1.
 *
 * Shinobi's peripheral server writes a command table to RAM and starts a Maple DMA
 * (SB_MDSTAR A05F6C04 = table, SB_MDST A05F6C18 = 1). Each table entry:
 *   word 0: bit 31 last entry, bits 16-17 port, bits 8-10 pattern (0 = normal),
 *           bits 0-7 data length in words
 *   word 1: receive buffer address
 *   frame:  command (bits 0-7), recipient (8-15), sender (16-23), length (24-31),
 *           then the data words.
 * Here the table is answered at once and "Maple DMA end" (bit 12) is raised. Port A
 * is a Dreamcast standard controller fed by the platform (the Xbox pad) with a
 * VMU in its first expansion slot; the other ports report nothing connected.
 *
 * The VMU (README §5.6.2) answers like the real one: storage, LCD and clock
 * functions. Storage is a 128 KB image (256 blocks of 512 bytes) the game's own
 * backup library (Shinobi bu) manages - file system included - through
 * GetMediaInfo / BlockRead / BlockWrite. The image lives on the platform's save
 * storage (Xbox hard disk or memory unit): plat_save_load at start, plat_save_store
 * after writes. A missing image starts as a freshly formatted VMU. Frame layouts and
 * values follow the hardware (cross-checked with Flycast's maple_devs.cpp).
 */
#if !defined(_XBOX)
#include <stdio.h>
#include <stdlib.h>
#endif
#include <string.h>
#include "sh4rt.h"
#include "platform.h"

static unsigned short s_press;             /* a button press made up by the port (PlatPad bits) */
static int s_press_wait, s_press_hold;
void maple_press(unsigned short buttons) { s_press = buttons; s_press_wait = 12; s_press_hold = 4; }

enum { DEVICE_INFO_REQ = 1, GET_CONDITION = 9, GET_MEDIA_INFO = 10, BLOCK_READ = 11, BLOCK_WRITE = 12,
       GET_LAST_ERROR = 13, SET_CONDITION = 14,
       R_DEVICE_STATUS = 5, R_ACK = 7, R_DATA = 8, R_UNKNOWN_FUNC = 0xFE, R_UNKNOWN_CMD = 0xFD, R_NONE = 0xFF };
#define FUNC_CONTROLLER 0x01000000u
#define FUNC_STORAGE    0x02000000u
#define FUNC_LCD        0x04000000u
#define FUNC_CLOCK      0x08000000u

static void put_str(uint32_t dst, const char *s, int len)
{
    int i, n = (int)strlen(s);
    for (i = 0; i < len; i++) WR8(dst + (uint32_t)i, i < n ? (uint8_t)s[i] : ' ');
}

/* ---- VMU storage ---- */
#define VMU_BLOCKS 256
#define VMU_NAME   "VMU_A1.BIN"
static uint8_t s_vmu[VMU_BLOCKS * 512];
static int s_vmu_loaded, s_vmu_dirty, s_vmu_quiet;

static void w16le(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static uint8_t bcd(unsigned v) { return (uint8_t)(((v / 10) % 10) << 4 | (v % 10)); }

/* A freshly formatted VMU: root block 255, FAT 254, directory 253-241 (13 blocks),
 * 200 user blocks (0-199); blocks 200-240 unused. Fields are little-endian. */
static void vmu_format(void)
{
    uint8_t *root = s_vmu + 255 * 512, *fat = s_vmu + 254 * 512;
    unsigned b;
    memset(s_vmu, 0, sizeof s_vmu);
    memset(root, 0x55, 16);                            /* formatted */
    root[0x10] = 1;                                    /* custom colour */
    root[0x11] = 0x80; root[0x12] = 0x80; root[0x13] = 0x80; root[0x14] = 0xFF;   /* B G R A */
    {   /* format date (BCD): century, year, month, day, hour, minute, second, weekday */
        unsigned long t = plat_rtc_seconds();          /* since 1950-01-01 */
        unsigned days = (unsigned)(t / 86400), y = 1950, m = 1, sec = (unsigned)(t % 86400);
        static const unsigned char md[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
        for (;;) { unsigned yl = (y % 4 == 0 && (y % 100 || y % 400 == 0)) ? 366 : 365; if (days < yl) break; days -= yl; y++; }
        for (;;) { unsigned ml = md[m - 1] + (m == 2 && (y % 4 == 0 && (y % 100 || y % 400 == 0))); if (days < ml) break; days -= ml; m++; }
        root[0x30] = bcd(y / 100); root[0x31] = bcd(y % 100); root[0x32] = bcd(m); root[0x33] = bcd(days + 1);
        root[0x34] = bcd(sec / 3600); root[0x35] = bcd(sec / 60 % 60); root[0x36] = bcd(sec % 60);
        root[0x37] = bcd((unsigned)((t / 86400 + 6) % 7));   /* 1950-01-01 was a Sunday: 0 = Monday */
    }
    w16le(root + 0x40, 255);                           /* last block */
    w16le(root + 0x44, 255);                           /* root block */
    w16le(root + 0x46, 254);                           /* FAT block */
    w16le(root + 0x48, 1);                             /* FAT blocks */
    w16le(root + 0x4A, 253);                           /* directory block */
    w16le(root + 0x4C, 13);                            /* directory blocks */
    w16le(root + 0x4E, 0);                             /* icon shape */
    w16le(root + 0x50, 200);                           /* user blocks */
    for (b = 0; b < VMU_BLOCKS; b++) w16le(fat + 2 * b, 0xFFFC);   /* free */
    for (b = 242; b <= 253; b++) w16le(fat + 2 * b, b - 1);       /* directory chain 253 -> 241 */
    w16le(fat + 2 * 241, 0xFFFA);
    w16le(fat + 2 * 254, 0xFFFA);
    w16le(fat + 2 * 255, 0xFFFA);
}
static void vmu_load(void)
{
    if (s_vmu_loaded) return;
    s_vmu_loaded = 1;
    if (plat_save_load(VMU_NAME, s_vmu, sizeof s_vmu) != (long)sizeof s_vmu) { vmu_format(); s_vmu_dirty = 1; s_vmu_quiet = 30; }
}
/* Called once per Maple DMA (each frame): store the image once the game has gone
 * ~0.5 s without writing, so a save of several blocks is one store (memory units). */
static void vmu_flush(void)
{
    if (!s_vmu_dirty) return;
    if (++s_vmu_quiet < 30) return;
    s_vmu_dirty = 0;
    plat_save_store(VMU_NAME, s_vmu, sizeof s_vmu);
}

/* VMU sub-unit commands. data = the frame's data words (after the frame word). */
static void vmu_reply(uint32_t buf, int cmd, uint32_t to, uint32_t from, uint32_t data, int len)
{
    uint32_t func = len > 0 ? RD32(data) : 0;
#if !defined(_XBOX)
    if (getenv("TH_TRACE_VMU") && cmd != 9)
        fprintf(stderr, "   vmu cmd %d func %08X len %d loc %08X\n", cmd, (unsigned)func, len, len > 1 ? (unsigned)RD32(data + 4) : 0u);
#endif
    vmu_load();
    switch (cmd) {
    case DEVICE_INFO_REQ:
        WR32(buf, R_DEVICE_STATUS | (to << 8) | (from << 16) | (28u << 24));
        WR32(buf + 4, FUNC_STORAGE | FUNC_LCD | FUNC_CLOCK);
        WR32(buf + 8, 0x403F7E7Eu);        /* clock */
        WR32(buf + 12, 0x00100500u);       /* LCD: 48 x 32, 1 bpp */
        WR32(buf + 16, 0x00410F00u);       /* storage: 256 blocks of 512 bytes, 4 writes, 1 read per block */
        WR8(buf + 20, 0xFF);
        WR8(buf + 21, 0);
        put_str(buf + 22, "Visual Memory", 30);
        put_str(buf + 52, "Produced By or Under License From SEGA ENTERPRISES,LTD.", 60);
        WR16(buf + 112, 0x007C);
        WR16(buf + 114, 0x0082);
        return;
    case GET_MEDIA_INFO:
        if (func != FUNC_STORAGE) break;
        WR32(buf, R_DATA | (to << 8) | (from << 16) | (7u << 24));
        WR32(buf + 4, FUNC_STORAGE);
        WR16(buf + 8, 0xFF);               /* last block */
        WR16(buf + 10, 0);                 /* partition */
        WR16(buf + 12, 0xFF);              /* root block */
        WR16(buf + 14, 0xFE);              /* FAT block */
        WR16(buf + 16, 1);                 /* FAT blocks */
        WR16(buf + 18, 0xFD);              /* directory block */
        WR16(buf + 20, 0x0D);              /* directory blocks */
        WR8(buf + 22, 0);                  /* icon */
        WR8(buf + 23, 0);
        WR16(buf + 24, 0xC8);              /* user blocks */
        WR16(buf + 26, 0x1F);
        WR32(buf + 28, 0);
        return;
    case BLOCK_READ: {
        uint32_t loc, blk, i;
        if (func != FUNC_STORAGE || len < 2) break;
        loc = RD32(data + 4);
        blk = ((loc >> 24) | ((loc >> 8) & 0xFF00)) & 0xFFFF;   /* big-endian: partition, phase, block */
        if (blk >= VMU_BLOCKS) break;
        WR32(buf, R_DATA | (to << 8) | (from << 16) | ((2u + 128u) << 24));
        WR32(buf + 4, FUNC_STORAGE);
        WR32(buf + 8, loc);
        for (i = 0; i < 512; i += 4) {
            const uint8_t *p = s_vmu + blk * 512 + i;
            WR32(buf + 12 + i, (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
        }
        return;
    }
    case BLOCK_WRITE: {
        uint32_t loc, blk, phase, i, n;
        if (len < 2) break;
        if (func == FUNC_LCD || func == FUNC_CLOCK) { WR32(buf, R_ACK | (to << 8) | (from << 16)); return; }
        if (func != FUNC_STORAGE) break;
        loc = RD32(data + 4);
        blk = ((loc >> 24) | ((loc >> 8) & 0xFF00)) & 0xFFFF;
        phase = (loc >> 8) & 0xFF;
        n = (uint32_t)(len - 2) * 4;
        if (blk >= VMU_BLOCKS || phase > 3 || phase * 128 + n > 512) break;
        for (i = 0; i < n; i += 4) {
            uint32_t v = RD32(data + 8 + i);
            uint8_t *p = s_vmu + blk * 512 + phase * 128 + i;
            p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
        }
        s_vmu_dirty = 1; s_vmu_quiet = 0;
        WR32(buf, R_ACK | (to << 8) | (from << 16));
        return;
    }
    case GET_LAST_ERROR:
    case SET_CONDITION:
        WR32(buf, R_ACK | (to << 8) | (from << 16));
        return;
    case GET_CONDITION:
        if (func == FUNC_CLOCK) {          /* the VMU clock: not kept, report the console's time */
            WR32(buf, R_DATA | (to << 8) | (from << 16) | (3u << 24));
            WR32(buf + 4, FUNC_CLOCK); WR32(buf + 8, 0); WR32(buf + 12, 0);
            return;
        }
        break;
    default:
        WR32(buf, R_UNKNOWN_CMD | (to << 8) | (from << 16));
        return;
    }
    WR32(buf, R_UNKNOWN_FUNC | (to << 8) | (from << 16));
}




/* Reply into buf; returns nothing. Recipient/sender bytes swap in the reply. */
static void reply(uint32_t buf, int cmd, uint32_t frame_w0, int port, uint32_t data, int len)
{
    uint32_t to = (frame_w0 >> 16) & 0xFF, from = (frame_w0 >> 8) & 0xFF;
    int main_unit = (from & 0x20) != 0;
#if !defined(_XBOX)
    {   /* TH_TRACE_MAPLE_ALL=1: every frame but the controller's GET_CONDITION, as "port:to cmd" */
        static long nn;
        if (getenv("TH_TRACE_MAPLE_ALL") && !(cmd == 9 && (from & 0x20)))
            fprintf(stderr, "   maple %ld p%d to%02X from%02X cmd %d len %d\n", nn++, port, (unsigned)to, (unsigned)from, cmd, len);
    }
#endif
    if (port == 0 && (from & 0x3F) == 0x01) { vmu_reply(buf, cmd, to, from, data, len); return; }   /* slot 1 */
    if (port != 0 || !main_unit) { WR32(buf, 0xFFFFFFFFu); return; }    /* nothing there */
    from |= 0x01;                          /* the main unit's address announces the VMU in slot 1 */
    if (cmd == DEVICE_INFO_REQ) {
        WR32(buf, R_DEVICE_STATUS | (to << 8) | (from << 16) | (28u << 24));
        WR32(buf + 4, FUNC_CONTROLLER);
        WR32(buf + 8, 0xFF070F00u);        /* standard controller plus C and Z (the Xbox pad's Black and White) */
        WR32(buf + 12, 0); WR32(buf + 16, 0);
        WR8(buf + 20, 0xFF);               /* area: all regions */
        WR8(buf + 21, 0);                  /* connector direction */
        put_str(buf + 22, "Dreamcast Controller", 30);
        put_str(buf + 52, "Produced By or Under License From SEGA ENTERPRISES,LTD.", 60);
        WR16(buf + 112, 0x01AE);           /* standby current */
        WR16(buf + 114, 0x01F4);           /* max current */
        return;
    }
    if (cmd == GET_CONDITION) {
        PlatPad p;
        plat_pad_read(port, &p);
        if (port == 0 && s_press) {                       /* maple_press: up for a moment, then the button */
            p.buttons = s_press_wait > 0 || s_press_hold <= 0 ? 0 : s_press;
            if (s_press_wait > 0) s_press_wait--; else if (--s_press_hold < -4) s_press = 0;
        }
        WR32(buf, R_DATA | (to << 8) | (from << 16) | (3u << 24));
        WR32(buf + 4, FUNC_CONTROLLER);
        WR16(buf + 8, (uint16_t)~p.buttons);          /* active low */
        WR8(buf + 10, p.rtrig); WR8(buf + 11, p.ltrig);
        WR8(buf + 12, p.x); WR8(buf + 13, p.y);
        WR8(buf + 14, 0x80); WR8(buf + 15, 0x80);
        return;
    }
    WR32(buf, 0xFFFFFFFFu);                           /* other commands: no answer yet */
}

/* Called by the runtime when SB_MDST is set. */
void maple_dma(uint32_t table)
{
#if !defined(_XBOX)
    static int n;
    if (getenv("TH_TRACE_MAPLE") && n++ < 6) {
        uint32_t a = (table & 0x1FFFFFE0u) | 0x80000000u, i;
        fprintf(stderr, "   maple table %08X:", (unsigned)table);
        for (i = 0; i < 12; i++) fprintf(stderr, " %08X", (unsigned)RD32(a + 4 * i));
        fprintf(stderr, "\n");
    }
#endif
    uint32_t a = (table & 0x1FFFFFE0u) | 0x80000000u;
    int guard;
    for (guard = 0; guard < 64; guard++) {
        uint32_t w0 = RD32(a), buf = (RD32(a + 4) & 0x1FFFFFFFu) | 0x80000000u;
        int len = (int)(w0 & 0xFF), port = (int)((w0 >> 16) & 3), pattern = (int)((w0 >> 8) & 7);
        if (pattern == 0) {
            uint32_t f0 = RD32(a + 8);
            reply(buf, (int)(f0 & 0xFF), f0, port, a + 12, (int)(f0 >> 24));
            a += 12 + 4u * (uint32_t)len;
        } else a += 4;                                /* NOP / other patterns: header only */
        if (w0 & 0x80000000u) break;
    }
    vmu_flush();
}
