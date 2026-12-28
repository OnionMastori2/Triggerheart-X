/* gdfs.c - native Shinobi GD-ROM file system (gdFs*) on platform file I/O (README §5.6, §3).
 *
 * Shinobi's gdFs sits on an ISO9660 driver, a GD-ROM drive layer and the BIOS. All of
 * that is replaced here by plain file access to the extracted disc. CRI's CVFS "GD"
 * device (gdCi*) and the game both call these functions, so they all go through here.
 *
 * Handles live in guest memory with the original layout, so code that reads fields
 * directly keeps working:
 *   +12 file size (bytes)   +16 file size (sectors)   +20 position (sectors)
 *   +24 sectors transferred +76 open flag (16-bit)    +80 status (16-bit)
 * Status: 0 idle, 1 complete, 2 reading, 5 error. Reads complete at once.
 */
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "sh4rt.h"
#include "game_addrs.h"
#include "platform.h"

void sh4_report(const char *what, uint32_t a, uint32_t b);
void sh4_register_native(uint32_t addr, Sh4Fn fn);

#define SECTOR        2048
#define MAX_HANDLES   16
#define HANDLE_BASE   0x8C001200u      /* unused BIOS work area in low RAM */
#define HANDLE_SIZE   128

enum { ST_IDLE = 0, ST_COMPLETE = 1, ST_READ = 2, ST_ERR = 5 };
#define ERR_NOHANDLE  0xFFFFFFF6u      /* -10, as the original returns for a bad handle */
#define ERR_NOTFOUND  0xFFFFFFF8u      /* -8 */

static int  s_fd[MAX_HANDLES];         /* platform file per handle slot */
static char s_cwd[256] = "";           /* current directory, "" = root, else "DIR\\SUB" */

static uint32_t slot_addr(int i) { return HANDLE_BASE + (uint32_t)i * HANDLE_SIZE; }
static int slot_of(uint32_t h)
{
    uint32_t d = h - HANDLE_BASE;
    if (h < HANDLE_BASE || d % HANDLE_SIZE || d / HANDLE_SIZE >= MAX_HANDLES) return -1;
    return RD16(h + 76) ? (int)(d / HANDLE_SIZE) : -1;
}

static void guest_str(uint32_t a, char *out, int max)
{
    int i = 0;
    while (i < max - 1) { char ch = (char)RD8(a + i); if (!ch) break; out[i++] = ch; }
    out[i] = 0;
}

/* Join a gdFs name onto the current directory: upper case, '\\' separators,
 * ";1" version suffix dropped, "." and ".." handled. */
static void make_path(const char *name, char *out, int max)
{
    char tmp[512], *seg, *p;
    int n = 0;
    out[0] = 0;
    if (name[0] == '\\' || name[0] == '/') tmp[0] = 0;
    else { strncpy(tmp, s_cwd, sizeof tmp - 1); tmp[sizeof tmp - 1] = 0; }
    n = (int)strlen(tmp);
    if (n && tmp[n - 1] != '\\') { tmp[n++] = '\\'; tmp[n] = 0; }
    strncat(tmp, name, sizeof tmp - strlen(tmp) - 1);
    for (seg = tmp; *seg; seg++) {
        if (*seg == '/') *seg = '\\';
        if (*seg >= 'a' && *seg <= 'z') *seg = (char)(*seg - 'a' + 'A');
        if (*seg == ';') { *seg = 0; break; }
    }
    /* normalise segments (no strtok_r: not available on every compiler) */
    for (p = tmp; *p; ) {
        while (*p == '\\') p++;
        if (!*p) break;
        seg = p;
        while (*p && *p != '\\') p++;
        if (*p) *p++ = 0;
        if (!strcmp(seg, ".")) continue;
        if (!strcmp(seg, "..")) { char *q = strrchr(out, '\\'); if (q) *q = 0; else out[0] = 0; continue; }
        if (out[0]) strncat(out, "\\", max - strlen(out) - 1);
        strncat(out, seg, max - strlen(out) - 1);
    }
}

/* Shinobi reaches its file-system driver through a table of 26 function pointers
 * (original at 8C0E957C, 32 slots; current one at *8C0F2BD0) via one small wrapper per slot.
 * Some wrappers are native already; for the rest, a native driver table is
 * installed so every slot lands here. Slots not yet understood report and stop. */
#define DRV_PTR       GA_GDFS_DRV_PTR
#define DRV_TABLE     0x8C001A00u      /* after the handles */
#define DRV_STUBS     0x8C001B00u      /* fake code addresses, one per slot */
#define DRV_SLOTS     32

void n_gdfs_change_dir(Sh4Ctx *c);
void n_gdfs_size_by_name(Sh4Ctx *c);
void n_gdFsOpen(Sh4Ctx *c);

static void gdfs_set_dir(Sh4Ctx *c);
static const char *dirrec_path(uint32_t rec);

static uint32_t s_drv_err, s_err_func, s_err_obj;

static void drv_slot(Sh4Ctx *c, int slot)
{
    switch (slot * 4) {
    case 28: s_drv_err = R(4); R(0) = 1; break;   /* set the driver error code */
    case 92: R(0) = 0; break;                     /* a no-argument drive command (cmd 14), e.g. before
                                                     Snack Hunter's ADX streams: no drive, so done */
    case 80: R(0) = s_drv_err; break;             /* get it */
    case 120:                                     /* gdFsEntryErrFuncAll(func, obj): reads never fail, */
        s_err_func = R(4); s_err_obj = R(5);      /* so the callback is kept but never called */
        (void)s_err_func; (void)s_err_obj;
        R(0) = 0; break;
    case 12: R(0) = 0; break;                 /* driver init */
    case 16: R(0) = 0; break;                 /* mount: read TOC, volume descriptor, root dir */
    case 24: R(0) = 0; break;                 /* driver finish */
    case 36: n_gdfs_change_dir(c); break;     /* gdFsLoadDir */
    case 40: n_gdfs_change_dir(c); break;     /* same entry in the original */
    case 44: gdfs_set_dir(c); break;
    case 76: R(0) = 0; break;                 /* gdFsExecServer: reads already complete at once */
    case 124: R(0) = 0; break;                /* disc tray opened? never: there is no tray */
    case 48: n_gdfs_size_by_name(c); break;
    case 64: n_gdFsOpen(c); break;
    default: sh4_report("gdfs driver slot (offset, r4)", (uint32_t)slot * 4u, R(4)); break;
    }
}

#define DRV_STUB(n) static void SH4_CALL drv_##n(Sh4Ctx *c) { drv_slot(c, n); }
DRV_STUB(0)  DRV_STUB(1)  DRV_STUB(2)  DRV_STUB(3)  DRV_STUB(4)  DRV_STUB(5)  DRV_STUB(6)
DRV_STUB(7)  DRV_STUB(8)  DRV_STUB(9)  DRV_STUB(10) DRV_STUB(11) DRV_STUB(12) DRV_STUB(13)
DRV_STUB(14) DRV_STUB(15) DRV_STUB(16) DRV_STUB(17) DRV_STUB(18) DRV_STUB(19) DRV_STUB(20)
DRV_STUB(21) DRV_STUB(22) DRV_STUB(23) DRV_STUB(24) DRV_STUB(25) DRV_STUB(26) DRV_STUB(27)
DRV_STUB(28) DRV_STUB(29) DRV_STUB(30) DRV_STUB(31)
static Sh4Fn const s_drv_fns[DRV_SLOTS] = {
    drv_0, drv_1, drv_2, drv_3, drv_4, drv_5, drv_6, drv_7, drv_8, drv_9, drv_10, drv_11, drv_12,
    drv_13, drv_14, drv_15, drv_16, drv_17, drv_18, drv_19, drv_20, drv_21, drv_22, drv_23, drv_24, drv_25,
    drv_26, drv_27, drv_28, drv_29, drv_30, drv_31
};

static void install_driver(void)
{
    static int registered;
    int i;
    for (i = 0; i < DRV_SLOTS; i++) {
        WR32(DRV_TABLE + 4u * (uint32_t)i, DRV_STUBS + 4u * (uint32_t)i);
        if (!registered) sh4_register_native(DRV_STUBS + 4u * (uint32_t)i, s_drv_fns[i]);
    }
    registered = 1;
    WR32(DRV_PTR, DRV_TABLE);
}

static void patches_close(int slot);

/* 8C02F994: file system init (driver set-up, drive init). Native: forget open files,
 * install the native driver table. */
void n_gdfs_init(Sh4Ctx *c)
{
    int i;
    install_driver();
    for (i = 0; i < MAX_HANDLES; i++) {
        if (RD16(slot_addr(i) + 76)) { patches_close(i); plat_file_close(s_fd[i]); }
        WR16(slot_addr(i) + 76, 0);
    }
    s_cwd[0] = 0;
    R(0) = 0;
}


/* ---- Xbox replacement textures inside PVM archives (README §7.1, §7.2) ----------
 * Most of the game's textures come in PVM archives (COMMON.PVM holds the font, the
 * controller and VMU icons, ...). When a PVM is opened, each texture entry whose name
 * has a replacement - <the PVM's directory>\<NAME>.PVR in the platform's replacement
 * folders (D:\data\xbox, D:\data\xbox\en for English) - with the same format and size
 * is spliced in: reads of that entry's pixel data return the replacement's bytes. */
#define MAX_PATCH 8
typedef struct { long start, len; int fd; long roff; } TexPatch;
static TexPatch s_patch[MAX_HANDLES][MAX_PATCH];
static int s_npatch[MAX_HANDLES];

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

/* Position of the PVRT chunk at or after pos (skipping GBIX); -1 if none. */
static long pvrt_at(int fd, long pos, uint8_t hdr[16])
{
    if (plat_file_read(fd, pos, hdr, 16) != 16) return -1;
    if (!memcmp(hdr, "GBIX", 4)) { pos += 8 + (long)le32(hdr + 4); if (plat_file_read(fd, pos, hdr, 16) != 16) return -1; }
    return memcmp(hdr, "PVRT", 4) ? -1 : pos;
}
static void pvm_patches(int slot, int fd, const char *path)
{
    uint8_t h[16], names[4096];
    uint32_t hs, i;
    uint16_t flags, n, es;
    long pos;
    char dir[256];
    const char *slash;
    size_t len = strlen(path);
    s_npatch[slot] = 0;
    if (len < 4 || strcmp(path + len - 4, ".PVM")) return;
    if (plat_file_read(fd, 0, h, 12) != 12 || memcmp(h, "PVMH", 4)) return;
    hs = le32(h + 4); flags = le16(h + 8); n = le16(h + 10);
    es = (uint16_t)(2 + 28 + (flags & 8 ? 2 : 0) + (flags & 4 ? 2 : 0) + (flags & 2 ? 4 : 0));
    if ((uint32_t)n * es > sizeof names || plat_file_read(fd, 12, names, (long)n * es) != (long)n * es) return;
    slash = strrchr(path, '\\');
    len = slash ? (size_t)(slash - path) : 0;
    if (len >= sizeof dir - 40) return;
    memcpy(dir, path, len); dir[len] = 0;
    pos = 8 + (long)hs;
    for (i = 0; i < n; i++) {
        uint8_t rh[16];
        char rp[300], nm[32];
        long tex = pvrt_at(fd, pos, h), rpos;
        uint32_t size;
        int rfd, k;
        if (tex < 0) return;
        size = le32(h + 4);
        memcpy(nm, names + (size_t)i * es + 2, 28); nm[28] = 0;
        for (k = 0; nm[k]; k++) if (nm[k] >= 'a' && nm[k] <= 'z') nm[k] = (char)(nm[k] - 32);
        rp[0] = 0;
        if (len) { strcpy(rp, dir); strcat(rp, "\\"); }
        strcat(rp, nm); strcat(rp, ".PVR");
        rfd = plat_file_open_override(rp);
        if (rfd >= 0) {
            rpos = pvrt_at(rfd, 0, rh);
            /* same format and dimensions; the disc copy may carry a few bytes of padding more */
            if (rpos >= 0 && !memcmp(rh + 8, h + 8, 8) && le32(rh + 4) <= size && s_npatch[slot] < MAX_PATCH) {
                TexPatch *t = &s_patch[slot][s_npatch[slot]++];
                t->start = tex + 16; t->len = (long)le32(rh + 4) - 8; t->fd = rfd; t->roff = rpos + 16;
            } else plat_file_close(rfd);
        }
        pos = tex + 8 + (long)size;
    }
}
static long patched_read(int slot, int fd, long off, uint8_t *dst, long n)
{
    long got = plat_file_read(fd, off, dst, n);
    int k;
    for (k = 0; k < s_npatch[slot]; k++) {
        const TexPatch *t = &s_patch[slot][k];
        long a = off > t->start ? off : t->start, b = off + n < t->start + t->len ? off + n : t->start + t->len;
        if (a < b) plat_file_read(t->fd, t->roff + (a - t->start), dst + (a - off), b - a);
    }
    return got;
}
static void patches_close(int slot)
{
    int k;
    for (k = 0; k < s_npatch[slot]; k++) plat_file_close(s_patch[slot][k].fd);
    s_npatch[slot] = 0;
}

/* 8C02FA68 gdFsOpen(const char *fname, GDFS_DIRREC dir) -> handle or NULL.
 * With a directory record, relative names resolve against the directory loaded into
 * it; otherwise against the current directory. */
void n_gdFsOpen(Sh4Ctx *c)
{
    char name[256], path[512];
    int i, fd;
    uint32_t h;
    long size;
    if (!R(4)) { R(0) = 0; return; }
    guest_str(R(4), name, sizeof name);
    if (R(5) && dirrec_path(R(5))) {
        char save[sizeof s_cwd];
        strcpy(save, s_cwd);
        strncpy(s_cwd, dirrec_path(R(5)), sizeof s_cwd - 1);
        make_path(name, path, sizeof path);
        strcpy(s_cwd, save);
    } else make_path(name, path, sizeof path);
    for (i = 0; i < MAX_HANDLES && RD16(slot_addr(i) + 76); i++) {}
    if (i == MAX_HANDLES) { R(0) = 0; return; }
    fd = plat_file_open(path);
    if (fd < 0) { R(0) = 0; return; }
    size = plat_file_size(fd);
    s_fd[i] = fd;
    pvm_patches(i, fd, path);
    h = slot_addr(i);
    memset(SH4_RAMP(h), 0, HANDLE_SIZE);
    WR32(h + 12, (uint32_t)size);
    WR32(h + 16, (uint32_t)((size + SECTOR - 1) / SECTOR));
    WR32(h + 20, 0);
    WR32(h + 24, 0);
    WR16(h + 76, 1);
    WR16(h + 80, ST_IDLE);
    R(0) = h;
}

/* 8C02F170 gdFsClose(GDFS gdfs) */
void n_gdFsClose(Sh4Ctx *c)
{
    int i = slot_of(R(4));
    if (i >= 0) { patches_close(i); plat_file_close(s_fd[i]); WR16(R(4) + 76, 0); }
}

/* Directory records (GDFS_DIRREC) made by the game with gdFsCreateDirhn: natively a
 * record only remembers which directory was loaded into it. Header fields kept as
 * the original sets them: +0 entry count, +4 capacity, +8 reserved. */
#define MAX_DIRRECS 64
static struct { uint32_t addr; char path[256]; } s_dirrec[MAX_DIRRECS];

static const char *dirrec_path(uint32_t rec)
{
    int i;
    for (i = 0; i < MAX_DIRRECS; i++) if (s_dirrec[i].addr == rec) return s_dirrec[i].path;
    return 0;
}

/* 8C02FA10 gdFsLoadDir(const char *dirname, GDFS_DIRREC rec) -> 0 on success.
 * With rec == 0 the current directory is changed (this is also how gdFsChangeDir,
 * 8C02F158, arrives). Names resolve against the current directory, or the root if
 * they start with a separator. */
void n_gdfs_change_dir(Sh4Ctx *c)
{
    char name[256], path[512];
    uint32_t rec = R(5);
    int i, free_i = -1;
    if (!R(4)) { R(0) = ERR_NOTFOUND; return; }
    guest_str(R(4), name, sizeof name);
    make_path(name, path, sizeof path);
    if (path[0] && !plat_dir_exists(path)) { R(0) = ERR_NOTFOUND; return; }
    if (!rec) {
        strncpy(s_cwd, path, sizeof s_cwd - 1);
        s_cwd[sizeof s_cwd - 1] = 0;
        R(0) = 0;
        return;
    }
    for (i = 0; i < MAX_DIRRECS; i++) {
        if (s_dirrec[i].addr == rec) { free_i = i; break; }
        if (!s_dirrec[i].addr && free_i < 0) free_i = i;
    }
    if (free_i < 0) { sh4_report("gdfs: too many directory records", rec, 0); return; }
    s_dirrec[free_i].addr = rec;
    strncpy(s_dirrec[free_i].path, path, sizeof s_dirrec[free_i].path - 1);
    s_dirrec[free_i].path[sizeof s_dirrec[free_i].path - 1] = 0;
    if (RD32(rec + 4) && !RD32(rec)) WR32(rec, 1);     /* "loaded": non-empty */
    R(0) = 0;
}

/* Driver slot +44 gdFsSetDir(GDFS_DIRREC rec): make a loaded record current. */
static void gdfs_set_dir(Sh4Ctx *c)
{
    const char *p = dirrec_path(R(4));
    if (!p) { R(0) = ERR_NOTFOUND; return; }
    strncpy(s_cwd, p, sizeof s_cwd - 1);
    s_cwd[sizeof s_cwd - 1] = 0;
    R(0) = 0;
}

/* 8C02FA52 (driver slot +48) look a name up: (const char *fname, GDFS_DIRINFO *info)
 * -> 0, or -8 if not found. The record: +0 start sector (FAD), +4 size in bytes,
 * +8 ISO 9660 flags (2 = directory). There are no sectors here: each name gets a
 * stand-in FAD (FAD_BASE + its index in s_fadname), so a later open by FAD can be
 * mapped back to the file. */
#define FAD_BASE  0x00100000u
#define MAX_FADS  1024
static char *s_fadname[MAX_FADS];
static int   s_nfads;
static uint32_t fad_for(const char *path)
{
    int i;
    for (i = 0; i < s_nfads; i++) if (!strcmp(s_fadname[i], path)) return FAD_BASE + (uint32_t)i;
    if (s_nfads == MAX_FADS) return FAD_BASE + MAX_FADS;
    s_fadname[s_nfads] = (char *)malloc(strlen(path) + 1);
    if (!s_fadname[s_nfads]) return FAD_BASE + MAX_FADS;
    strcpy(s_fadname[s_nfads], path);
    return FAD_BASE + (uint32_t)s_nfads++;
}
const char *gdfs_fad_path(uint32_t fad)
{
    return (fad >= FAD_BASE && fad - FAD_BASE < (uint32_t)s_nfads) ? s_fadname[fad - FAD_BASE] : 0;
}
void n_gdfs_size_by_name(Sh4Ctx *c)
{
    char name[256], path[512];
    int fd;
    if (!R(4)) { R(0) = ERR_NOTFOUND; return; }
    guest_str(R(4), name, sizeof name);
    make_path(name, path, sizeof path);
    if (path[0] && plat_dir_exists(path)) {
        WR32(R(5), fad_for(path)); WR32(R(5) + 4, SECTOR); WR8(R(5) + 8, 2);
        R(0) = 0;
        return;
    }
    fd = plat_file_open(path);
    if (fd < 0) { R(0) = ERR_NOTFOUND; return; }
    WR32(R(5), fad_for(path));
    WR32(R(5) + 4, (uint32_t)plat_file_size(fd));
    WR8(R(5) + 8, 0);
    plat_file_close(fd);
    R(0) = 0;
}

/* 8C02F1A8 gdFsGetFileSize(gdfs, Sint32 *bytes) -> TRUE/FALSE */
void n_gdFsGetFileSize(Sh4Ctx *c)
{
    if (slot_of(R(4)) < 0) { R(0) = 0; return; }
    WR32(R(5), RD32(R(4) + 12));
    R(0) = 1;
}

/* 8C02F1C2 gdFsGetFileSctSize(gdfs, Sint32 *sectors) -> TRUE/FALSE */
void n_gdFsGetFileSctSize(Sh4Ctx *c)
{
    if (slot_of(R(4)) < 0) { R(0) = 0; return; }
    WR32(R(5), RD32(R(4) + 16));
    R(0) = 1;
}

/* 8C02F1F6 gdFsSeek(gdfs, Sint32 offset_sectors, Sint32 origin 0 set/1 cur/2 end) -> 0 */
void n_gdFsSeek(Sh4Ctx *c)
{
    uint32_t h = R(4);
    int32_t pos;
    if (slot_of(h) < 0) { R(0) = ERR_NOHANDLE; return; }
    switch (R(6)) {
    case 0:  pos = (int32_t)R(5); break;
    case 1:  pos = (int32_t)RD32(h + 20) + (int32_t)R(5); break;
    default: pos = (int32_t)RD32(h + 16) + (int32_t)R(5); break;
    }
    if (pos < 0) pos = 0;
    WR32(h + 20, (uint32_t)pos);
    R(0) = 0;
}

/* 8C02F242 gdFsTell(gdfs) -> position in sectors */
void n_gdFsTell(Sh4Ctx *c)
{
    R(0) = slot_of(R(4)) < 0 ? 0 : RD32(R(4) + 20);
}

/* Read nsct sectors at the current position into guest memory; returns sectors read. */
static int32_t read_sectors(uint32_t h, int32_t nsct, uint32_t buf)
{
    int i = slot_of(h);
    int32_t pos, total, n;
    long off, want, got;
    if (i < 0 || nsct < 0) return -1;
    pos = (int32_t)RD32(h + 20);
    total = (int32_t)RD32(h + 16);
    n = nsct;
    if (pos + n > total) n = total - pos;
    if (n < 0) n = 0;
    off = (long)pos * SECTOR;
    want = (long)n * SECTOR;
    if (SH4_IS_RAM(buf) && SH4_IS_RAM(buf + (uint32_t)want - 1) &&
        ((buf & 0xFFFFFFu) + (uint32_t)want) <= 0x1000000u) {
        uint8_t *dst = SH4_RAMP(buf);
        got = patched_read(i, s_fd[i], off, dst, want);
        if (got < want) memset(dst + got, 0, (size_t)(want - got));   /* tail of the last sector */
    } else {
        uint8_t tmp[SECTOR];
        long k, done = 0;
        while (done < want) {
            long chunk = want - done < SECTOR ? want - done : SECTOR;
            got = patched_read(i, s_fd[i], off + done, tmp, chunk);
            if (got < chunk) memset(tmp + (got > 0 ? got : 0), 0, (size_t)(chunk - (got > 0 ? got : 0)));
            for (k = 0; k < chunk; k++) WR8(buf + (uint32_t)(done + k), tmp[k]);
            done += chunk;
        }
    }
    WR32(h + 20, (uint32_t)(pos + n));
    WR32(h + 24, (uint32_t)n);
    WR16(h + 80, ST_COMPLETE);
    return n;
}

/* 8C02F29A gdFsRead(gdfs, nsct, buf): synchronous read -> 0 (GDD_ERR_OK) */
void n_gdFsRead(Sh4Ctx *c)
{
    R(0) = read_sectors(R(4), (int32_t)R(5), R(6)) < 0 ? ERR_NOHANDLE : 0;
}

/* 8C02F400 gdFsReqRd32(gdfs, nsct, buf): asynchronous read request -> sectors
 * requested (>= 0) or an error. Completes immediately: status becomes COMPLETE. */
void n_gdFsReqRd32(Sh4Ctx *c)
{
    int32_t n = read_sectors(R(4), (int32_t)R(5), R(6));
    R(0) = n < 0 ? ERR_NOHANDLE : (uint32_t)n;
}

/* 8C02F720 gdFsGetStat(gdfs) -> status, -10 for a bad handle */
void n_gdFsGetStat(Sh4Ctx *c)
{
    R(0) = slot_of(R(4)) < 0 ? ERR_NOHANDLE : RD16(R(4) + 80);
}

/* 8C02F738 sectors transferred by the current/last request */
void n_gdfs_get_num_tr(Sh4Ctx *c)
{
    R(0) = slot_of(R(4)) < 0 ? 0 : RD32(R(4) + 24);
}

/* 8C02F74E stop a transfer: nothing is ever in flight, back to idle */
void n_gdfs_stop_tr(Sh4Ctx *c)
{
    if (slot_of(R(4)) >= 0) WR16(R(4) + 80, ST_IDLE);
    R(0) = 0;
}
