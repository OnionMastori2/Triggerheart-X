"""ninja.py - writes Ninja files as the Dreamcast game reads them: textures (.pvr), chunk
models (.nj: NJTL, NJCM, POF0) and motions (.njm: NMDM, POF0)."""
import struct


class Block:
    """A chunk's data, with the places that hold offsets (for its POF0)."""
    def __init__(self):
        self.b, self.ptr = bytearray(), []

    def align(self):
        while len(self.b) & 3:
            self.b.append(0)
        return len(self.b)

    def add(self, data):
        at = self.align()
        self.b += data
        return at

    def point(self, at, to):
        struct.pack_into("<I", self.b, at, to)
        if to:                                      # an offset of 0 can't be told from none
            self.ptr.append(at)

    def file(self, tag):
        self.align()
        pof, last = bytearray(), 0
        for p in sorted(self.ptr):
            d = (p - last) // 4
            last = p
            if d < 0x40:
                pof.append(0x40 | d)
            elif d < 0x4000:
                pof += bytes([0x80 | d >> 8, d & 255])
            else:
                pof += bytes([0xC0 | d >> 24, d >> 16 & 255, d >> 8 & 255, d & 255])
        while len(pof) & 3:
            pof.append(0)
        return tag + struct.pack("<I", len(self.b)) + bytes(self.b) + b"POF0" + struct.pack("<I", len(pof)) + bytes(pof)


def texlist(names):
    b = Block()
    b.add(bytes(8 + 12 * len(names)))
    b.point(0, 8)
    struct.pack_into("<I", b.b, 4, len(names))
    for i, n in enumerate(names):
        at = len(b.b)
        b.b += n.encode() + b"\0"
        b.point(8 + 12 * i, at)
    return b.file(b"NJTL")


def vertices(vs):
    """type 41: position and normal"""
    out = struct.pack("<4H", 41, 1 + 6 * len(vs), 0, len(vs))
    return out + b"".join(struct.pack("<6f", *v) for v in vs) + struct.pack("<2H", 255, 0)


def material(rgb, first):
    c = struct.pack("<4B", rgb[2], rgb[1], rgb[0], 255)
    return struct.pack("<2H", 0x2517, 6) + c + c + bytes(4) if first else struct.pack("<2H", 0x2513, 4) + c + c


def strips(runs, textured):
    """runs: [(reversed, [(index, u, v)])]"""
    body = struct.pack("<H", len(runs))
    for rev, vs in runs:
        body += struct.pack("<h", -len(vs) if rev else len(vs))
        for i, u, v in vs:
            body += struct.pack("<H", i)
            if textured:
                body += struct.pack("<2h", int(round(u * 256)), int(round(v * 256)))
    if len(body) & 2:
        body += b"\0\0"
    return struct.pack("<2H", 65 if textured else 64, len(body) // 2) + body


def bams(a):
    return int(round(a * 65536 / 6.283185307179586)) & 0xFFFF


def tree(nodes):
    """nodes, parents first: (parent, position, (x,y,z) angles, None or (vertices, polygons, centre, radius)).
    -> the NJCM chunk, and the order in which the motion must list the nodes"""
    b = Block()
    kids = {k: [i for i, n in enumerate(nodes) if n[0] == k] for k in range(-1, len(nodes))}
    order = []

    def walk(k):
        order.append(k)
        for c in kids[k]:
            walk(c)
    walk(0)
    at = {k: b.add(bytes(52)) for k in order}
    for k in order:
        parent, pos, ang, mdl = nodes[k]
        struct.pack_into("<I", b.b, at[k], 0x24 | (0 if mdl else 8) | (0 if kids[k] else 16))      # ZXY angles, scale 1; hide; no children
        s = kids[parent]
        after = s[s.index(k) + 1:]
        struct.pack_into("<3f3i3f", b.b, at[k] + 8, *pos, *[bams(a) for a in ang], 1, 1, 1)
        if kids[k]:
            b.point(at[k] + 44, at[kids[k][0]])
        if after:
            b.point(at[k] + 48, at[after[0]])
        if mdl:
            h = b.add(bytes(8) + struct.pack("<4f", *mdl[2], mdl[3]))
            b.point(at[k] + 4, h)
            for at_, data in ((h + 4, mdl[1]), (h, mdl[0])):        # a joint may have only vertices, for others' polygons
                if data:
                    b.point(at_, b.add(data))
    return b.file(b"NJCM"), order


def motion(frames, tracks):
    """tracks: per node (positions or None, angles or None), one per frame 0..frames"""
    b = Block()
    b.add(struct.pack("<2I2H", 0, frames + 1, 0x25, 3))
    refs = []
    for pos, ang in tracks:
        p = b.add(b"".join(struct.pack("<I3f", f, *v) for f, v in enumerate(pos))) if pos else 0
        a = b.add(b"".join(struct.pack("<4H", f, *[bams(x) for x in v]) for f, v in enumerate(ang))) if ang else 0
        refs.append((p, a, len(pos) if pos else 0, len(ang) if ang else 0))
    md = b.add(bytes(24 * len(tracks)))
    b.point(0, md)
    for k, (p, a, np, na) in enumerate(refs):
        if p:
            b.point(md + 24 * k, p)
        if a:
            b.point(md + 24 * k + 4, a)
        struct.pack_into("<2I", b.b, md + 24 * k + 12, np, na)
    return b.file(b"NMDM")


FORMATS = {0: lambda r, g, b, a: (a >= 128) << 15 | r >> 3 << 10 | g >> 3 << 5 | b >> 3, 1: lambda r, g, b, a: r >> 3 << 11 | g >> 2 << 5 | b >> 3,
           2: lambda r, g, b, a: a >> 4 << 12 | r >> 4 << 8 | g >> 4 << 4 | b >> 4}


def pvr(number, w, h, rgba, fmt=1):
    """a twiddled texture. number: Ninja takes textures of the same number for the same one; rgba: w * h entries of 4 bytes, row by row. fmt: 0 = 1555, 1 = 565, 2 = 4444"""
    def spread(v):
        return sum((v >> i & 1) << 2 * i for i in range(10))
    n, put = min(w, h), FORMATS[fmt]
    s = [spread(i) for i in range(n)]
    out = bytearray(2 * w * h)
    for y in range(h):
        for x in range(w):
            at = (x // n + y // n) * n * n + (s[x % n] << 1 | s[y % n])
            struct.pack_into("<H", out, 2 * at, put(*rgba[y * w + x]))
    return b"GBIX" + struct.pack("<3I", 8, number, 0) + b"PVRT" + struct.pack("<I4B2H", len(out) + 8, fmt, 1 if w == h else 13, 0, 0, w, h) + bytes(out)
