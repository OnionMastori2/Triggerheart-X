"""niigi.py - Niigi Gorgeous Blue, a guest from Shikigami no Shiro II, out of your own
Dreamcast disc of it: her model, motions, pictures, shots and voice, as NIIGI.BIN (a file like
Faintear's, see faintear.py; read by sdk/faintear.c).

    python tools/enhanced/niigi.py "<folder of the disc image>" Media

The folder holds the .gdi with its tracks. Nothing of that game is in this repository; only
the lettering and the shot icon (niigi.dat) are ours. She needs the Enhanced extras, too.

The disc's archives (.HAR) are HGAR: names, then deflated files. Models are Sega's Ninja chunk
models, as Triggerheart's own, with vertices that several joints share; motions are Ninja too,
but with quaternions, which Triggerheart does not know: they become angles here. The voices
are 8-bit samples at 22050 Hz: PCMNII.HAR for the fights, SND.BIN for the talks (its index is
in the program at 0x141040: sector and length).
"""
import glob
import math
import os
import struct
import sys
import zlib

import faintear
import ninja
import story

HERE = os.path.dirname(os.path.abspath(__file__))
SCALE = 0.54                                        # her 50 units to the Triggerhearts' 25
ID = 0x4E470000
TILT = 0.95                                         # radians
INDEX = 0x141040
# her voice in the game's order: chosen, looked at, hit, hit, hit with no ship left, next ship, the last one, power up,
# full power, four for a thrown enemy, bomb, the last bomb, a bomb found; a name is a file of PCMNII.HAR, a number a talk's line
VOICES = [2735, 1954, "vo_se39.p08", "vo_se40.p08", "vo_se41.p08", 2712, "vo_se42.p08", 2704,
          2708, 1773, 427, 430, 374, "vo_se37.p08", "vo_se38.p08", 1723]


# ---- the disc
class Disc:
    def __init__(self, folder):
        for name in glob.glob(os.path.join(glob.escape(folder), "*.gdi")):
            with open(name) as f:
                rows = [r.replace('"', "").split() for r in f.read().split("\n")[1:] if r.strip()]
            row = [r for r in rows if int(r[1]) == 45000][0]
            self.size = int(row[3])
            self.f = open(os.path.join(folder, " ".join(row[4:-1])), "rb")
            break
        else:
            sys.exit("There is no .gdi in " + folder)
        self.files = {}
        root = self.sectors(45016, 1)
        self.walk(*struct.unpack_from("<I4xI", root, 158))

    def sectors(self, at, n):
        if self.size == 2048:
            self.f.seek((at - 45000) * 2048)
            return self.f.read(2048 * n)
        self.f.seek((at - 45000) * 2352)
        b = self.f.read(2352 * n)
        return b"".join(b[2352 * i + 16:2352 * i + 2064] for i in range(n))

    def walk(self, at, size):
        b, o = self.sectors(at, (size + 2047) // 2048), 0
        while o < len(b):
            if not b[o]:
                o = (o // 2048 + 1) * 2048
                continue
            start, length = struct.unpack_from("<I4xI", b, o + 2)
            if not b[o + 25] & 2:
                self.files[b[o + 33:o + 33 + b[o + 32]].decode("latin1").split(";")[0]] = start, length
            o += b[o]

    def read(self, name):
        at, size = self.files[name]
        return self.sectors(at, (size + 2047) // 2048)[:size]


def archive(b):
    """HGAR -> name: data"""
    if b[:4] != b"HGAR":
        raise ValueError("not a HAR")
    out = {}
    count = struct.unpack_from("<H", b, 6)[0]
    names, p = [], 8 + 12 * count
    for o in struct.unpack_from("<%dI" % count, b, 8):
        end = b.index(0, p + 4)
        names.append(b[p + 4:end].decode("latin1"))
        p = end + 4 & ~3
        flags, size = struct.unpack_from("<2I", b, o + 12)
        data = b[o + 20:o + 20 + size]
        out[names[-1]] = zlib.decompress(data[4:], -15) if flags >> 31 else data
    return out


def picture(b):
    """a twiddled texture -> width, height, texel(x, y) as (r, g, b, a)"""
    at = b.index(b"PVRT")
    fmt, kind, w, h = struct.unpack_from("<2B2x2H", b, at + 8)
    if kind not in (1, 13):
        raise ValueError("a picture of kind %d" % kind)
    n = min(w, h)
    spread = [sum((v >> i & 1) << 2 * i for i in range(10)) for v in range(n)]
    px = struct.unpack_from("<%dH" % (w * h), b, at + 16)

    def word(x, y):
        return px[(x // n + y // n) * n * n + (spread[x % n] << 1 | spread[y % n])]

    def texel(x, y):
        p = word(x, y)
        if fmt == 0:
            return (p >> 10 & 31) * 255 // 31, (p >> 5 & 31) * 255 // 31, (p & 31) * 255 // 31, 255 * (p >> 15)
        if fmt == 1:
            return (p >> 11) * 255 // 31, (p >> 5 & 63) * 255 // 63, (p & 31) * 255 // 31, 255
        if fmt == 2:
            return (p >> 8 & 15) * 17, (p >> 4 & 15) * 17, (p & 15) * 17, (p >> 12) * 17
        u, v, y = (word(x & ~1, y) & 255) - 128, (word(x | 1, y) & 255) - 128, p >> 8       # YUV: two texels share u and v
        return tuple(max(0, min(255, int(c))) for c in (y + 1.375 * v, y - 0.6875 * v - 0.34375 * u, y + 1.71875 * u)) + (255,)
    return w, h, texel


# ---- turning
def matrix(q):
    w, x, y, z = q
    return ((1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)),
            (2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)),
            (2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)))


def angles(q):
    """as the Dreamcast game turns a joint: Y, then X, then Z"""
    m = matrix(q)
    s = max(-1, min(1, -m[1][2]))
    if abs(s) > 0.99999:                            # straight up or down: Y and Z are the same turn
        return math.asin(s), math.atan2(-m[2][0], m[0][0]), 0.0
    return math.asin(s), math.atan2(m[0][2], m[2][2]), math.atan2(m[1][0], m[1][1])


def after(a, b):
    """turn by b, then by a"""
    (w, x, y, z), (p, q, r, s) = a, b
    return w * p - x * q - y * r - z * s, w * q + x * p + y * s - z * r, w * r - x * s + y * p + z * q, w * s + x * r - y * q + z * p


def lying(angle):
    """turned away from us, and forward"""
    return after((math.cos(angle / 2), -math.sin(angle / 2), 0, 0), (0, 0, 1, 0))


def between(a, b, t):
    """two rotations (4 numbers) or places (3)"""
    if len(a) == 4 and sum(x * y for x, y in zip(a, b)) < 0:
        b = [-x for x in b]
    c = [x * (1 - t) + y * t for x, y in zip(a, b)]
    if len(a) == 4:
        n = sum(x * x for x in c) ** 0.5
        c = [x / n for x in c]
    return c


# ---- model and motions
def chunks(b):
    o, out = 0, {}
    while o + 8 <= len(b):
        size = struct.unpack_from("<I", b, o + 4)[0]
        out.setdefault(b[o:o + 4], b[o + 8:o + 8 + size])
        o += 8 + size
    return out


class Model:
    def __init__(self, data):
        self.m = m = chunks(data)[b"NJCM"]
        self.nodes = []                             # parent, place, rotation, vertex list, polygon list

        def walk(o, parent):
            while o or not self.nodes:
                flags, model = struct.unpack_from("<2I", m, o)
                place, turn = struct.unpack_from("<3f", m, o + 8), struct.unpack_from("<3f", m, o + 20)
                child, sibling, w = struct.unpack_from("<2If", m, o + 44)
                lists = struct.unpack_from("<2I", m, model) if model else (0, 0)
                me = len(self.nodes)
                self.nodes.append([parent, place, (w,) + turn, *lists])
                if child:
                    walk(child, me)
                o = sibling
                if not o:
                    break
        walk(0, -1)

    def vertices(self, o):
        """the list as it is, places scaled"""
        out = b""
        while self.m[o] != 255:
            head, size, first, count = struct.unpack_from("<4H", self.m, o)
            if head & 255 != 41:
                raise ValueError("vertices of kind %d" % (head & 255))
            out += struct.pack("<4H", head, size, first, count)
            for i in range(count):
                v = struct.unpack_from("<6f", self.m, o + 8 + 24 * i)
                out += struct.pack("<6f", *(SCALE * c for c in v[:3]), *v[3:])
            o += 4 + 4 * size
        return out + struct.pack("<2H", 255, 0)

    def polygons(self, o):
        """-> the list's bytes, and its strips: [(reversed, [(index, u, v)])]"""
        start, strips = o, []
        while self.m[o] != 255:
            kind, size = self.m[o], struct.unpack_from("<H", self.m, o + 2)[0]
            if kind < 8:
                o += 2
                continue
            if kind < 16:
                o += 4
                continue
            if kind == 65:
                p = o + 6
                for _ in range(struct.unpack_from("<H", self.m, o + 4)[0]):
                    n = struct.unpack_from("<h", self.m, p)[0]
                    strips.append((n < 0, [struct.unpack_from("<H2h", self.m, p + 2 + 6 * i) for i in range(abs(n))]))
                    p += 2 + 6 * abs(n)
            o += 4 + 2 * size
        return self.m[start:o] + struct.pack("<H", 255), strips


class Motion:
    def __init__(self, data):
        self.m = chunks(data)[b"NMDM"]
        self.table, self.frames = struct.unpack_from("<2I", self.m)

    def pose(self, k, frame):
        """joint k's place and rotation, or None where it stays as the model has it"""
        at, out = struct.unpack_from("<4I", self.m, self.table + 16 * k), []
        for o, count, n in ((at[0], at[2], 3), (at[1], at[3], 4)):
            keys = [struct.unpack_from("<I%df" % n, self.m, o + 4 * (n + 1) * i) for i in range(count)]
            if not keys:
                out.append(None)
                continue
            a = [q for q in keys if q[0] <= frame][-1:] or keys[:1]
            b = [q for q in keys if q[0] > frame][:1] or a
            t = (frame - a[0][0]) / (b[0][0] - a[0][0]) if b[0][0] != a[0][0] else 0
            out.append(between(a[0][1:], b[0][1:], t))
        return out


def build(files):
    model = Model(files["nii1_root_dmy.nj"])
    move = [Motion(files["nii1_%02d_root_dmy.njm" % i]) for i in range(1, 10)]
    idle, left, right, ahead, back, _, _, pens, cat = move         # 6 and 7: she swings the cat at someone
    skin = picture(files["nigi_1p.hpt"])
    nodes, count = model.nodes, len(model.nodes)
    used = [bool(n[3] or n[4]) for n in nodes]
    for k in range(count - 1, 0, -1):               # ends of limbs that hold nothing are left out
        used[nodes[k][0]] |= used[k]
    keep = [k for k in range(count) if used[k]]
    number = {k: i + 1 for i, k in enumerate(keep)}

    def joint(m, k, frame):
        p, q = m.pose(k, frame)
        p = (0, 0, 0) if not k else p or nodes[k][1]          # the hips are her middle
        return [SCALE * c for c in p], q or nodes[k][2]

    def blend(m, frame, m2, frame2, t):
        return lambda k: tuple(between(a, b, t) for a, b in zip(joint(m, k, frame), joint(m2, k, frame2)))

    rest = blend(idle, 0, idle, 0, 0)
    out = {}
    for name, textured in ((0x45E, 1), (0x45F, 0)):
        tree = [(-1, (0, 0, 0), (0, 0, 0), faintear.ROOT)]
        for k in keep:
            p, q = rest(k)
            v, s = nodes[k][3:]
            mdl = None
            if v or s:
                poly = b""
                if s:
                    poly, strips = model.polygons(s)
                    if not textured:
                        poly = plain(strips, skin)
                mdl = model.vertices(v) if v else b"", poly, (0, 0, 0), 60.0
            tree.append((number.get(nodes[k][0], 0), p, angles(q if k else after(lying(TILT), q)), mdl))
        data, order = ninja.tree(tree)
        if order != list(range(len(tree))):
            raise ValueError("the joints' order has changed")
        out[name] = (ninja.texlist(["crt_face", "crt_pink"]) if textured else b"") + data

    def make(frames, at, lie=TILT):
        """at(0 to 1) -> a pose; she looks away from us, and in flight she lies forward"""
        way = lying(lie)
        poses = [at(f / frames) for f in range(frames + 1)]
        tracks = [(None, None)]
        for i, k in enumerate(keep):
            rows = [p(k) for p in poses]
            pos, ang = [r[0] for r in rows], [angles(after(way, r[1]) if not k else r[1]) for r in rows]
            still = lambda rows, at: all(abs(v - w) < 1e-4 for row in rows for v, w in zip(row, at))
            tracks.append((None if still(pos, tree[i + 1][1]) else pos, None if still(ang, tree[i + 1][2]) else ang))
        return ninja.motion(frames, tracks)
    lean = lambda m: make(30, lambda t: blend(idle, 0, m, 20, t * t * (3 - 2 * t)))
    out[0x110] = make(60, lambda t: blend(idle, t * (idle.frames - 1), idle, 0, 0))
    out[0x117], out[0x119], out[0x115], out[0x116] = lean(left), lean(right), lean(ahead), lean(back)
    b = pens.frames - 1                             # the bomb: she draws the pens, holds them up, and throws
    out[0x113] = make(30, lambda t: blend(idle, 0, pens, t * b * 0.4, min(1, 4 * t)), 0.25)
    out[0x112] = make(30, lambda t: blend(pens, b * 0.4, pens, b * 0.5, 0.5 - 0.5 * math.cos(2 * math.pi * t)), 0.25)
    out[0x111] = make(30, lambda t: blend(pens, b * (0.4 + 0.6 * min(1, t * 1.5)), idle, 0, max(0, 4 * t - 3)), 0.25)
    out[0x10F] = make(80, lambda t: blend(idle, 0, back, 20, math.sin(math.pi * t)))        # hit: played to and fro while she tumbles
    out[0x10B] = make(130, lambda t: blend(pens, min(1, t * 1.6) * (pens.frames - 1), idle, 0, 0), 0.25)
    out[0x118] = make(188, lambda t: blend(cat, 30 + t * 188, idle, 0, 0))                      # the umbrella: the cat over her head, held, tossed, caught (sdk/faintear.c plays it)
    for name in (0x10C, 0x114):                     # loaded, but never played
        out[name] = ninja.motion(60, [(None, None)] * len(tree))
    return out


def plain(strips, skin):
    """the model without its texture: each triangle in the colour of its middle"""
    w, h, texel = skin
    colours = {}
    for back, vs in strips:
        for i in range(len(vs) - 2):
            t = vs[i:i + 3]
            u, v = sum(p[1] for p in t) / 768, sum(p[2] for p in t) / 768
            c = tuple(min(255, x // 24 * 24 + 12) for x in texel(int(u * w) % w, int(v * h) % h)[:3])
            colours.setdefault(c, []).append((back != bool(i & 1), t))
    out = b""
    for n, (c, runs) in enumerate(colours.items()):
        out += ninja.material(c, not n) + ninja.strips(runs, False)
    return out + struct.pack("<H", 255)


# ---- pictures
def cut(img, box, w, h):
    """box (left, top, width, height) of a picture, as w x h"""
    texel, out = img[2], []
    for y in range(h):
        for x in range(w):
            u, v = box[0] + (x + 0.5) * box[2] / w - 0.5, box[1] + (y + 0.5) * box[3] / h - 0.5
            s = [0, 0, 0]
            for du, dv in ((-0.3, -0.3), (0.3, -0.3), (-0.3, 0.3), (0.3, 0.3)):
                i, j = int(round(u + du * box[2] / w)), int(round(v + dv * box[3] / h))
                c = texel(i, j) if 0 <= i < box[4] and 0 <= j < img[1] else (255, 255, 255)
                for q in range(3):
                    s[q] += c[q]
            out.append((s[0] // 4, s[1] // 4, s[2] // 4, 255))
    return out


def lift(p, w, h, below=False):
    """take a drawing off its white paper: what is white and reaches the edge becomes clear (below: the lower edge, too)"""
    clear = [False] * (w * h)
    todo = [i for i in list(range(w)) + (list(range(w * (h - 1), w * h)) if below else []) + list(range(0, w * h, w)) + list(range(w - 1, w * h, w)) if min(p[i][:3]) > 236]
    for i in todo:
        clear[i] = True
    while todo:
        i = todo.pop()
        x = i % w
        for j in (i - 1 if x else -1, i + 1 if x < w - 1 else -1, i - w, i + w):
            if 0 <= j < w * h and not clear[j] and min(p[j][:3]) > 236:
                clear[j] = True
                todo.append(j)
    out = []
    for i, c in enumerate(p):
        if clear[i]:
            out.append((0, 0, 0, 0))
            continue
        x = i % w
        if (x and clear[i - 1]) or (x < w - 1 and clear[i + 1]) or (i >= w and clear[i - w]) or (i < w * (h - 1) and clear[i + w]):
            a = 1 - min(c[:3]) / 255                # the edge: ink mixed with paper
            a = max(a, 0.02)
            c = tuple(max(0, min(255, int((v - 255 * (1 - a)) / a))) for v in c[:3]) + (int(255 * a),)
        out.append(c)
    return out


def glowing(p, w, h, colour):
    """on black, with light around it, as the game's stage clear pictures are"""
    a = [c[3] / 255 for c in p]
    for _ in range(2):
        for step, along, across in ((1, w, h), (w, h, w)):
            b, r = [0.0] * (w * h), 7
            for line in range(across):
                base, run = line * (w if step == 1 else 1), 0.0
                for i in range(along + r):
                    run += a[base + i * step] if i < along else 0
                    run -= a[base + (i - 2 * r - 1) * step] if i > 2 * r else 0
                    if i >= r:
                        b[base + (i - r) * step] = run / (2 * r + 1)
            a = b
    out = []
    for c, g in zip(p, a):
        k = c[3] / 255
        g = min(1, g * 1.5) * (1 - k)
        out.append(tuple(min(255, int(c[q] * k + colour[q] * g)) for q in range(3)) + (255,))
    return out


def pictures(disc, own):
    big = lambda n: next(iter(archive(disc.read("BIG_%02d.HAR" % n)).values()))
    out = {}
    standing = lift(cut(picture(big(50)), (-165, 8, 890, 890, 622), 512, 512), 512, 512, True)
    out[0x900] = ninja.pvr(ID + 0x900, 512, 512, [c[:3] + (255 if c[3] >= 128 else 0,) for c in standing], 0)
    out[0x904] = ninja.pvr(ID + 0x904, 512, 512, standing, 2)
    face = picture(big(18))
    for n, (which, box) in enumerate(((18, (-60, 30, 860, 860, 742)), (19, (-60, 30, 860, 860, 742)), (59, (0, 60, 854, 854, 852)), (42, (0, 200, 764, 764, 764)))):
        p = cut(face if which == 18 else picture(big(which)), box, 512, 512)
        if which != 42:
            p = glowing(lift(p, 512, 512), 512, 512, (255, 214, 90))
        out[0x6A0 + n] = ninja.pvr(ID + 0x6A0 + n, 512, 512, p, 1)
    # the ranking's strip (200 x 29) and, from niigi.dat, her name below it
    page = [bytes(4)] * (256 * 64)
    eyes = lift(cut(face, (170, 160, 300, 62, 742), 140, 29), 140, 29, True)
    for y in range(29):
        for x in range(200):
            if (y >= 8 or x >= 60 - y) and x <= 186 + y / 2 and x >= (y - 21 if y > 21 else 0) and not (y < 8 and x < 52):
                c = (255, 226 - 2 * y, 120 - 2 * y) if (x * 7 + y // 4 * 31) % 23 > 3 else (255, 246, 214)
                e = eyes[y * 140 + x - 60] if x >= 60 else (0, 0, 0, 0)
                page[y * 256 + x] = bytes((e[q] * e[3] + c[q] * (255 - e[3])) // 255 for q in range(3)) + b"\xff"
    for i, a in enumerate(own[0x3000][:168 * 16]):
        page[(40 + i // 168) * 256 + i % 168] = bytes((255, 255, 255, a))
    out[0x903] = ninja.pvr(ID + 0x903, 256, 64, page, 2)
    return out


def few(p, w, h):
    """a picture in 256 colours, for story.py: (width, height, palette, pixels)"""
    def halves(box):                                # median cut
        q = max(range(3), key=lambda k: max(c[k] for c in box) - min(c[k] for c in box))
        box.sort(key=lambda c: c[q])
        return box[:len(box) // 2], box[len(box) // 2:]
    boxes = [[c[:3] for c in p]]
    size = lambda b: len(b) * max(max(c[k] for c in b) - min(c[k] for c in b) for k in range(3))
    while len(boxes) < 256:
        b = max(boxes, key=size)
        if not size(b):
            break
        boxes.remove(b)
        boxes += halves(b)
    palette = [tuple(sum(c[k] for c in b) // len(b) for k in range(3)) for b in boxes]
    near = {}
    out = bytearray()
    for c in p:
        c = c[:3]
        if c not in near:
            near[c] = min(range(len(palette)), key=lambda i: sum((a - b) ** 2 for a, b in zip(palette[i], c)))
        out.append(near[c])
    return w, h, bytes(v for c in palette for v in c) + bytes(768 - 3 * len(palette)), bytes(out)


def for_story(disc):
    """her portraits (calm, bold, cheer, soft) and the pictures with her in them"""
    drawings = {n: picture(next(iter(archive(disc.read("BIG_%02d.HAR" % n)).values()))) for n in (18, 19, 42, 50, 59)}
    portraits = []
    for n, box, high, low in ((18, (200, 40, 330, 660, 742), (90, 200, 230), (226, 250, 255)), (19, (200, 40, 330, 660, 742), (240, 130, 40), (255, 236, 170)),
                              (59, (130, 330, 330, 660, 852), (250, 200, 60), (255, 250, 214)), (42, (190, 270, 330, 660, 764), None, None)):
        if high:                                    # off the paper as a whole, or her white cap goes with it
            w = box[4] // 2
            p = lift(cut(drawings[n], (0, 0, 2 * w, 1024, box[4]), w, 512), w, 512)
            at = lambda x, y: p[y * w + x]
            left, top, wide = box[0] / 2, box[1] / 2, box[2] / 2 / 64
        else:
            p = cut(drawings[n], box, 128, 256)
            at = lambda x, y: p[y * 128 + x]
            left, top, wide = 0, 0, 2
        small = []
        for y in range(128):
            for x in range(64):
                c = [0, 0, 0]
                behind = [(high[q] * (127 - y) + low[q] * y) // 127 for q in range(3)] if high else (0, 0, 0)
                for a in range(9):
                    v = at(int(left + (x + (a % 3 + 0.5) / 3) * wide), int(top + (y + (a // 3 + 0.5) / 3) * wide))
                    for q in range(3):
                        c[q] += (v[q] * v[3] + behind[q] * (255 - v[3])) // 255
                small.append(tuple(v // 9 for v in c))
        p = small
        portraits.append(few(p, 64, 128))
    own, out = story.ours(), {}

    def put(name, behind, n, box, w, left):
        out[name] = story.over(story.rgb(own[story.OURS[behind]]), lift(cut(drawings[n], box, w, 448), w, 448), w, 448, left)
    put("duo_day", "duo_day", 18, (0, 10, 742, 900, 742), 370, 300)
    put("duo_dusk", "duo_dusk", 19, (0, 10, 742, 900, 742), 370, 300)
    put("duo_storm", "duo_storm", 19, (0, 10, 742, 900, 742), 370, 310)
    put("niigi_city", "city", 18, (0, 10, 742, 900, 742), 370, 210)
    put("niigi_storm", "storm", 18, (0, 10, 742, 900, 742), 370, 60)
    put("niigi_dusk", "dusk", 19, (0, 10, 742, 900, 742), 370, 60)
    put("niigi_fly", "sky", 50, (0, 0, 622, 800, 622), 348, 150)
    out["senpai"] = bytearray(v for c in cut(drawings[42], (0, 250, 764, 535, 764), 640, 448) for v in c[:3])
    return portraits, out


def dome(files, w, h, slide, zoom, tilt, top):
    """the cat's umbrella, w x h, lit as the game adds it up: [(r, g, b, a)]; slide 0 to 1 moves its pattern"""
    m = chunks(files["nii1_bar.nj"])[b"NJCM"]
    tw, th, texel = picture(files["efni_51a.hpt"])
    v, p = struct.unpack_from("<2I", m, 3092)
    n = struct.unpack_from("<H", m, v + 6)[0]
    c, s, vs = math.cos(tilt), math.sin(tilt), []
    for i in range(n):
        x, y, z = struct.unpack_from("<3f", m, v + 8 + 28 * i)
        b, g, r, a = m[v + 8 + 28 * i + 24:v + 8 + 28 * i + 28]
        x, y, z = x, -z, y                          # its joint lies on its back
        vs.append((w / 2 + x * zoom, top - (y * c - z * s) * zoom, (r, g, b, a)))
    out = [[0.0] * 4 for _ in range(w * h)]
    while m[p] != 65:
        p += 4 if m[p] == 8 else 4 + 2 * struct.unpack_from("<H", m, p + 2)[0]
    q = p + 6
    for _ in range(struct.unpack_from("<H", m, p + 4)[0]):
        count = abs(struct.unpack_from("<h", m, q)[0])
        run = [struct.unpack_from("<H2h", m, q + 2 + 6 * i) for i in range(count)]
        q += 2 + 6 * count
        for t in zip(run, run[1:], run[2:]):
            (x0, y0, c0), (x1, y1, c1), (x2, y2, c2) = (vs[k[0]] for k in t)
            area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)
            if abs(area) < 1e-6:
                continue
            for y in range(max(0, int(min(y0, y1, y2))), min(h, int(max(y0, y1, y2)) + 2)):
                for x in range(max(0, int(min(x0, x1, x2))), min(w, int(max(x0, x1, x2)) + 2)):
                    k1 = ((x + .5 - x0) * (y2 - y0) - (x2 - x0) * (y + .5 - y0)) / area
                    k2 = ((x1 - x0) * (y + .5 - y0) - (x + .5 - x0) * (y1 - y0)) / area
                    k0 = 1 - k1 - k2
                    if k0 < 0 or k1 < 0 or k2 < 0:
                        continue
                    u, uv = sum(k * e[1] for k, e in zip((k0, k1, k2), t)) / 256, sum(k * e[2] for k, e in zip((k0, k1, k2), t)) / 256 + slide
                    tex = texel(int(u * tw) % tw, int(uv * th) % th)
                    col = [k0 * c0[j] + k1 * c1[j] + k2 * c2[j] for j in range(4)]
                    a = col[3] / 255
                    d = out[y * w + x]
                    for j in range(3):
                        d[j] += tex[j] * col[j] / 255 * a
                    d[3] = max(d[3], 255 * a)
    # as a sprite with an alpha of its own, so that it also shows before something bright
    return [bytes(min(255, int(c / max(q[:3]) * 255)) for c in q[:3]) + bytes([min(255, int(max(q[:3])))]) if max(q[:3]) > 4 else bytes(4) for q in out]


def shots(files, cat):
    """one texture, 256 x 256: ring, two of the flaming pens, an orb, a spark, a dot, and four of the cat's umbrella"""
    page = [bytes(4)] * (256 * 256)

    def put(p, w, x0, y0):
        for i, c in enumerate(p):
            page[(y0 + i // w) * 256 + x0 + i % w] = bytes(c)
    for name, box, at in (("efni1_49.hpt", (0, 0, 128, 64), (0, 0)), ("efni1_53.hpt", (0, 0, 64, 128), (128, 0)),
                          ("efni1_48.hpt", (0, 0, 40, 52), (0, 128)), ("efni1_48.hpt", (222, 0, 16, 16), (0, 184))):
        texel = picture(files[name])[2]
        put([texel(box[0] + x, box[1] + y) for y in range(box[3]) for x in range(box[2])], box[2], *at)
    put([(255, 255, 255, max(0, min(255, int(380 - 95 * math.hypot(x - 3.5, y - 3.5))))) for y in range(8) for x in range(8)], 8, 20, 184)
    for n in range(4):
        put(dome(cat, 96, 60, n / 4, 2.2, 1.2, 46), 96, 64 + 96 * (n & 1), 130 + 62 * (n >> 1))
    return ninja.pvr(ID + 0x713, 256, 256, page, 2)


# ---- voice
def adx(pcm, rate=22050):
    """signed 8-bit samples -> ADX, trimmed and as loud as the others'"""
    x = [v - 256 if v > 127 else v for v in pcm]
    loud = [(sum(v * v for v in x[i:i + 441]) / 441) ** 0.5 for i in range(0, len(x), 441)]
    top = max(loud)
    heard = [i for i, v in enumerate(loud) if v > 0.04 * top]
    x = x[max(0, heard[0] - 2) * 441:(heard[-1] + 4) * 441]
    main = [v * v for v in loud if v > 0.3 * top]
    gain = 0.2 * 32768 / (sum(main) / len(main)) ** 0.5
    x = [max(-32000, min(32000, int(v * gain))) for v in x]
    x += [0] * (-len(x) % 32)
    c1, c2, h1, h2, out = 6687, -2729, 0, 0, bytearray()
    for at in range(0, len(x), 32):
        block, a, b, most = x[at:at + 32], h1, h2, 1
        for v in block:
            most = max(most, abs(v - (c1 * a + c2 * b >> 12)))
            a, b = v, a
        scale = most // 7 + 1
        while True:
            a, b, nibbles, over = h1, h2, [], False
            for v in block:
                guess = c1 * a + c2 * b >> 12
                q = int(round((v - guess) / scale))
                if q > 7 or q < -8:
                    over, q = True, max(-8, min(7, q))
                nibbles.append(q & 15)
                a, b = max(-32768, min(32767, q * scale + guess)), a
            if not over or scale > 8000:
                break
            scale = scale * 5 // 4 + 1
        h1, h2 = a, b
        out += struct.pack(">H", scale - 1) + bytes(nibbles[i] << 4 | nibbles[i + 1] for i in range(0, 32, 2))
    return struct.pack(">2H4B2IH2B", 0x8000, 0x20, 3, 18, 4, 1, rate, len(x), 500, 3, 0) + bytes(10) + b"(c)CRI" + bytes(out) + b"\x80\x01\0\x0e" + bytes(14)


def voices(disc):
    program, fights = disc.read("1ST_READ.BIN"), archive(disc.read("PCMNII.HAR"))
    out = {}
    for n, v in enumerate(VOICES):
        if isinstance(v, int):
            at, size = struct.unpack_from("<2I", program, INDEX + 8 * v)
            pcm = disc.sectors(disc.files["SND.BIN"][0] + at, (size + 2047) // 2048)[:size]
        else:
            pcm = fights[v]
        out[0xA01 + n] = adx(pcm)
    return out


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    disc = Disc(sys.argv[1])
    if disc.sectors(45000, 1)[0x40:0x48] != b"T47702M ":
        sys.exit("This is not Shikigami no Shiro II for the Dreamcast (T-47702M).")
    with open(os.path.join(HERE, "niigi.dat"), "rb") as f:
        b = f.read()
    own = {n: b[o:o + size] for n, o, size in (struct.unpack_from("<3I", b, 8 + 12 * i) for i in range(struct.unpack_from("<I", b, 4)[0]))}
    files = archive(disc.read("NII1.HAR"))
    out = build(files)
    skin = picture(files["nigi_1p.hpt"])
    out[0x711] = ninja.pvr(ID + 0x711, skin[0], skin[1], [skin[2](x, y) for y in range(skin[1]) for x in range(skin[0])])
    out[0x712], out[0x901], out[0x902] = own[0x712], own[0x901], own[0x902]
    out[0x713] = shots(files, archive(disc.read("NII11.HAR")))
    out.update(pictures(disc, own))
    out.update(voices(disc))
    to = os.path.join(sys.argv[2], "data", "xbox", "enhanced")
    if not os.path.exists(os.path.join(to, "FAINTEAR.BIN")):
        print("Note: she shows up only together with the Enhanced extras (extract_enhanced.py).")
    os.makedirs(to, exist_ok=True)
    data = faintear.pack(out)
    with open(os.path.join(to, "NIIGI.BIN"), "wb") as f:
        f.write(data)
    story.build(sys.argv[2], for_story(disc))
    print("NIIGI.BIN  %.1f MB. Rebuild the project so that it goes on the disc image." % (len(data) / 1e6))


if __name__ == "__main__":
    main()
