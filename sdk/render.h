/* render.h - TA lists to draw calls (README §5.5).
 *
 * The shared part of the renderer: each frame's TA lists (sdk/ta.c) become strips
 * of pre-transformed vertices with the render state of their global parameters,
 * and textures are decoded from VRAM into a cache. A back-end draws the result:
 * Direct3D 8 on the Xbox (main.cpp), a software rasteriser on the test host
 * (tests/soft_raster.c). */
#ifndef RENDER_H
#define RENDER_H
#include <stdint.h>
#include "ta.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float x, y, z, rhw;     /* screen position, depth for the back-end (0 near .. 1 far), 1/w */
    uint32_t color, spec;   /* base and offset colour, ARGB8888; spec alpha = 255 - fog factor (D3D vertex fog) */
    float u, v;
} RVertex;

enum { RB_ZERO, RB_ONE, RB_OTHER, RB_INV_OTHER, RB_SRC_ALPHA, RB_INV_SRC_ALPHA, RB_DST_ALPHA, RB_INV_DST_ALPHA };
enum { RZ_NEVER, RZ_LESS, RZ_EQUAL, RZ_LEQUAL, RZ_GREATER, RZ_NOTEQUAL, RZ_GEQUAL, RZ_ALWAYS };  /* on the back-end's z */
enum { RS_DECAL, RS_MODULATE, RS_DECAL_ALPHA, RS_MODULATE_ALPHA };

typedef struct {
    int list;               /* TA_OPAQUE, TA_PUNCH, TA_TRANS */
    int first, count;       /* triangle strip in RFrame.v */
    void *tex;              /* back-end texture, or NULL */
    uint8_t blend_src, blend_dst, zfunc, zwrite, cull;
    uint8_t shading, use_alpha, ignore_tex_alpha, offset, filter;
    uint8_t clamp_u, clamp_v, flip_u, flip_v;
    uint8_t alpha_test;     /* discard texels with alpha below this (0 = off) */
    uint8_t fog;            /* blend toward fog_color by the vertices' fog factor (spec alpha: 255 none, 0 full) */
    uint32_t fog_color;     /* RGB */
    unsigned gid;           /* the same number: the same state */
} RStrip;

typedef struct {
    RVertex *v; int nv;
    RStrip  *s; int ns;
    uint32_t clear_color;   /* background */
    uint8_t  alpha_ref;     /* punch-through reference */
} RFrame;

/* Back-end texture hooks: make a texture from w*h texels; release one. */
typedef struct {
    /* px: w*h texels, row-major, in the format `store` says (the precision the source
     * has): RTEX_8888 32 bits each, the others 16. */
    void *(*create)(int w, int h, const void *px, int store);
    void  (*destroy)(void *tex);
} RTexHooks;

enum { RTEX_8888, RTEX_1555, RTEX_565, RTEX_4444 };
void render_init(const RTexHooks *hooks);
const RFrame *render_build(const TaFrame *ta);   /* valid until the next call */

/* Statistics of the last render_build. */
typedef struct {
    unsigned groups;                      /* runs of strips with one state (draw calls), opaque and translucent */
    unsigned strips, verts, clipped, textures_used, textures_decoded, cache_entries;
    unsigned long frame_bytes;            /* textures this frame draws with */
    unsigned long cache_bytes;            /* back-end texture memory held by the cache */
    unsigned evictions, create_failures;  /* running totals */
} RStats;
const RStats *render_stats(void);
void render_set_tex_budget(unsigned long bytes);
unsigned long render_trim(unsigned long bytes);   /* free cached textures (memory is short elsewhere) */

/* Render to texture: the PowerVR draws into VRAM, and games use the result as a
 * texture (here: the camera's "best shot" photos). When FB_W_SOF1 targets the
 * texture area (bit 24), the back-end renders the frame as usual without showing
 * it, reads back the clip rectangle (*w x *h from the screen's top left) and passes
 * it to render_rtt_store, which converts it to the game's pixel format (FB_W_CTRL)
 * and writes it to VRAM at FB_W_SOF1 with the game's line stride. */
int  render_rtt(int *w, int *h);                      /* 1 if this render targets a texture */
void render_rtt_store(const uint32_t *argb, int pitch_px, int w, int h);   /* default 24 MB */

#ifdef __cplusplus
}
#endif
#endif
