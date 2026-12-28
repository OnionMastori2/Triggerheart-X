"""faintear.py - Faintear as a player character, from the PS2 disc: her models, textures and
motions turned into the Dreamcast's own formats (ninja.py), in one file, FAINTEAR.BIN:
"FAI1", count, then (number, offset, size) and the files. The numbers are those of
Crueltear's files in DATA00.BIN: sdk/faintear.c hands these out in their place.
"""
import os
import struct

import gxx
import ninja
import scenes

SCALE = 0.94                                        # PS2 units to the Dreamcast's (fitted on Exelica's joints)
MOTIONS = [(0x110, "FAIS08"), (0x117, "FAISLM_S"), (0x119, "FAISRM_S"), (0x115, "FAISAC_S"), (0x116, "FAISBK_S"), (0x10F, "FAIS07"),
           (0x10B, "FAIDEMO1"), (0x113, "FAIS20_S"), (0x112, "FAIS20_M"), (0x111, "FAIS20_E"), (0x118, None), (0x10C, None), (0x114, None)]
# (the last three are loaded but never played)

VOICES = 0xA00                                      # + n: FEI_n.AHX, as on the disc
ID = 0x46410000                                     # her textures' global numbers
END = struct.pack("<2H", 255, 0)
ROOT = END, END, (0, 0, 0), 0                      # an empty model: its centre is where the player can be hit (8C10CED0)


def tim(b):
    """-> width, height, [4 bytes a texel: RGBA]"""
    clut, image = struct.unpack_from("<2I", b, 20)
    head, w, h, kind = struct.unpack_from("<H", b, 28)[0], *struct.unpack_from("<2H", b, 36), b[35]
    pix, pal = b[16 + head:], b[16 + head + image:]
    color = [pal[4 * i:4 * i + 3] + bytes([min(255, 2 * pal[4 * i + 3])]) for i in range(256 if kind == 5 else 16)]
    if kind == 5:                                   # the PS2 stores the middle rows of each 32 swapped
        color = [color[i & ~24 | (i & 8) << 1 | (i & 16) >> 1] for i in range(256)]
        return w, h, [color[p] for p in pix[:w * h]]
    return w, h, [color[pix[i >> 1] >> 4 * (i & 1) & 15] for i in range(w * h)]


def scaled(img, k):
    """bilinear"""
    w, h, p = img
    nw, nh, out = int(w * k), int(h * k), []
    for y in range(nh):
        v = min(y / k, h - 1.001)
        for x in range(nw):
            u = min(x / k, w - 1.001)
            i, j, fx, fy = int(u), int(v), u % 1, v % 1
            four = (p[j * w + i], (1 - fx) * (1 - fy)), (p[j * w + i + 1], fx * (1 - fy)), (p[(j + 1) * w + i], (1 - fx) * fy), (p[(j + 1) * w + i + 1], fx * fy)
            a = sum(c[3] * f for c, f in four)
            out.append(tuple(int(sum(c[q] * c[3] * f for c, f in four) / a) if a else 0 for q in range(3)) + (int(a),))
    return nw, nh, out


def select_art(select):
    """Her pictures for the character select screen, laid out as Crueltear's textures 1, 6 and 9 there."""
    w, _, p = tim(select["FAI.TM2"])                # 512 x 640; the Dreamcast's portraits are square
    out = {0x900: ninja.pvr(ID + 0x900, 512, 512, p[w * 82:w * (82 + 512)], 0)}
    out[0x904] = ninja.pvr(ID + 0x904, 512, 512, p[w * 82:w * (82 + 512)], 2)       # the same picture, in the format of the rankings' pictures
    w, h, p = scaled(tim(select["FAI_NAME.TM2"]), 1.1)
    page = [bytes(4)] * (512 * 128)
    for y in range(h):
        if 0 <= y + 2 < 32:                         # Crueltear's name sits at 8,8, 273 x 24
            page[(y + 2) * 512 + 2:(y + 2) * 512 + 2 + w] = p[y * w:(y + 1) * w]
    out[0x901] = ninja.pvr(ID + 0x901, 512, 128, page, 2)
    out[0x903] = ranking_art(tim(select["FAI.TM2"]))
    out[0x902] = ninja.pvr(ID + 0x902, *tim(select["FAI_SHOTICON.TM2"]), 0)
    return out


def inverse(m):
    r = [[m[0][j][i] for j in range(3)] for i in range(3)]
    return r, [-sum(r[i][k] * m[1][k] for k in range(3)) for i in range(3)]


def build_model(layer, rig, textures, textured):
    strips, bones = layer
    at = {n: k for k, n in enumerate(rig.name)}
    owner = [[(-1.0, 0)] * len(vs) for _, vs in strips]
    for name, ws in bones.items():
        for w, s, v in ws:
            if w > owner[s][v][0]:
                owner[s][v] = (w, at[name])
    inv = [inverse(m) for m in rig.bind()]
    parts = [dict(v={}, runs={}) for _ in rig.name]

    def vertex(k, v):
        r, t = inv[k]
        p = tuple(round(SCALE * (sum(r[i][j] * v[j] for j in range(3)) + t[i]), 5) for i in range(3))
        n = tuple(round(sum(r[i][j] * v[3 + j] for j in range(3)), 4) for i in range(3))
        return parts[k]["v"].setdefault(p + n, len(parts[k]["v"]))

    for (tex, vs), own in zip(strips, owner):
        # which way round the strip is: by its normals
        face = 0
        for i in range(len(vs) - 2):
            a, b, c = vs[i], vs[i + 1], vs[i + 2]
            e, f = [b[j] - a[j] for j in range(3)], [c[j] - a[j] for j in range(3)]
            g = e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0]
            face += sum(g[j] * (a[3 + j] + b[3 + j] + c[3 + j]) for j in range(3)) * (-1 if i & 1 else 1)
        if textured:
            key = tex
        else:                                       # colours only: the texel in the strip's middle
            w, h, rgb = textures[tex]
            u, v = sum(p[6] for p in vs) / len(vs), sum(p[7] for p in vs) / len(vs)
            key = tuple(rgb[int(v * h) % h * w + int(u * w) % w][:3])
        for k in {q[1] for q in own}:               # a triangle between two bones goes to both: no gap at the joint
            i = 0
            while i < len(vs) - 2:
                if not any(own[j][1] == k for j in range(i, i + 3)):
                    i += 1
                    continue
                e = i + 3
                while e < len(vs) and any(own[j][1] == k for j in range(e - 2, e + 1)):
                    e += 1
                run = [(vertex(k, vs[j]), vs[j][6], vs[j][7]) for j in range(i, e)]
                parts[k]["runs"].setdefault(key, []).append(((face < 0) != bool(i & 1), run))
                i = e - 2
    models = []
    for p in parts:
        vs = list(p["v"])
        if not vs:
            models.append(None)
            continue
        lo, hi = [min(v[i] for v in vs) for i in range(3)], [max(v[i] for v in vs) for i in range(3)]
        mid = [(a + b) / 2 for a, b in zip(lo, hi)]
        far = max(sum((v[i] - mid[i]) ** 2 for i in range(3)) for v in vs) ** 0.5
        poly = b""
        for n, (key, runs) in enumerate(p["runs"].items()):
            poly += ninja.material((255, 255, 255) if textured else key, not n)
            if textured:
                poly += struct.pack("<2H", 0x0408, 0x4000 | key)
            poly += ninja.strips(runs, textured)
        models.append((ninja.vertices(vs), poly + struct.pack("<H", 255), mid, far))
    return models


def beam(img):
    """Her laser's texture: the PS2's picture of start, middle and end (104 x 40), and below it a
    white square for the glow it leaves behind. sdk/faintear.c knows the places."""
    w, h, p = img
    page = [p[0][:3] + bytes(1)] * (128 * 128)
    for y in range(h):
        page[y * 128:y * 128 + w] = p[y * w:(y + 1) * w]
    for y in range(64, 112):
        page[y * 128:y * 128 + 48] = [b"\xff" * 4] * 48
    return ninja.pvr(ID + 0x713, 128, 128, page, 2)


def strokes(text, w, h, thick=1.5):
    """white letters in the thin, wide lettering of the Dreamcast's ranking screen -> rows of coverage"""
    glyph = {"F": [(0, 0, 9, 0), (0, 5, 8, 5), (0, 0, 0, 10)], "A": [(0, 10, 7, 0), (7, 0, 9, 0), (9, 0, 9, 10), (3, 6, 9, 6)],
             "I": [(5, 0, 5, 10)], "N": [(0, 0, 0, 10), (0, 0, 9, 10), (9, 0, 9, 10)], "T": [(0, 0, 10, 0), (5, 0, 5, 10)],
             "E": [(0, 0, 9, 0), (0, 5, 9, 5), (0, 10, 9, 10), (0, 0, 0, 10)],
             "R": [(0, 0, 9, 0), (9, 0, 9, 6), (0, 6, 9, 6), (4, 6, 9, 10), (0, 0, 0, 10)]}
    lines = [(1 + 18.6 * i + 1.55 * a, 3 + b, 1 + 18.6 * i + 1.55 * c, 3 + d) for i, g in enumerate(text) for a, b, c, d in glyph[g]]
    out = []
    for y in range(h):
        for x in range(w):
            best = 9.0
            for a, b, c, d in lines:
                t = max(0, min(1, ((x - a) * (c - a) + (y - b) * (d - b)) / ((c - a) ** 2 + (d - b) ** 2)))
                best = min(best, ((x - a - t * (c - a)) ** 2 + (y - b - t * (d - b)) ** 2) ** 0.5)
            out.append(max(0, min(1, thick / 2 + 0.5 - best)))
    return out


def ranking_art(art):
    """Her strip and name for the ranking's rows: 256 x 64, in the shape of the Dreamcast's
    strips (200 x 32 at 0,0) and names (168 x 16 at 0,40)."""
    w, h, p = art
    page = [bytes(4)] * (256 * 64)
    zoom, left, top = 1.2, 203 - 58 / 1.2, 201 - 17 / 1.2       # the eyes are at 203,201 of the picture
    for y in range(29):
        for x in range(200):
            inside = (y >= 8 or x >= 60 - y) and x <= 186 + y / 2 and x >= (y - 21 if y > 21 else 0)
            if not inside or (y < 8 and x < 52):
                continue
            c = (255, 236 - y, 214 - 2 * y) if (x * 7 + y // 4 * 31) % 23 > 3 else (255, 250, 236)          # the streaks behind
            if x >= 60:
                u, v = left + (x - 60) / zoom, top + y / zoom
                i, j, fx, fy = int(u), int(v), u % 1, v % 1
                four = (p[j * w + i], (1 - fx) * (1 - fy)), (p[j * w + i + 1], fx * (1 - fy)), (p[(j + 1) * w + i], (1 - fx) * fy), (p[(j + 1) * w + i + 1], fx * fy)
                a = sum(q[3] * f for q, f in four) / 255
                c = tuple(int(c[k] * (1 - a) + sum(q[k] * q[3] * f for q, f in four) / 255) for k in range(3))
            page[y * 256 + x] = bytes(min(255, k) for k in c) + bytes([255])
    for i, a in enumerate(strokes("FAINTEAR", 168, 16)):
        page[(40 + i // 168) * 256 + i % 168] = bytes((255, 255, 255, int(255 * a)))
    return ninja.pvr(ID + 0x903, 256, 64, page, 2)


def clear_art(img, number):
    """a stage clear picture: on black, as the Dreamcast's are"""
    w, h, p = img
    return ninja.pvr(ID + number, w, h, [bytes(c[k] * c[3] // 255 for k in range(3)) + bytes([255]) for c in p], 1)


def files(player, select, game, clear):
    """player, select, game, clear: name -> data, of PLAYER2.BIN, SELECT.BIN, GAME.BIN and STGCLR.BIN"""
    rig = gxx.Motion(player["FAIS08.GMK"])
    tex = [tim(player["Z_FAINTEAR.TM2"]), tim(player["Z_FAINTEAR_UNIT.TM2"])]
    low = [tim(player["Z_FAINTEAR_LOW_UNIT.TM2"]), tim(player["Z_FAINTEAR_LOW.TM2"]), tex[1]]
    out = {}
    for number, source, pics, textured in ((0x45E, "FAIS08.GMO", tex, 1), (0x45F, "FAIS_LOW_00.GMO", low, 0)):
        models = build_model(gxx.model(player[source])[0], rig, pics, textured)
        nodes = [(-1, (0, 0, 0), (0, 0, 0), ROOT)]
        for k, m in enumerate(models):
            pos, a = rig.pose(k, 0)
            nodes.append((rig.parent[k] + 1, (SCALE * pos[0], SCALE * pos[1], -SCALE * pos[2]), (-a[1], -a[0], a[2]), m))
        data, order = ninja.tree(nodes)
        out[number] = (ninja.texlist(["crt_face", "crt_pink"]) if textured else b"") + data
    for number, name in MOTIONS:
        if not name:
            out[number] = ninja.motion(60, [(None, None)] * len(order))
            continue
        m = gxx.Motion(player[name + ".GMK"])
        rows = {n: k for k, n in enumerate(m.name)}
        tracks = []
        for node in order:
            if not node:
                tracks.append((None, None))
                continue
            k = rows[rig.name[node - 1]]
            poses = [m.pose(k, f) for f in range(m.frames + 1)]
            pos = [(SCALE * p[0], SCALE * p[1], -SCALE * p[2]) for p, _ in poses]
            ang = [(-a[1], -a[0], a[2]) for _, a in poses]
            # a joint that stays as the model has it needs no track
            still = lambda rows, at, e: all(abs(v - w) < e for row in rows for v, w in zip(row, at))
            tracks.append((None if still(pos, nodes[node][1], 1e-4) else pos, None if still(ang, nodes[node][2], 1e-4) else ang))
        out[number] = ninja.motion(m.frames, tracks)
    for number, (w, h, rgb) in ((0x711, tex[0]), (0x712, tex[1])):
        out[number] = ninja.pvr(ID + number, w, h, rgb)
    out[0x713] = beam(tim(game["SYS2_29.TM2"]))                      # Crueltear has a third texture: its place is free
    for n in range(4):                                               # after stage 1 to 4: Crueltear's are 0x6A0-0x6A3
        out[0x6A0 + n] = clear_art(tim(clear["SC_FAI%02d.TM2" % (n + 1)]), 0x6A0 + n)
    for n in range(1, 21):                                           # voices: 1 and 2 on the select screen, the others in the game
        out[VOICES + n] = (select if n < 3 else player)["SOUND\\FEI_%02d.AHX" % n]
    out.update(select_art(select))
    return out


def pack(out):
    head, body, o = b"FAI1" + struct.pack("<I", len(out)), b"", 8 + 12 * len(out)
    seen = {}
    for number, data in sorted(out.items()):
        data += bytes(-len(data) & 31)
        if data not in seen:
            seen[data] = o + len(body)
            body += data
        head += struct.pack("<3I", number, seen[data], len(data))
    return head + body


def opened(read):
    """-> a function: an archive of the disc -> name -> data, for models, motions, pictures and voices"""
    prog = scenes.Program(read("SLPM_550.52"))
    return lambda path: {n: scenes.unpack(d, size) if packed else d for n, (d, size, packed) in scenes.archive(prog, read(path)).items() if n[-4:] in (".GMO", ".GMK", ".TM2", ".AHX")}


def extract(read, out):
    """read: path on the disc -> contents. Writes FAINTEAR.BIN; returns its size."""
    get = opened(read)
    data = pack(files(get("DATA/PLAYER2.BIN"), get("DATA/SELECT.BIN"), get("DATA/GAME.BIN"), get("DATA/STGCLR.BIN")))
    with open(os.path.join(out, "FAINTEAR.BIN"), "wb") as f:
        f.write(data)
    return len(data)
