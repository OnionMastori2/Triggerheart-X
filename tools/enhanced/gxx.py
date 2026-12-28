"""gxx.py - reads the PS2 version's models (.GMO, "GXXM0101") and motions (.GMK, "GXXS0101").

A model is strips of vertices in the bind pose, and for each bone the vertices it moves. A
motion is a LightWave scene: a null, a camera, then one object per bone with its rest
position and rest angles (heading, pitch, bank), its parent, and 13 channels of keys
(position, angles, scale; time in seconds, TCB tangents already worked out).
z is negated on loading, as the PS2 program does (1A9728 and on): right-handed after that.
"""
import math
import struct


def _name(b):
    return b.split(b"\0")[0].decode("latin1")


def model(b):
    """-> [(strips, bones)], one per layer; strip = (texture, [(x,y,z,nx,ny,nz,u,v)]); bones = {name: [(weight, strip, vertex)]}"""
    if b[:8] != b"GXXM0101":
        raise ValueError("not a GMO")
    layers, o = [], 32
    for _ in range(struct.unpack_from("<I", b, 24)[0]):
        nstrip, _, nbone = struct.unpack_from("<3I", b, o + 4)
        o += 40
        strips, bones = [], {}
        for _ in range(nstrip):
            n, _, tex = struct.unpack_from("<3I", b, o + 4)
            o += 20
            vs = []
            for i in range(n):
                v = struct.unpack_from("<3f2I3f2I2f", b, o + 48 * i)
                vs.append((v[0], v[1], -v[2], v[5], v[6], -v[7], v[10], v[11]))
            o += 48 * n
            strips.append((tex, vs))
        for _ in range(nbone):
            n = struct.unpack_from("<I", b, o + 84)[0]
            bones[_name(b[o:o + 80])] = [struct.unpack_from("<fII", b, o + 88 + 12 * i) for i in range(n)]
            o += 88 + 12 * n
        layers.append((strips, bones))
    return layers


def mul(a, b):
    """3x4 matrices, as (rotation rows, translation)"""
    return ([[sum(a[0][i][k] * b[0][k][j] for k in range(3)) for j in range(3)] for i in range(3)],
            [sum(a[0][i][k] * b[1][k] for k in range(3)) + a[1][i] for i in range(3)])


def matrix(pos, hpb):
    h, p, b = -hpb[0], -hpb[1], hpb[2]
    y = [[math.cos(h), 0, math.sin(h)], [0, 1, 0], [-math.sin(h), 0, math.cos(h)]]
    x = [[1, 0, 0], [0, math.cos(p), -math.sin(p)], [0, math.sin(p), math.cos(p)]]
    z = [[math.cos(b), -math.sin(b), 0], [math.sin(b), math.cos(b), 0], [0, 0, 1]]
    zero = [0, 0, 0]
    return mul(mul((y, zero), (x, zero)), (z, zero))[0], [pos[0], pos[1], -pos[2]]


def value(keys, t):
    if not keys:
        return 0.0
    if t <= keys[0][0]:
        return keys[0][2]
    for a, b in zip(keys, keys[1:]):
        if t < b[0]:
            u = (t - a[0]) / (b[0] - a[0])
            s = u * u * (3 - 2 * u)
            return (1 - s) * a[2] + s * b[2] + (u ** 3 - 2 * u * u + u) * a[7] + (u ** 3 - u * u) * b[6]
    return keys[-1][2]


class Motion:
    def __init__(self, b):
        if b[:8] != b"GXXS0101":
            raise ValueError("not a GMK")
        skip = sum(struct.unpack_from("<2I", b, 16))
        n, o = struct.unpack_from("<I", b, 24)[0] + skip, 0x28
        self.name, self.parent, self.rest, self.keys, self.frames = [], [], [], [], 0
        for k in range(n):
            mode, _, frames = struct.unpack_from("<3I", b, o)
            rest, parent, nchild = struct.unpack_from("<6f", b, o + 0x64), struct.unpack_from("<i", b, o + 0x80)[0], struct.unpack_from("<I", b, o + 0x84)[0]
            name = _name(b[o + 16:o + 96])
            o += 0x150
            ch = []
            if not mode:
                raise ValueError("a motion of matrices")
            for _ in range(13):
                nk = struct.unpack_from("<I", b, o + 8)[0]
                ch.append([struct.unpack_from("<10f", b, o + 20 + 40 * i) for i in range(nk)])
                o += 20 + 40 * nk
            o += 4 * nchild
            if k < skip:
                continue
            self.name.append(name)
            self.parent.append(parent)
            self.rest.append((rest[:3], rest[3:]))
            self.keys.append(ch)
            self.frames = max(self.frames, frames)

    def pose(self, k, frame):
        """bone k's position and (heading, pitch, bank) at a frame (60 a second)"""
        c = [value(ch, frame / 60.0) for ch in self.keys[k][:6]]
        return c[:3], c[3:]

    def bind(self):
        """each bone's matrix in the bind pose"""
        out = {}

        def get(k):
            if k not in out:
                m = matrix(*self.rest[k])
                out[k] = m if self.parent[k] < 0 else mul(get(self.parent[k]), m)
            return out[k]
        return [get(k) for k in range(len(self.name))]
