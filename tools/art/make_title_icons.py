#!/usr/bin/env python3
"""Xbox dashboard icons from the game's own art.

  TitleImage.xbx  128x128  a square of the title screen (a test-host snapshot of it)
  SaveImage.xbx    64x64   the icon the game gives its memory card file (2x, nearest)

Both are derived from the game, so they are written to generated/ (not committed).

Usage: make_title_icons.py <title snapshot 640x480> <VMU image written by the test host> <outdir>
"""
import os, struct, sys
from PIL import Image

def save_icon(vmu):
    """First icon frame of the first save file in a 128 KB VMU image."""
    for b in range(253, 240, -1):
        for i in range(16):
            e = vmu[b * 512 + 32 * i: b * 512 + 32 * i + 32]
            if e[0] != 0x33: continue
            blk, out = struct.unpack_from('<H', e, 2)[0], b''
            for _ in range(4):                       # header, palette and frame fit in 4 blocks
                out += vmu[blk * 512: blk * 512 + 512]
                blk = struct.unpack_from('<H', vmu, 254 * 512 + 2 * blk)[0]
                if blk >= 256: break
            pal = struct.unpack_from('<16H', out, 0x60)
            cols = [(((p >> 8) & 15) * 17, ((p >> 4) & 15) * 17, (p & 15) * 17, ((p >> 12) & 15) * 17) for p in pal]
            im = Image.new('RGBA', (32, 32))
            for k, v in enumerate(out[0x80:0x280]):
                im.putpixel((k * 2 % 32, k // 16), cols[v >> 4]); im.putpixel((k * 2 % 32 + 1, k // 16), cols[v & 15])
            return im
    raise SystemExit('no save file in the VMU image')

# ---- DXT1 ------------------------------------------------------------------------
def to565(c):
    return ((c[0] >> 3) << 11) | ((c[1] >> 2) << 5) | (c[2] >> 3)

def from565(v):
    r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
    return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))

def palette4(c0, c1, three):
    a, b = from565(c0), from565(c1)
    if not three:
        return [a, b, tuple((2 * x + y) // 3 for x, y in zip(a, b)), tuple((x + 2 * y) // 3 for x, y in zip(a, b))]
    return [a, b, tuple((x + y) // 2 for x, y in zip(a, b)), None]   # index 3 = transparent

def dist(p, q):
    return sum((x - y) ** 2 for x, y in zip(p, q))

def encode_block(px):
    """px: 16 RGBA tuples. Pixel art has few colours per block, so the endpoints are
    the two most distant opaque colours; transparent pixels use 3-colour mode."""
    opaque = [p[:3] for p in px if p[3] >= 128]
    has_alpha = len(opaque) < 16
    if not opaque:
        return struct.pack('<HHI', 0, 0xFFFF, 0xFFFFFFFF)
    uniq = list(dict.fromkeys(opaque))
    best = (uniq[0], uniq[0]); bd = -1
    for i in range(len(uniq)):
        for j in range(i, len(uniq)):
            d = dist(uniq[i], uniq[j])
            if d > bd: bd, best = d, (uniq[i], uniq[j])
    c0, c1 = to565(best[0]), to565(best[1])
    if has_alpha:
        if c0 > c1: c0, c1 = c1, c0            # 3-colour + transparent: c0 <= c1
    else:
        if c0 < c1: c0, c1 = c1, c0            # 4-colour: c0 > c1
        if c0 == c1:                            # single colour: force 4-colour mode
            if c0 > 0: c1 = c0 - 1
            else: c0 = 1
    pal = palette4(c0, c1, c0 <= c1)
    idx = 0
    for i, p in enumerate(px):
        if p[3] < 128:
            k = 3
        else:
            k = min((n for n in range(4) if pal[n] is not None), key=lambda n: dist(p[:3], pal[n]))
        idx |= k << (2 * i)
    return struct.pack('<HHI', c0, c1, idx)

def dxt1(img):
    w, h = img.size
    px = img.load()
    out = bytearray()
    for by in range(0, h, 4):
        for bx in range(0, w, 4):
            out += encode_block([px[bx + x, by + y] for y in range(4) for x in range(4)])
    return bytes(out)

def dxt1_decode(data, w, h):
    img = Image.new('RGBA', (w, h))
    o = 0
    for by in range(0, h, 4):
        for bx in range(0, w, 4):
            c0, c1, idx = struct.unpack_from('<HHI', data, o); o += 8
            pal = palette4(c0, c1, c0 <= c1)
            for i in range(16):
                k = (idx >> (2 * i)) & 3
                c = pal[k]
                img.putpixel((bx + i % 4, by + i // 4), (c + (255,)) if c else (0, 0, 0, 0))
    return img

# ---- XPR0 container ---------------------------------------------------------------
def xpr_texture(img):
    w, h = img.size
    data = dxt1(img)
    lw, lh = w.bit_length() - 1, h.bit_length() - 1
    fmt = 0x29 | (0x0C << 8) | (1 << 16) | (lw << 20) | (lh << 24)   # DMA A, border, 2D, DXT1, 1 level
    header = struct.pack('<IIIII', 0x00040001, 0, 0, fmt, 0) + struct.pack('<I', 0xFFFFFFFF)
    header_size = 2048
    head = b'XPR0' + struct.pack('<II', header_size + len(data), header_size) + header
    head += b'\xAD' * (header_size - len(head))
    return head + data, data

def main():
    snap, vmu, out = sys.argv[1:4]
    os.makedirs(out, exist_ok=True)
    t = Image.open(snap).convert('RGBA')
    title = t.crop((462, 170, 576, 284)).resize((128, 128), Image.LANCZOS)      # Exelica
    save = save_icon(open(vmu, 'rb').read()).resize((64, 64), Image.NEAREST)
    for name, img in (('TitleImage', title), ('SaveImage', save)):
        xpr, data = xpr_texture(img)
        open(os.path.join(out, name + '.xbx'), 'wb').write(xpr)
        dxt1_decode(data, *img.size).save(os.path.join(out, name + '_preview.png'))
        print(name, len(xpr))

if __name__ == '__main__':
    main()
