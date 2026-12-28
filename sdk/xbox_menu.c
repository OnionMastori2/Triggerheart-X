/* xbox_menu.c - the button config screen in Xbox order.
 *
 * The game lists A, B, C, X, Y, Z, L, R. C and Z are the Black and White buttons here
 * and belong after the triggers: A, B, X, Y, L, R, Black, White. Each row reads and
 * writes one button's role through its own small function (8C0C80D0.., 8C0C8170..), so
 * while the screen (8C1870B0) runs those are redirected to the button the row now shows,
 * and the label and help tables are put in the same order once at start-up. Roles stay
 * stored per button: gameplay, defaults and save files are unchanged.
 */
#include "sh4rt.h"

#define LABELS 0x8C1CE158u      /* 8 pointers */
#define HELPS  0x8C1CE180u      /* 8 x 3 pointers */

static const int s_row[8] = { 0, 1, 3, 4, 6, 7, 2, 5 };     /* row -> button (A B C X Y Z L R) */
static int s_in_config;

void xbox_menu_init(void)
{
    uint32_t label[8], help[24];
    int i, k;
    for (i = 0; i < 8; i++) label[i] = RD32(LABELS + 4u * (uint32_t)i);
    for (i = 0; i < 24; i++) help[i] = RD32(HELPS + 4u * (uint32_t)i);
    for (i = 0; i < 8; i++) {
        WR32(LABELS + 4u * (uint32_t)i, label[s_row[i]]);
        for (k = 0; k < 3; k++) WR32(HELPS + 4u * (uint32_t)(3 * i + k), help[3 * s_row[i] + k]);
    }
}

void h_config_screen(Sh4Ctx *c, Sh4Fn original)
{
    s_in_config = 1;
    original(c);
    s_in_config = 0;
}

void SH4_CALL f_8C0C80D0_orig(Sh4Ctx *c);
void SH4_CALL f_8C0C80E4_orig(Sh4Ctx *c);
void SH4_CALL f_8C0C80F8_orig(Sh4Ctx *c);
void SH4_CALL f_8C0C810C_orig(Sh4Ctx *c);
void SH4_CALL f_8C0C8120_orig(Sh4Ctx *c);
void SH4_CALL f_8C0C8134_orig(Sh4Ctx *c);
void SH4_CALL f_8C0C8148_orig(Sh4Ctx *c);
void SH4_CALL f_8C0C815C_orig(Sh4Ctx *c);
void SH4_CALL f_8C0C8170_orig(Sh4Ctx *c);
void SH4_CALL f_8C0C8184_orig(Sh4Ctx *c);
void SH4_CALL f_8C0C8198_orig(Sh4Ctx *c);
void SH4_CALL f_8C0C81AC_orig(Sh4Ctx *c);
void SH4_CALL f_8C0C81C0_orig(Sh4Ctx *c);
void SH4_CALL f_8C0C81D4_orig(Sh4Ctx *c);
void SH4_CALL f_8C0C81E8_orig(Sh4Ctx *c);
void SH4_CALL f_8C0C81FC_orig(Sh4Ctx *c);
static const Sh4Fn s_get[8] = { f_8C0C80D0_orig, f_8C0C80E4_orig, f_8C0C80F8_orig, f_8C0C810C_orig, f_8C0C8120_orig, f_8C0C8134_orig, f_8C0C8148_orig, f_8C0C815C_orig };
static const Sh4Fn s_set[8] = { f_8C0C8170_orig, f_8C0C8184_orig, f_8C0C8198_orig, f_8C0C81AC_orig, f_8C0C81C0_orig, f_8C0C81D4_orig, f_8C0C81E8_orig, f_8C0C81FC_orig };

#define ROLE(i) \
    void h_role_get##i(Sh4Ctx *c, Sh4Fn original) { (s_in_config ? s_get[s_row[i]] : original)(c); } \
    void h_role_set##i(Sh4Ctx *c, Sh4Fn original) { (s_in_config ? s_set[s_row[i]] : original)(c); }
ROLE(0) ROLE(1) ROLE(2) ROLE(3) ROLE(4) ROLE(5) ROLE(6) ROLE(7)
