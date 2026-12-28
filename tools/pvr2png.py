#!/usr/bin/env python3
"""Decode Dreamcast PVR textures (GBIX/PVRT) to PNG.

Supports 16-bit pixel formats ARGB1555 (0), RGB565 (1), ARGB4444 (2) in
twiddled (1, 2, 0x12, 0x0D), rectangle (9) and stride (0x0B) layouts.
VQ and palettised layouts are not implemented yet (they report and skip).

Usage: pvr2png.py <in.pvr> [more.pvr ...] -o <outdir>
"""
import argparse, os, struct, sys
from PIL import Image

def px(v, fmt):
    if fmt == 0:   # ARGB1555
        a = 255 if v & 0x8000 else 0
        r, g, b = (v >> 10) & 31, (v >> 5) & 31, v & 31
        return (r << 3 | r >> 2, g << 3 | g >> 2, b << 3 | b >> 2, a)
    if fmt == 1:   # RGB565
        r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
        return (r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2, 255)
    if fmt == 2:   # ARGB4444
        return tuple(((v >> s) & 15) * 17 for s in (8, 4, 0, 12))
    raise ValueError('pixel format %d' % fmt)

def untwiddle(x, y):
    """Morton index for twiddled layout: y bit in even position, x bit in odd."""
    i = 0
    for b in range(11):
        i |= ((y >> b) & 1) << (2 * b) | ((x >> b) & 1) << (2 * b + 1)
    return i

def decode(data):
    off = 0
    if data[:4] == b'GBIX':
        off = 8 + struct.unpack_from('<I', data, 4)[0]
    if data[off:off + 4] != b'PVRT':
        raise ValueError('no PVRT chunk')
    size = struct.unpack_from('<I', data, off + 4)[0]
    pf, df = data[off + 8], data[off + 9]
    w, h = struct.unpack_from('<HH', data, off + 12)
    body = data[off + 16: off + 8 + size]
    if df in (1, 2, 0x12, 0x0D, 9, 0x0B):
        n = w * h * 2
        tex = body[-n:] if df in (2, 0x12) else body[:n]  # mip chains end with the full-size level
        vals = struct.unpack('<%dH' % (w * h), tex)
        img = Image.new('RGBA', (w, h))
        put = img.load()
        if df in (9, 0x0B):
            for y in range(h):
                for x in range(w):
                    put[x, y] = px(vals[y * w + x], pf)
        else:
            s = min(w, h)   # non-square twiddled = square blocks side by side
            for y in range(h):
                for x in range(w):
                    blk = (x // s) + (y // s)
                    put[x, y] = px(vals[blk * s * s + untwiddle(x % s, y % s)], pf)
        return img, (w, h, pf, df)
    raise NotImplementedError('data format 0x%02X (pixel 0x%02X) not supported yet' % (df, pf))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('files', nargs='+')
    ap.add_argument('-o', '--outdir', default='.')
    a = ap.parse_args()
    os.makedirs(a.outdir, exist_ok=True)
    for f in a.files:
        try:
            img, info = decode(open(f, 'rb').read())
        except Exception as e:
            print(f'{f}: skipped ({e})', file=sys.stderr); continue
        out = os.path.join(a.outdir, os.path.splitext(os.path.basename(f))[0] + '.png')
        img.save(out)
        print(f'{f}: {info[0]}x{info[1]} pf={info[2]} df=0x{info[3]:02X} -> {out}')

if __name__ == '__main__':
    main()
