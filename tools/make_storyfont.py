#!/usr/bin/env python3
"""Build tools/enhanced/story_font.dat: the letters of the guests' story scenes in Japanese
(english/story/*_ja.txt), for tools/enhanced/story.py, which has to do without Pillow.
Letters as on the PS2's font sheets: 20 x 22, 16 shades. From Noto Sans CJK JP (SIL OFL 1.1).

Usage: make_storyfont.py <NotoSansCJK-Medium.ttc or similar>
"""
import glob
import os
import struct
import sys

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
chars = set("「」【】　")
for path in glob.glob(os.path.join(HERE, "..", "english", "story", "*_ja.txt")):
    for line in open(path, encoding="utf8"):
        if line[0] not in "#[":
            chars |= {c for c in line.strip().replace(": ", "") if ord(c) > 0x7F}
font = ImageFont.truetype(sys.argv[1], 19, index=0)
out = struct.pack("<I", len(chars))
for c in sorted(chars):
    im = Image.new("L", (20, 22), 0)
    ImageDraw.Draw(im).text((10, 18), c, fill=255, font=font, anchor="ms")
    p = [min(15, v * 16 // 256) for v in im.getdata()]
    code = c.encode("cp932")
    if len(code) != 2:
        raise SystemExit("not in the game's character set: " + c)
    out += code + bytes(p[i] | p[i + 1] << 4 for i in range(0, 440, 2))
with open(os.path.join(HERE, "enhanced", "story_font.dat"), "wb") as f:
    f.write(out)
print(len(chars), "letters")
