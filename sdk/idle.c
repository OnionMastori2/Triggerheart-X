/* idle.c - Ninja's frame wait (8C01FE3E) calls the user callback 7 in a tight loop until a
 * frame buffer is free. The game has nothing to do then; rest instead of spinning. */
#include "platform.h"
#include "sh4rt.h"
void h_callback(Sh4Ctx *c, Sh4Fn original)
{
    uint32_t n = R(4);
    original(c);
    if (n == 7) plat_idle();
}
