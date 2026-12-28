/* platform.h - what the native SDK layer needs from the host platform (README §5.4, §5.5).
 * Implemented by main.cpp on the Xbox and by tests/host_main.c on the PC test host. */
#ifndef PLATFORM_H
#define PLATFORM_H
#ifdef __cplusplus
extern "C" {
#endif

void plat_idle(void);                                /* the guest is only waiting: let others run a moment */
void plat_wait_vblank(void);      /* block until the next vertical blank */
unsigned long plat_rtc_seconds(void);   /* local time, seconds since 1950-01-01 (Dreamcast RTC format) */

/* Disc files. Paths are relative to the data root (the extracted disc:
 * D:\data\disc on the Xbox), upper case, '\\' separated, no ";1". */
int  plat_file_open(const char *path);                 /* handle >= 0, or -1 */
int  plat_file_open_override(const char *path);        /* only from the Xbox replacement folders, or -1 */
long plat_file_size(int h);
long plat_file_read(int h, long offset, void *dst, long n);   /* bytes read */
void plat_file_close(int h);
int  plat_dir_exists(const char *path);

/* Controller state in Dreamcast terms (README §5.6.1). Buttons are active high here:
 * C 0x01, B 0x02, A 0x04, Start 0x08, Up 0x10, Down 0x20, Left 0x40, Right 0x80,
 * Z 0x100, Y 0x200, X 0x400, D 0x800 (second pad bits up to 0x8000). Stick and
 * triggers 0-255, stick centre 0x80. */
typedef struct { unsigned short buttons; unsigned char ltrig, rtrig, x, y; } PlatPad;
void plat_pad_read(int port, PlatPad *out);

/* Fibers: each guest thread of Shinobi's thread library runs on its own host stack
 * (README §5.3). Win32-style: the calling thread becomes a fiber on first use. */
typedef void *plat_fiber;
plat_fiber plat_fiber_self(void);                                   /* the running fiber */
plat_fiber plat_fiber_create(void (*fn)(void *), void *arg);        /* not started until switched to */
void       plat_fiber_switch(plat_fiber to);
void       plat_fiber_delete(plat_fiber f);                         /* one that is not running */

/* Save storage (README §5.6.2): named blobs (the VMU image, ...) kept on the Xbox
 * hard disk or a memory unit. load returns the bytes read (-1 if there is none). */
long plat_save_load(const char *name, void *buf, long size);
void plat_save_store(const char *name, const void *buf, long size);
int  plat_save_on_mu(void);
int  plat_language_english(void);               /* console language isn't Japanese: English text (README §7.2) */                     /* saves go to a memory unit (else the hard disk) */

/* Audio (README §5.7). The platform runs an audio thread that pulls the mix from
 * the SDK layer; the lock keeps the guest's port calls and the mixer apart. */
void plat_audio_lock(void);
void plat_audio_unlock(void);
/* provided by the SDK layer (sdk/mwsnd.c): */
void snd_mixer_attach(void);                    /* call once before the first snd_mix */
void snd_mix(short *out, int frames);           /* 44,100 Hz, stereo interleaved */

#ifdef __cplusplus
}
#endif
#endif
