"""scene_text.py - for translating the story scenes (sdk/scene.c).

    python scene_text.py dump  <scene.SCN>              the Japanese text, one line per page
    python scene_text.py check <scene.SCN> <scene.TXT>  does the English file fit the scene?

One line per page that has text: "Name|piece|piece...", a piece ending at a command or a
line's end. A page without a name starts with "|". Lines starting with # are comments.
"""
import re
import struct
import sys

import scenes


def pages(path):
    b = open(path, "rb").read()
    for i in range(struct.unpack_from("<I", b, 4)[0]):
        kind, _, _, off, size, packed = struct.unpack_from("<cBHIII", b, 8 + 16 * i)
        if kind == b"T":
            t = b[off:off + (packed or size)]
            t = (scenes.unpack(t, size) if packed else t).decode("cp932", "replace")
    out = []
    for page in t.split("<END>")[0].split("\\"):
        pieces = [p for p in re.split(r"<[^>]*>|[\r\n]+", page) if p]
        if pieces:
            named = pieces[0].startswith("\u3010")
            out.append((pieces[0] if named else "", pieces[1:] if named else pieces))
    return out


def main():
    jp = pages(sys.argv[2])
    if sys.argv[1] == "dump":
        for name, p in jp:
            print("|".join([name] + p))
        return
    en = [l.rstrip("\r\n") for l in open(sys.argv[3], encoding="ascii") if l.strip() and l[0] != "#"]
    bad = 0
    for i in range(max(len(jp), len(en))):
        a = jp[i] if i < len(jp) else None
        b = en[i].split("|") if i < len(en) else None
        if not a or not b or len(b) - 1 != len(a[1]) or bool(b[0]) != bool(a[0]):
            print("page %d: %s <> %s" % (i + 1, a, b))
            bad += 1
        elif sum(len(x) + 1 for x in b[1:]) > 4 * 40:
            print("page %d: long (%d letters)" % (i + 1, sum(len(x) + 1 for x in b[1:])))
            bad += 1
    print("%d pages, %d to look at" % (len(jp), bad))


if __name__ == "__main__":
    main()
