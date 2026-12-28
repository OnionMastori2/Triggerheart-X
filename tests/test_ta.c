/* test_ta.c - feed a hand-built TA parameter stream to the parser and check the result. */
#include <stdio.h>
#include <string.h>
#include "../sdk/ta.h"

static int s_events;
void sh4_holly_event(int bit) { (void)bit; s_events++; }

static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static int fails;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static void send(uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3, uint32_t w4, uint32_t w5, uint32_t w6, uint32_t w7)
{
    uint32_t b[8] = { w0, w1, w2, w3, w4, w5, w6, w7 };
    ta_input(b);
}

int main(void)
{
    const TaFrame *f;
    ta_frame_reset();
    /* opaque list, packed colour, untextured: global type 4, list 0, gouraud */
    send((4u << 29) | (0u << 24) | 0x02, 0x11111111, 0x22222222, 0x33333333, 0, 0, 0, 0);
    send(7u << 29, fb(10), fb(20), fb(0.5f), 0, 0, 0xFFFF0000, 0);
    send(7u << 29, fb(30), fb(20), fb(0.5f), 0, 0, 0xFF00FF00, 0);
    send((7u << 29) | (1u << 28), fb(20), fb(40), fb(0.5f), 0, 0, 0xFF0000FF, 0);
    send(0, 0, 0, 0, 0, 0, 0, 0);                                       /* end of list */
    /* translucent, float colour, textured, 32-bit UV -> vertex type 5 (64 bytes, two blocks) */
    send((4u << 29) | (2u << 24) | (1u << 4) | (1u << 3), 0xAAAA, 0xBBBB, 0xCCCC, 0, 0, 0, 0);
    send(7u << 29, fb(1), fb(2), fb(0.25f), fb(0.5f), fb(0.75f), 0, 0);
    send(fb(1.0f), fb(1.0f), fb(0.0f), fb(0.0f), fb(0), fb(0), fb(0), fb(0));
    send((7u << 29) | (1u << 28), fb(3), fb(4), fb(0.25f), fb(1), fb(1), 0, 0);
    send(fb(0.5f), fb(0.0f), fb(1.0f), fb(0.0f), fb(0), fb(0), fb(0), fb(0));
    send(0, 0, 0, 0, 0, 0, 0, 0);
    /* punch-through sprite, textured (vertex type 16, 64 bytes) */
    send((5u << 29) | (4u << 24) | (1u << 3), 1, 2, 3, 0xFFFFFFFF, 0, 0, 0);
    /* A(0,0,1) B(100,0,1) C(100,100,1) D(0,100); UVs A(0,0) B(1,0) C(1,1) */
    send(7u << 29, fb(0), fb(0), fb(1), fb(100), fb(0), fb(1), fb(100));
    send(fb(100), fb(1), fb(0), fb(100), 0, 0x00000000, 0x3F800000, 0x3F803F80);
    send(0, 0, 0, 0, 0, 0, 0, 0);

    f = ta_frame();
    printf("blocks %u globals %u vertices %u strips %d verts %d lists_ended %u unsupported %u\n",
           f->blocks, f->globals, f->vertices, f->nstrips, f->nverts, f->lists_ended, f->unsupported);
    CHECK(f->nstrips == 3, "3 strips");
    CHECK(f->strips[0].list == TA_OPAQUE && f->strips[0].count == 3, "opaque triangle");
    CHECK(f->strips[0].isp == 0x11111111 && f->strips[0].tcw == 0x33333333, "global words kept");
    CHECK(f->verts[1].x == 30 && f->verts[1].base == 0xFF00FF00, "packed colour vertex");
    CHECK(f->strips[1].list == TA_TRANS && f->strips[1].count == 2, "translucent strip, 64-byte vertices");
    CHECK(f->verts[3].u == 0.5f && f->verts[3].v == 0.75f && f->verts[3].base == 0xFFFF0000, "float colour A1 R1 G0 B0");
    CHECK(f->verts[4].base == 0x8000FF00, "float colour A0.5 R0 G1 B0");
    CHECK(f->strips[2].list == TA_PUNCH && f->strips[2].sprite && f->strips[2].count == 4, "sprite quad");
    CHECK(f->verts[5 + 2].x == 0 && f->verts[5 + 2].y == 100, "sprite D vertex");
    CHECK(f->verts[5 + 1].u == 1.0f && f->verts[5 + 1].v == 0.0f, "sprite B uv");
    CHECK(f->verts[5 + 2].u == 0.0f && f->verts[5 + 2].v == 1.0f, "sprite D uv derived from A+C-B");
    printf("vertex 4 base %08X\n", (unsigned)f->verts[4].base);
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails;
}
