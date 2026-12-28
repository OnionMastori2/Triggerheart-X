/* kamui2.c - native replacements for KAMUI2 functions (README §5.4, §5.5). */
#include "sh4rt.h"
#include "platform.h"

/* 8C024320 kmSetBorderColor(KMUINT32 color): the colour of the area outside the
 * picture. The Xbox output has no such border, so nothing to do. Returns 0 (KMSTATUS_SUCCESS). */
void n_kmSetBorderColor(Sh4Ctx *c)
{
    R(0) = 0;
}

/* 8C028E60: KAMUI2's own wait for vertical blank (polls SPG_STATUS with a TMU0
 * timeout, like Shinobi's). Returns 0. */
void n_km_wait_vblank(Sh4Ctx *c)
{
    plat_wait_vblank();
    R(0) = 0;
}
