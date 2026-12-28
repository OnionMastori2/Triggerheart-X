/* ta.h - decoded PowerVR TA display lists (README §5.5).
 * The TA parser collects what Ninja2/KAMUI2 send to the TA FIFO into per-frame
 * lists of triangle strips; the renderer draws them with D3D. */
#ifndef TA_H
#define TA_H
#include <stdint.h>

enum { TA_OPAQUE = 0, TA_OPAQUE_MOD = 1, TA_TRANS = 2, TA_TRANS_MOD = 3, TA_PUNCH = 4, TA_LISTS = 5 };

/* Same layout as RVertex (sdk/render.h): render_build turns these into the back-end's
 * vertices in place, so a frame's vertices exist only once (Triggerheart's intro sends
 * ~104,000 a frame, and the console has 64 MB). */
typedef struct {
    float x, y, z, pad;     /* screen x, y; z = 1/w */
    uint32_t base, offset;  /* ARGB8888 */
    float u, v;
} TaVertex;

typedef struct {
    uint32_t pcw, isp, tsp, tcw;    /* global parameter words for this strip */
    int list;                       /* TA_OPAQUE ... */
    int first, count;               /* vertex range in TaFrame.verts */
    int sprite;                     /* quad from a sprite parameter (4 verts, strip order) */
    unsigned gid;                   /* strips with the same number have the same parameter words */
} TaStrip;

#define TA_MAX_VERTS  120000   /* peak seen: 108,322 vertices in 22,979 strips (intro particles) */
#define TA_MAX_STRIPS 24576
#define TA_MAX_MODTRI 2048

typedef struct {
    TaVertex verts[TA_MAX_VERTS + 4];    /* + the background plane */
    TaStrip  strips[TA_MAX_STRIPS];
    float    modtri[TA_MAX_MODTRI][9];   /* modifier-volume triangles (x,y,z x3) */
    int      modlist[TA_MAX_MODTRI];     /* TA_OPAQUE_MOD or TA_TRANS_MOD */
    int nverts, nstrips, nmodtri;
    /* statistics */
    unsigned blocks, globals, vertices, strips_per_list[TA_LISTS], dropped, unsupported, lists_ended;
} TaFrame;

#ifdef __cplusplus
extern "C" {
#endif
void ta_input(const uint32_t *blk);     /* one 32-byte block from the TA FIFO */
void ta_frame_reset(void);              /* start collecting a new frame */
const TaFrame *ta_frame(void);
void ta_list_init(void);                /* TA_LIST_INIT written: the next data starts a new scene */
int  ta_scene_ready(void);              /* STARTRENDER: 1 = draw ta_frame(), 0 = nothing new, keep the picture */
/* Whole strips without going through 32-byte blocks (sdk/njfast.c). ta_direct: can strips
 * of this vertex type be added now? ta_strip_direct: room for n vertices (NULL = full).
 * ta_shade: the vertices' `base` holds the intensity as a float; make the colours. */
int  ta_direct(int vtype);
TaVertex *ta_strip_direct(int n);
void ta_strip_cancel(int n);             /* take the last one back */
void ta_shade(TaVertex *v, int n, int offset);
extern unsigned long g_scenes_dropped, g_renders_skipped;
#ifdef __cplusplus
}
#endif
#endif
