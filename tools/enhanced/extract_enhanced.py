r"""extract_enhanced.py - files for the optional Enhanced extras, from your own PS2 disc.

    python extract_enhanced.py "Triggerheart Exelica Enhanced (Japan).iso" <project>\Media

Checks the disc (SLPM-55052) and writes the new arrangements of the music to
Media\data\xbox\enhanced\T<nn>.ADX, nn being the Dreamcast track each one replaces.
The sound data is copied as it is; only the ADX header is written in the older form the
Dreamcast's player knows. The anime opening is copied as OPENING.SFD,
the gallery as GALLERY*.BIN, GALLERY.ADX and CG\*.BIN, all unchanged.
The story scenes go to SCENE (see scenes.py). Faintear, as a player: FAINTEAR.BIN (faintear.py),
and this port's guest, Onion Mastori, who borrows her motions: ONION.BIN (onion.py). Delete the folder to go back to a build without the extras.
"""
import os
import shutil
import struct
import sys

import faintear
import onion
import scenes
import story

# PS2 file -> Dreamcast track (AFS index), loops. The XBLA release has the same
# recordings and names each pair (exe_st1 / exe_st1n), which confirms the list.
TRACKS = [("EXE_BOS2", 0, 1), ("EXE_BOS1", 1, 1), ("EXE_SROL", 10, 0), ("EXE_MENU", 13, 1), ("EXE_END", 14, 1),
          ("EXE_GOVR", 15, 0), ("EXE_LBOS", 16, 1), ("EXE_PSEL", 18, 1), ("EXE_SCLR", 19, 0), ("EXE_ST1", 20, 1), ("EXE_ST2", 22, 1),
          ("EXE_ST3", 24, 1), ("EXE_ST4", 26, 1), ("EXE_ST5", 28, 1)]


def find(f, path):
    f.seek(16 * 2048)
    pvd = f.read(2048)
    if pvd[1:6] != b"CD001":
        sys.exit("This is not a disc image (.iso).")
    lba, size = struct.unpack("<I", pvd[158:162])[0], struct.unpack("<I", pvd[166:170])[0]
    for part in path.split("/"):
        f.seek(lba * 2048)
        d, i, hit = f.read(size), 0, None
        while i < size:
            n = d[i]
            if not n:
                i = (i // 2048 + 1) * 2048
                continue
            if d[i + 33:i + 33 + d[i + 32]].split(b";")[0].decode("latin1") == part:
                hit = struct.unpack("<I", d[i + 2:i + 6])[0], struct.unpack("<I", d[i + 10:i + 14])[0]
            i += n
        if not hit:
            return None
        lba, size = hit
    return lba, size


def names(f, folder):
    lba, size = find(f, folder)
    f.seek(lba * 2048)
    d, i, out = f.read(size), 0, []
    while i < size:
        if not d[i]:
            i = (i // 2048 + 1) * 2048
            continue
        if d[i + 32] > 1:
            out.append(d[i + 33:i + 33 + d[i + 32]].split(b";")[0].decode("latin1"))
        i += d[i]
    return sorted(out)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    out = os.path.join(sys.argv[2], "data", "xbox", "enhanced")
    with open(sys.argv[1], "rb") as f:
        if not find(f, "SLPM_550.52"):
            sys.exit("This is not Triggerheart Exelica Enhanced (SLPM-55052).")
        os.makedirs(out, exist_ok=True)
        for name, track, loops in TRACKS:
            at = find(f, "MEDIA/BGM1/%s.ADX" % name)
            if not at:
                sys.exit("MEDIA/BGM1/%s.ADX is missing: a bad disc image?" % name)
            f.seek(at[0] * 2048)
            b = bytearray(f.read(at[1]))
            if b[:2] != b"\x80\x00" or b[18] != 4 or b[19] != 0 or struct.unpack(">H", b[2:4])[0] < 0x34:
                sys.exit("%s.ADX is not in the expected form." % name)
            data = struct.unpack(">H", b[2:4])[0] - 2           # "(c)CRI" ends where the sound starts
            loop = bytes(b[0x20:0x38]) if loops else b""
            b[0x14:data] = loop + bytes(data - 0x14 - len(loop))
            b[18] = 3
            with open(os.path.join(out, "T%02d.ADX" % track), "wb") as o:
                o.write(b)
            print("T%02d.ADX  %s  %.1f MB" % (track, name, len(b) / 1e6))
        at = find(f, "MEDIA/OPENING.SFD")
        if at:
            f.seek(at[0] * 2048)
            left = at[1]
            with open(os.path.join(out, "OPENING.SFD"), "wb") as o:
                while left:
                    d = f.read(min(left, 1 << 22))
                    if not d:
                        sys.exit("The disc image is cut short.")
                    o.write(d)
                    left -= len(d)
            print("OPENING.SFD  %.0f MB" % (at[1] / 1e6))
        n = 0
        os.makedirs(os.path.join(out, "CG"), exist_ok=True)
        extra = [("DATA/GALLERY%s.BIN" % c, "GALLERY%s.BIN" % c) for c in "ECFO"] + [("MEDIA/BGM2/EXE_GALL.ADX", "GALLERY.ADX")]
        for d, a in (("OTH", 0), ("EXE", 100), ("CRU", 200), ("FAI", 300)):
            extra += [("CG/%s/CG%03d%s.BIN" % (d, a + i, v), "CG/CG%03d%s.BIN" % (a + i, v)) for i in range(1, 20) for v in "ABCD"]
        for src, dst in extra:
            at = find(f, src)
            if at:
                f.seek(at[0] * 2048)
                with open(os.path.join(out, dst), "wb") as o:
                    o.write(f.read(at[1]))
                n += 1
        print("Gallery: %d files" % n)

        def read(path):
            at = find(f, path)
            if not at:
                sys.exit("%s is missing: a bad disc image?" % path)
            f.seek(at[0] * 2048)
            return f.read(at[1])
        print("Story: %d scenes" % scenes.extract(read, lambda folder: names(f, folder), out))
        print("Faintear: %.1f MB" % (faintear.extract(read, out) / 1e6))
        print("Onion Mastori: %.1f MB" % (onion.extract(read, out) / 1e6))
    # our English text for the scenes, for the English version
    here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "english", "scene")
    for who in scenes.WHO:
        if os.path.isdir(os.path.join(here, who)):
            to = os.path.join(sys.argv[2], "data", "xbox", "en", "enhanced", "scene", who)
            os.makedirs(to, exist_ok=True)
            for t in os.listdir(os.path.join(here, who)):
                shutil.copyfile(os.path.join(here, who, t), os.path.join(to, t))
    story.build(sys.argv[2])
    print("Done. Rebuild the project so the new files go on the disc image.")


if __name__ == "__main__":
    main()
