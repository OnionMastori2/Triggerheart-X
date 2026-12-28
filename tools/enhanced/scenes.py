"""scenes.py - the PS2 version's story scenes, for extract_enhanced.py.

EVENT/<who><n>/<scene>.BIN holds one scene each: script, font sheet, voices, pictures. The
script names voices and pictures by number; the tables that say which files those are sit in
the PS2 program. Each scene is written as SCENE/<who>/<scene>.SCN with the numbers resolved:

    "SCN1", u32 count, then per file: char type, u8 0, u16 number, u32 offset, u32 size,
    u32 packed (0 = not packed)
    types: T script, I list of the font sheet's characters, F font sheet, V voice, S sound
    effect, P picture

The files' contents are unchanged, except that the voices' simple XOR scrambling is taken off.
"""
import os
import re
import struct

WHO = ("EXE", "CRU", "FAI")
BASE, OFF = 0x100000, 0x80              # the program's load address and where it starts in the file
KEY = 0x39CDD0                          # 256 bytes: the scrambling key
IMAGES, VOICES, EFFECTS = 0x369CD0, 0x369CE0, 0x369CF0      # one table each per character
MUSIC = ("EXE_PU", "EXE_OP", "EXE_N1", "EXE_N2", "EXE_ED1", "EXE_ED2", "EXE_VA")


class Program:
    def __init__(self, data):
        self.b = data
        self.names = {}                 # address of a loaded file's slot -> its name
        for a in range(0x36E000, 0x383000, 4):
            kind, folder, name = self.w(a), self.w(a + 4), self.w(a + 8)
            if kind in (6, 9, 10, 12) and 0x3AA000 < folder < 0x3B8000 and 0x3AA000 < name < 0x3B8000:
                self.names[self.w(a + 24)] = self.s(name)

    def w(self, a):
        o = a - BASE + OFF
        return struct.unpack_from("<I", self.b, o)[0] if 0 <= o <= len(self.b) - 4 else 0

    def s(self, a):
        o = a - BASE + OFF
        return self.b[o:self.b.index(b"\0", o)].decode("cp932", "replace").upper()

    def image(self, who, n):
        return self.names.get(self.w(self.w(IMAGES + 4 * who) + 32 * n))

    def voice(self, who, n):
        return self.names.get(self.w(self.w(VOICES + 4 * who) + 4 * n))

    def effect(self, who, n):
        return self.names.get(self.w(self.w(EFFECTS + 4 * who) + 4 * n))


def archive(prog, b):
    """name -> (contents as stored but unscrambled, size, packed?)"""
    n = struct.unpack_from("<I", b, 16)[0]
    table = 32 + n * 32
    base = table + n * 24
    key = prog.b[KEY - BASE + OFF:][:256]
    out, pos = {}, 0
    for i in range(n):
        k, _, size, packed, method, off = struct.unpack_from("<6I", b, table + 24 * i)
        name = b[32 + 32 * k:64 + 32 * k].split(b"\0")[0].decode("latin1").upper()
        d = b[base + off:base + off + packed]
        if method == 0:
            a = ((size >> 8 & 255) + 5 & 255) or 5
            d = bytes(c ^ (key[(pos + j) & 255] | a) for j, c in enumerate(d))[:size]
            pos += packed
        out[name] = (d, size, method == 2)
    return out


def unpack(d, size):
    ring, r, o, i, f = bytearray(4096), 0xFEE, bytearray(), 0, 0
    d += bytes(4)
    while len(o) < size:
        f >>= 1
        if not f & 0x100:
            f = d[i] | 0xFF00
            i += 1
        if f & 1:
            c = [d[i]]
            i += 1
        else:
            a, c = d[i] | (d[i + 1] & 0xF0) << 4, None
            n = (d[i + 1] & 15) + 3
            i += 2
        for k in range(1 if c else n):
            v = c[0] if c else ring[(a + k) & 4095]
            o.append(v)
            ring[r] = v
            r = (r + 1) & 4095
    return bytes(o[:size])


# The PS2 shows Faintear's PST1_OP and PST1_ED during a short prologue stage that isn't ported:
# they get the opening's picture of the Carnadyne, and its music, to be shown right after it.
BACKDROP = "<EXE_PU><CG1 26 0 0><CG2 27 0 112><CG3 28 0 224><CG4 29 0 336>"


def scene(prog, who, stem, data, behind=None):
    """The .SCN file, and what the script asks for that isn't there. behind: the scene archive
    with the pictures of BACKDROP"""
    files = archive(prog, data)
    d, size, packed = files[stem + ".TXT"]
    script = (unpack(d, size) if packed else d).decode("cp932", "replace")
    if behind:
        script = BACKDROP + script
        d = script.encode("cp932", "replace")
        files[stem + ".TXT"] = d, len(d), False
        for n, f in archive(prog, behind).items():
            files.setdefault(n, f)
    items, missing = [("T", 0, stem + ".TXT"), ("I", 0, stem + ".INC"), ("F", 0, stem + ".TM2")], []
    wanted = set()
    for tag in re.findall(r"<([^>]*)>", script):
        a = tag.split()
        if len(a) < 2 or not a[1].isdigit():
            continue
        n = int(a[1])
        if a[0] in ("VOICE", "VOICE_WAIT"):
            name = prog.voice(who, n)
            wanted.add(("V", n, name and name + (".AHX" if name + ".AHX" in files else ".ADX")))
        elif a[0] in ("SE", "SE_WAIT", "SE_LONGWAIT"):
            name = prog.effect(who, n)
            wanted.add(("S", n, name and name + (".ADX" if name + ".ADX" in files else ".AHX")))
        elif re.fullmatch(r"(CG|SCROLL)\d", a[0]):
            name = prog.image(who, n)
            wanted.add(("P", n, name and name + ".TM2"))
    items += sorted(wanted, key=lambda t: (t[0], t[1]))
    table, body, at, where = b"", b"", 0, {}
    kept = [i for i in items if i[2] in files]
    missing = [i for i in items if i[2] not in files]
    head = 8 + 16 * len(kept)
    for kind, n, name in kept:
        d, size, packed = files[name]
        if name not in where:
            where[name] = head + len(body)
            body += d
        table += struct.pack("<cBHIII", kind.encode(), 0, n, where[name], size, len(d) if packed else 0)
    return b"SCN1" + struct.pack("<I", len(kept)) + table + body, missing


def extract(read, listing, out, log=print):
    """read(path) -> bytes or None; listing(folder) -> file names."""
    prog = Program(read("SLPM_550.52"))
    n = 0
    for who, folder in enumerate(WHO):
        os.makedirs(os.path.join(out, "SCENE", folder), exist_ok=True)
        for part in "012":
            for f in listing("EVENT/%s%s" % (folder, part)):
                behind = read("EVENT/FAI0/%s" % f.upper().replace(f[:-4].upper(), "ST1_OP")) if folder == "FAI" and f.upper().startswith("PST1") else None
                data, missing = scene(prog, who, f[:-4].upper(), read("EVENT/%s%s/%s" % (folder, part, f)), behind)
                for m in missing:
                    log("   %s %s: no %s %d (%s)" % (folder, f, m[0], m[1], m[2]))
                with open(os.path.join(out, "SCENE", folder, f[:-4].upper() + ".SCN"), "wb") as o:
                    o.write(data)
                n += 1
    for name, src in [("FACES.BIN", "DATA/GAME_SEQ.BIN")] + [(m + ".ADX", "MEDIA/BGM2/%s.ADX" % m) for m in MUSIC]:
        with open(os.path.join(out, "SCENE", name), "wb") as o:
            o.write(read(src))
    return n
