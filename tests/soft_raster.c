/* soft_raster.c - test-host back-end for sdk/render.c: a small software rasteriser
 * that draws each frame into a 640x480 buffer and can save it as a PPM, so the
 * renderer can be checked without an Xbox. Point sampling, perspective-correct
 * texture coordinates, the PowerVR shading modes, alpha test and blending. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../sdk/render.h"

#define W 640
#define H 480
static uint32_t s_fb[W * H];
static float    s_zb[W * H];

typedef struct { int w, h; uint32_t px[1]; } SoftTex;

static uint32_t widen(uint32_t p, int store)
{
    #define E(v, n) (((v) << (8 - (n))) | ((v) >> (2 * (n) - 8)))
    if (store == RTEX_565) return 0xFF000000u | E((p >> 11) & 31, 5) << 16 | E((p >> 5) & 63, 6) << 8 | E(p & 31, 5);
    if (store == RTEX_1555) return ((p >> 15) & 1 ? 0xFF000000u : 0) | E((p >> 10) & 31, 5) << 16 | E((p >> 5) & 31, 5) << 8 | E(p & 31, 5);
    return ((p >> 12) & 15) * 0x11000000u | ((p >> 8) & 15) * 0x110000u | ((p >> 4) & 15) * 0x1100u | (p & 15) * 0x11u;
    #undef E
}
static void *tex_create(int w, int h, const void *px, int store)
{
    SoftTex *t = (SoftTex *)malloc(sizeof(SoftTex) + (size_t)w * h * 4);
    const uint32_t *argb;
    int n;
    if (!t) return 0;
    t->w = w; t->h = h; argb = t->px;
    if (store == RTEX_8888) memcpy(t->px, px, (size_t)w * h * 4);
    else for (n = 0; n < w * h; n++) t->px[n] = widen(((const uint16_t *)px)[n], store);
    if (getenv("TH_DUMP_TEX")) {                 /* tex_NNN.ppm, alpha dropped */
        static int n;
        char name[32];
        FILE *fp;
        int i;
        sprintf(name, "tex_%03d.ppm", n++);
        fp = fopen(name, "wb");
        if (fp) {
            fprintf(fp, "P6\n%d %d\n255\n", w, h);
            for (i = 0; i < w * h; i++) { fputc((argb[i] >> 16) & 255, fp); fputc((argb[i] >> 8) & 255, fp); fputc(argb[i] & 255, fp); }
            fclose(fp);
        }
    }
    return t;
}
static void tex_destroy(void *t) { free(t); }

void soft_init(void)
{
    static const RTexHooks hooks = { tex_create, tex_destroy };
    render_init(&hooks);
}

static int wrap(int i, int n, int clamp, int flip)
{
    if (clamp) return i < 0 ? 0 : i >= n ? n - 1 : i;
    if (flip) { int p = ((i % (2 * n)) + 2 * n) % (2 * n); return p < n ? p : 2 * n - 1 - p; }
    return ((i % n) + n) % n;
}
static float fac(int f, int src_side, const float *s, const float *d, int ch)
{
    const float *other = src_side ? d : s;      /* "other colour": dst for the source factor, src for the dest */
    switch (f) {
    case RB_ZERO: return 0;
    case RB_ONE: return 1;
    case RB_OTHER: return other[ch];
    case RB_INV_OTHER: return 1 - other[ch];
    case RB_SRC_ALPHA: return s[3];
    case RB_INV_SRC_ALPHA: return 1 - s[3];
    case RB_DST_ALPHA: return d[3];
    default: return 1 - d[3];
    }
}
static int ztest(int f, float z, float zb)
{
    switch (f) {
    case RZ_NEVER: return 0; case RZ_LESS: return z < zb; case RZ_EQUAL: return z == zb; case RZ_LEQUAL: return z <= zb;
    case RZ_GREATER: return z > zb; case RZ_NOTEQUAL: return z != zb; case RZ_GEQUAL: return z >= zb; default: return 1;
    }
}
static void unpack(uint32_t c, float *o) { o[0] = ((c >> 16) & 255) / 255.f; o[1] = ((c >> 8) & 255) / 255.f; o[2] = (c & 255) / 255.f; o[3] = (c >> 24) / 255.f; }

static int s_dbg;
static void tri(const RFrame *f, const RStrip *s, const RVertex *a, const RVertex *b, const RVertex *c)
{
    float area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    int x0, x1, y0, y1, x, y;
    const SoftTex *t = (const SoftTex *)s->tex;
    float ca[4], cb[4], cc[4], sa[4], sb[4], sc[4];
    if (fabsf(area) < 1e-6f) return;
    unpack(a->color, ca); unpack(b->color, cb); unpack(c->color, cc);
    if (s_dbg == 1) { ca[0] = ca[1] = ca[2] = cb[0] = cb[1] = cb[2] = cc[0] = cc[1] = cc[2] = 1; }
    if (s_dbg == 2) t = 0;
    unpack(a->spec, sa); unpack(b->spec, sb); unpack(c->spec, sc);
    x0 = (int)floorf(fminf(a->x, fminf(b->x, c->x))); x1 = (int)ceilf(fmaxf(a->x, fmaxf(b->x, c->x)));
    y0 = (int)floorf(fminf(a->y, fminf(b->y, c->y))); y1 = (int)ceilf(fmaxf(a->y, fmaxf(b->y, c->y)));
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W - 1) x1 = W - 1;
    if (y1 > H - 1) y1 = H - 1;
    for (y = y0; y <= y1; y++)
        for (x = x0; x <= x1; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float w0 = ((b->x - px) * (c->y - py) - (c->x - px) * (b->y - py)) / area;
            float w1 = ((c->x - px) * (a->y - py) - (a->x - px) * (c->y - py)) / area;
            float w2 = 1 - w0 - w1, z, col[4], out[4], dst[4];
            int k;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            z = w0 * a->z + w1 * b->z + w2 * c->z;
            if (!ztest(s->zfunc, z, s_zb[y * W + x])) continue;
            for (k = 0; k < 4; k++) col[k] = w0 * ca[k] + w1 * cb[k] + w2 * cc[k];
            if (t) {
                float rhw = w0 * a->rhw + w1 * b->rhw + w2 * c->rhw;
                float u = (w0 * a->u * a->rhw + w1 * b->u * b->rhw + w2 * c->u * c->rhw) / rhw;
                float v = (w0 * a->v * a->rhw + w1 * b->v * b->rhw + w2 * c->v * c->rhw) / rhw;
                int tx = wrap((int)floorf(u * t->w), t->w, s->clamp_u, s->flip_u);
                int ty = wrap((int)floorf(v * t->h), t->h, s->clamp_v, s->flip_v);
                float tc[4];
                unpack(t->px[ty * t->w + tx], tc);
                if (s->ignore_tex_alpha) tc[3] = 1;
                switch (s->shading) {
                case RS_DECAL: for (k = 0; k < 3; k++) out[k] = tc[k]; out[3] = tc[3]; break;
                case RS_MODULATE: for (k = 0; k < 3; k++) out[k] = tc[k] * col[k]; out[3] = tc[3]; break;
                case RS_DECAL_ALPHA: for (k = 0; k < 3; k++) out[k] = tc[k] * tc[3] + col[k] * (1 - tc[3]); out[3] = col[3]; break;
                default: for (k = 0; k < 4; k++) out[k] = tc[k] * col[k]; break;
                }
            } else for (k = 0; k < 4; k++) out[k] = col[k];
            if (s->offset) for (k = 0; k < 3; k++) { out[k] += w0 * sa[k] + w1 * sb[k] + w2 * sc[k]; if (out[k] > 1) out[k] = 1; }
            if (s->fog) {          /* fog factor = 1 - spec alpha (as D3D vertex fog) */
                float ff = 1 - (w0 * sa[3] + w1 * sb[3] + w2 * sc[3]), fc[4];
                unpack(0xFF000000u | s->fog_color, fc);
                if (ff < 0) ff = 0;
                if (ff > 1) ff = 1;
                for (k = 0; k < 3; k++) out[k] = out[k] * (1 - ff) + fc[k] * ff;
            }
            if (s->alpha_test && out[3] * 255 < s->alpha_test) continue;
            unpack(s_fb[y * W + x], dst);
            if (s->list == TA_TRANS) {
                float r[4];
                for (k = 0; k < 4; k++) r[k] = out[k] * fac(s->blend_src, 1, out, dst, k) + dst[k] * fac(s->blend_dst, 0, out, dst, k);
                for (k = 0; k < 4; k++) out[k] = r[k] < 0 ? 0 : r[k] > 1 ? 1 : r[k];
            }
            s_fb[y * W + x] = ((uint32_t)(out[3] * 255) << 24) | ((uint32_t)(out[0] * 255) << 16) | ((uint32_t)(out[1] * 255) << 8) | (uint32_t)(out[2] * 255);
            if (s->zwrite) s_zb[y * W + x] = z;
        }
}

/* TH_RDBG: 1 = vertex colours white, 2 = no textures (s_dbg above) */
void soft_draw(const RFrame *f)
{
    int i, k;
    s_dbg = getenv("TH_RDBG") ? atoi(getenv("TH_RDBG")) : 0;
    for (i = 0; i < W * H; i++) { s_fb[i] = f->clear_color; s_zb[i] = 1.0f; }
    for (i = 0; i < f->ns; i++) {
        const RStrip *s = &f->s[i];
        for (k = 0; k + 2 < s->count; k++)
            tri(f, s, &f->v[s->first + k], &f->v[s->first + k + 1], &f->v[s->first + k + 2]);
    }
}

int soft_save_ppm(const char *path)
{
    FILE *fp = fopen(path, "wb");
    int i;
    if (!fp) return -1;
    fprintf(fp, "P6\n%d %d\n255\n", W, H);
    for (i = 0; i < W * H; i++) { fputc((s_fb[i] >> 16) & 255, fp); fputc((s_fb[i] >> 8) & 255, fp); fputc(s_fb[i] & 255, fp); }
    fclose(fp);
    return 0;
}

/* The last frame soft_draw produced (640 x 480 ARGB), for render to texture. */
const uint32_t *soft_fb(void) { return s_fb; }
