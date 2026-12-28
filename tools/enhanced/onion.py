"""onion.py - Onion Mastori, this port's guest character, as ONION.BIN: the same kind of file
as Faintear's (faintear.py), read by sdk/faintear.c.

His model, textures and pictures are this port's own and come ready made (onion.dat, made by
tools/onion). He moves on Faintear's skeleton, so his motions are made here, from the PS2
disc; that is why he needs the Enhanced extras. His voice comes from onion_voices.dat if it
is there; without it he is silent.
"""
import math
import os
import struct

import faintear
import gxx
import ninja

HERE = os.path.dirname(os.path.abspath(__file__))
SCALE = 1.2 * faintear.SCALE                        # as large as she is, ears and tail aside (tools/onion/mk.py has it too)
TAIL = [22, 23, 24, 25, 26]                         # her left pigtail's joints are his tail
NEAR = {32: (1.15, 0.45), 33: (1.15, 0.45)}         # the two units: beside him rather than ahead (x, z)


def unpack(path):
    with open(path, "rb") as f:
        b = f.read()
    return {n: b[o:o + size] for n, o, size in (struct.unpack_from("<3I", b, 8 + 12 * i) for i in range(struct.unpack_from("<I", b, 4)[0]))}


def turn(rest, now):
    """how a joint has turned from its rest: angles (x, y, z), as Ninja applies them"""
    a, b = gxx.matrix((0, 0, 0), rest)[0], gxx.matrix((0, 0, 0), now)[0]
    m = [[sum(a[k][i] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]
    return math.asin(max(-1, min(1, -m[1][2]))), math.atan2(m[0][2], m[2][2]), math.atan2(m[1][0], m[1][1])


def files(player):
    rig = gxx.Motion(player["FAIS08.GMK"])
    out = unpack(os.path.join(HERE, "onion.dat"))
    t = struct.unpack("<15f", out.pop(0x3000)[:60])
    tail = [t[3 * i:3 * i + 3] for i in range(5)]
    base = [rig.bind()[1][1]] + tail                # the hips, then each joint: where it is at rest

    def place(m, k, frame):
        """position and angles of joint k at a frame"""
        p, a = m.pose(k, frame)
        if rig.name[k] in names:
            i = names[rig.name[k]]
            return tuple(SCALE * (base[i + 1][q] - base[i][q]) for q in range(3)), turn(rig.rest[TAIL[i]][1], a)
        fx, fz = NEAR.get(k, (1, 1))
        return (SCALE * p[0] * fx, SCALE * p[1], -SCALE * p[2] * fz), (-a[1], -a[0], a[2])
    names = {rig.name[k]: i for i, k in enumerate(TAIL)}
    parent = [1 if k == TAIL[0] else p for k, p in enumerate(rig.parent)]
    for number, source in ((0x45E, 0x1000), (0x45F, 0x2000)):
        nodes = [(-1, (0, 0, 0), (0, 0, 0), faintear.ROOT)]
        for k in range(len(rig.name)):
            d, mdl = out.pop(source + k, None), None
            if d:
                x, y, z, far, nv, np = struct.unpack_from("<4f2I", d)
                mdl = d[24:24 + nv], d[24 + nv:24 + nv + np], (x, y, z), far
            nodes.append((parent[k] + 1, *place(rig, k, 0), mdl))
        data, order = ninja.tree(nodes)
        out[number] = (ninja.texlist(["crt_face", "crt_pink"]) if source == 0x1000 else b"") + data
    for number, name in faintear.MOTIONS:
        if not name:
            out[number] = ninja.motion(60, [(None, None)] * len(order))
            continue
        m = gxx.Motion(player[name + ".GMK"])
        rows = {n: k for k, n in enumerate(m.name)}
        tracks = [(None, None)]
        for node in order[1:]:
            both = [place(m, rows[rig.name[node - 1]], f) for f in range(m.frames + 1)]
            still = lambda rows, at, e: all(abs(v - w) < e for row in rows for v, w in zip(row, at))
            pos, ang = [b[0] for b in both], [b[1] for b in both]
            tracks.append((None if still(pos, nodes[node][1], 1e-4) else pos, None if still(ang, nodes[node][2], 1e-4) else ang))
        out[number] = ninja.motion(m.frames, tracks)
    voices = os.path.join(HERE, "onion_voices.dat")
    if os.path.exists(voices):
        out.update(unpack(voices))
    return out


def extract(read, out):
    """read: path on the disc -> contents. Writes ONION.BIN; returns its size."""
    data = faintear.pack(files(faintear.opened(read)("DATA/PLAYER2.BIN")))
    with open(os.path.join(out, "ONION.BIN"), "wb") as f:
        f.write(data)
    return len(data)
