/* fontrom.h - stand-in for the Dreamcast BIOS font (sdk/bios.c, tools/make_fontrom.py) */
#ifndef FONTROM_H
#define FONTROM_H
typedef struct { unsigned offset; unsigned short data, bytes; } FontGlyph;   /* offset in the ROM font */
extern const unsigned g_fontrom_count;
extern const FontGlyph g_fontrom_index[];
extern const unsigned char g_fontrom_bits[];
#endif
