/* sdk.h - entry points of the native SDK layer used by the platform code. */
#ifndef SDK_H
#define SDK_H
#ifdef __cplusplus
extern "C" {
#endif

/* Call once after sh4_init(): installs the native BIOS (syscall vectors) and
 * anything else the native layer needs before the game starts. */
void sdk_init(void);

#ifdef __cplusplus
}
#endif
#endif
