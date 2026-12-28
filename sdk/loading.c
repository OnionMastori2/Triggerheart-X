/* loading.c - loading that doesn't give up at the first failure.
 *
 * At start-up the game loads the indexes of its two sound archives with CRI's
 * ADXF_LoadPartition and, if that fails even once, leaves for the Dreamcast's system
 * menu. One bad disc read is enough. Here a failed load is repeated a few times, and CRI's
 * error message is kept so the stop screen can show it.
 */
#include <string.h>
#include "sh4rt.h"
#include "platform.h"

static char s_msg[80];
static unsigned s_retries;

const char *loading_last_error(void) { return s_msg; }
unsigned loading_retries(void) { return s_retries; }

void h_cri_error(Sh4Ctx *c, Sh4Fn original)
{
    if (SH4_IS_RAM(R(4))) { strncpy(s_msg, (const char *)SH4_RAMP(R(4)), sizeof s_msg - 1); s_msg[sizeof s_msg - 1] = 0; }
    original(c);
}

/* ADXF_LoadPartition(ptid r4, fname r5, buffer r6, nfile r7) -> 0, or negative on failure */
void h_load_partition(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t a4 = R(4), a5 = R(5), a6 = R(6), a7 = R(7), pr = c->pr;
    int i, k;
    for (i = 0; ; i++) {
        R(4) = a4; R(5) = a5; R(6) = a6; R(7) = a7; c->pr = pr;
        original(c);
        if (R(0) == 0 || i >= 10) return;
        s_retries++;
        for (k = 0; k < 6; k++) plat_wait_vblank();      /* a tenth of a second, then again */
    }
}

/* CRI's step for one disc stream (8C04C384). The game's loading loops call it, and so does
 * the vertical blank interrupt. It isn't safe to enter twice: it takes the free part of the
 * stream's buffer, notes the address and size in the stream, then asks for the read. If the
 * interrupt comes in between, the nested call finds no free space and notes size 0; back in
 * the first call nothing is read, the buffer is never given back and the load never ends
 * (seen as "the game gave up loading" at start-up). On the Dreamcast that window is about a
 * microsecond; here interrupts are taken at function entries, so it is easily hit. Hold
 * them off for the length of the step: one that comes in is taken right after. */
void h_adxstm_exec(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t mask = sh4_get_sr(c) & 0xF0u;
    sh4_set_sr(c, sh4_get_sr(c) | 0xF0u);
    original(c);
    sh4_set_sr(c, (sh4_get_sr(c) & ~0xF0u) | mask);
}
