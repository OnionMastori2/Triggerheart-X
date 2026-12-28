/* game_addrs.h - guest addresses the native layer needs, in Triggerheart Exelica's
 * 1ST_READ.BIN (JP T-29102M V1.002). Found by tools/sh4/match_lib.py, which pairs the
 * statically linked SDK code with the same code in CCSTNVDXbox. */
#ifndef GAME_ADDRS_H
#define GAME_ADDRS_H
#define GA_SY_INTEVT_COPY  0x8C0328F8u   /* Shinobi's copy of INTEVT */
#define GA_CUR_THREAD      0x8C1A4140u   /* current thread: pointer to its context-block pointer */
#define GA_SWITCH_HOOK     0x8C205120u   /* Shinobi's thread-switch hook */
#define GA_SWITCH_ARG      0x8C03AFDCu
#define GA_LONGJMP_VAL     0x8C2350ECu
#define GA_MW_POOL         0x8C21D340u   /* MWSND port instances, 8 x 104 bytes */
#define GA_MW_IFACE        0x8C1A435Cu   /* MWSND interface table */
#define GA_GDFS_DRV_PTR    0x8C1A40D8u   /* gdFs driver table pointer */
#define GA_KM_REQ          0x8C1FFA20u
#define GA_KM_Q            0x8C1FFE6Cu
#define GA_KM_QUEUE        0x8C228E20u
#endif
