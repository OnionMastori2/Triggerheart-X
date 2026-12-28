/* sound.c - native sound layer (README §5.4).
 *
 * The game's sound library is CRI's Manatee driver: an SH-4 side (sd*, mwSnd*) that
 * loads MANATEE.DRV into sound RAM, starts the ARM7 and talks to it through command
 * blocks in sound RAM. Nothing of the ARM7 side runs here. Until the native mixer is
 * written, the entry points the game reaches are silent stubs that report success,
 * so the rest of the game can be brought up. Each stub lists what the original does.
 */
#include "sh4rt.h"

/* 8C0442F8 sdDrvInit(driver image): checks the "SDRV" header and version, copies the
 * driver into sound RAM by G2 DMA, releases the ARM7 and waits for it to report ready.
 * Returns 0 on success, an error code (0x01070103 etc.) otherwise.
 * Stub: success, no driver. */
void n_sdDrvInit(Sh4Ctx *c)
{
    R(0) = 0;
}
