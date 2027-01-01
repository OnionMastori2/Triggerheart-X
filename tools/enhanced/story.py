"""story.py - Story Mode for the guests: Onion Mastori (ONI) and Niigi Gorgeous Blue (NII).

Used by extract_enhanced.py and niigi.py. Their stories are ours: english/story/onion.txt and
niigi.txt, and in Japanese onion_ja.txt and niigi_ja.txt (the same boxes in the same order; new
letters need tools/make_storyfont.py and tools/make_fontrom.py). Each scene there is written as the PS2's own are (see scenes.py), so sdk/scene.c
and sdk/talk.c play it like one: SCENE/<who>/<scene>.SCN with the commands, pictures and
Japanese text, and the English version's text as .TXT. The scenes have the names of Faintear's:

    STn_OP before stage n, N_END and T_END the endings (after a continue, without one)
    ST1_1, ST2_1, ST3_1, ST4_1, ST5_1 during a stage; ST1_4, ST3_2, ST4_2, ST5_2 at its boss
    ST1_9, ST3_5, ST5_3 the copy comes, ST1_13, ST3_8, ST5_6 she leaves; ST5_4, ST5_5 in that fight
    ST2_6, ST4_6 after the boss; N_BS_OP1, N_BS_OP2 before the last boss, N_BS_ED1-3 and
    T_BS_ED1 (no continue) after it

Pictures come from onion_story.dat (ours, made by tools/onion/story_art.py), from the PS2's
scenes, and, with Niigi in them, are put together from her disc. SCENE/ONI.BIN and NII.BIN
hold the portraits.
"""
import os
import re
import struct
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
TEXT = os.path.join(HERE, "..", "..", "english", "story")
W, H = 640, 448
STORIES = (("ONI", "onion.txt"), ("NII", "niigi.txt"))

# mood -> portrait, for each speaker; the first is the usual one. Without a tag: no portrait, only the name.
FACES = {
    "Onion": ("FACE_ONI", {"": 0, "happy": 1, "shock": 2, "fight": 3, "sad": 4, "wonder": 5, "unseen": None}),
    "Niigi": ("FACE_NII", {"": 0, "bold": 1, "cheer": 2, "soft": 3}),
    "Exelica": ("FACE_EXE", {"": 6, "happy": 5, "shock": 3, "fight": 0, "sad": 10}),
    "Crueltear": ("FACE_CRU", {"": 0, "happy": 7, "fight": 3}),
    "The Copy": ("FACE_IMI", {"": 0, "angry": 7, "annoyed": 3, "hurt": 8, "soft": 5, "shock": 10, "happy": 5}),
    "Ver'mith": (None, {"": 0}), "Senpai": (None, {"": 0}),
}
JAPANESE = {"Onion": "オニオン", "Niigi": "ニーギ", "Exelica": "エグゼリカ", "Crueltear": "クルエルティア", "The Copy": "イミテイト", "Ver'mith": "ヴァーミス", "Senpai": "先輩"}
OURS = {"onitopia": 0x100, "onion_alarm": 0x101, "onion_fly": 0x102, "duo_day": 0x103, "duo_dusk": 0x104, "onion_storm": 0x105,
        "onitopia_night": 0x106, "onion_night": 0x107, "sky": 0x108, "city": 0x109, "dusk": 0x10A, "storm": 0x10B, "duo_storm": 0x10C, "city_red": 0x10D}
THEIRS = {"vermith": ("FAI", "ST3_OP", 46), "crueltear": ("CRU", "ST4_OP", 70), "family": ("EXE", "ST2_OP", 87),
          "town": ("EXE", "ST1_OP", 59)}      # four strips of 112 lines each


def pack(d):
    """in the archives' packing, without looking for repetitions: 8 bytes as they are after each FF"""
    return b"".join(b"\xff" + d[i:i + 8] for i in range(0, len(d), 8))


def tim(w, h, pixels, palette=None):
    """a TIM2 picture: 256 colours, or RGB"""
    clut = b"".join(palette[i:i + 3] + b"\x80" for i in range(0, 768, 3)) if palette else b""
    head = struct.pack("<3I2H4B2H", 48 + len(clut) + len(pixels), len(clut), len(pixels), 48, 256 if palette else 0,
                       0, 1, 0x83 if palette else 0, 5 if palette else 2, w, h)
    return b"TIM2\x04\x00\x01\x00" + bytes(8) + head + bytes(48 - len(head)) + pixels + clut


def ours():
    """onion_story.dat: number -> (width, height, palette, pixels)"""
    with open(os.path.join(HERE, "onion_story.dat"), "rb") as f:
        b = f.read()
    out = {}
    for i in range(struct.unpack_from("<I", b, 4)[0]):
        n, o, size = struct.unpack_from("<3I", b, 8 + 12 * i)
        d = zlib.decompress(b[o:o + size])
        w, h = struct.unpack_from("<2H", d)
        out[n] = w, h, d[4:772], d[772:]
    return out


def rgb(p):
    w, h, palette, pixels = p
    c = [palette[3 * i:3 * i + 3] for i in range(256)]
    return bytearray(b"".join(c[i] for i in pixels))


def over(back, drawing, w, h, left, top=0):
    """a drawing (RGBA tuples) onto a picture (RGB)"""
    for y in range(h):
        for x in range(w):
            c = drawing[y * w + x]
            if c[3] and 0 <= x + left < W and 0 <= y + top < H:
                o = 3 * ((y + top) * W + x + left)
                for q in range(3):
                    back[o + q] = (c[q] * c[3] + back[o + q] * (255 - c[3])) // 255
    return back


def faces(path, pictures):
    """portraits, 64 x 128, as an archive like the PS2's FACES.BIN"""
    names, table, body = b"", b"", b""
    for i, p in enumerate(pictures):
        d = tim(64, 128, p[3], p[2])
        z = pack(d)
        names += (b"P%02d.TM2" % i).ljust(32, b"\0")
        table += struct.pack("<6I", i, 0, len(d), len(z), 2, len(body))
        body += z
    with open(path, "wb") as f:
        f.write(b"GGXArchiver1.00\0" + struct.pack("<2I", len(pictures), len(pictures)) + bytes(8) + names + table + body)


def strips(folder, who, scene, first):
    """a picture of a PS2 scene: its four files as they are packed there"""
    with open(os.path.join(folder, who, scene + ".SCN"), "rb") as f:
        b = f.read()
    out = {}
    for i in range(struct.unpack_from("<I", b, 4)[0]):
        kind, _, n, o, size, packed = struct.unpack_from("<cBHIII", b, 8 + 16 * i)
        if kind == b"P" and first <= n < first + 4:
            out[n - first] = size, packed, b[o:o + (packed or size)]
    return [out[i] for i in range(4)]


def read(path):
    """scene -> its boxes: (commands before it, speaker, mood, text)"""
    out, now, before = {}, None, []
    with open(path, encoding="ascii") as f:
        for number, line in enumerate(f, 1):
            line = line.strip()
            m = re.fullmatch(r"([A-Z][A-Za-z' ]*?)(?: ([a-z]+))?: (.+)", line)
            if not line or line[0] == "#":
                continue
            if line[0] == "[":
                now = out[line[1:-1]] = []
            elif line[0] == "@":
                before.append(line[1:].split())
            elif m and m[1] in FACES and (m[2] or "") in FACES[m[1]][1] and "|" not in line and now is not None:
                now.append((before, m[1], m[2] or "", m[3]))
                before = []
            else:
                raise SystemExit("%s, line %d can't be read: %s" % (os.path.basename(path), number, line))
    return out


def read_japanese(path, boxes):
    """the Japanese text of the boxes: scene -> lines"""
    out, now = {}, None
    with open(path, encoding="utf8") as f:
        for number, line in enumerate(f, 1):
            line = line.strip()
            if not line or line[0] == "#":
                continue
            if line[0] == "[":
                now = line[1:-1]
                out[now] = []
                continue
            name, _, words = line.partition(": ")
            at = len(out[now])
            if at >= len(boxes.get(now, ())) or JAPANESE[boxes[now][at][1]] != name:
                raise SystemExit("%s, line %d: not who speaks there in English" % (os.path.basename(path), number))
            out[now].append(words)
    for scene in boxes:
        if len(out.get(scene, ())) != len(boxes[scene]):
            raise SystemExit("%s: [%s] hasn't as many boxes as in English" % (os.path.basename(path), scene))
    return out


NO_START = "、。，．！？…）」』・ー～ぁぃぅぇぉっゃゅょァィゥェォッャュョ"


def wrap(t, width=26):
    """lines as in the PS2's scenes: later ones a letter in"""
    lines = []
    while len(t) > width - bool(lines):
        n = width - bool(lines)
        while n > 1 and (t[n] in NO_START or t[n - 1] in "「（"):
            n -= 1
        lines.append(t[:n])
        t = t[n:].lstrip("\u3000")
    return "\r\n\u3000".join(lines + [t])


def sheet(text):
    """the letters of a scene: the list (.INC) and the picture of them, as on the PS2"""
    with open(os.path.join(HERE, "story_font.dat"), "rb") as f:
        b = f.read()
    shapes = {b[4 + 222 * i:6 + 222 * i]: b[6 + 222 * i:226 + 222 * i] for i in range(struct.unpack_from("<I", b)[0])}
    used = []
    for c in text:
        c = c.encode("cp932")
        if len(c) == 2 and c not in used:
            if c not in shapes:
                raise SystemExit("story_font.dat lacks %s: run tools/make_storyfont.py" % c.decode("cp932"))
            used.append(c)
    rows = (len(used) + 11) // 12
    w, h = 256, (22 * rows + 15) // 16 * 16
    px = bytearray(w // 2 * h)
    for i, c in enumerate(used):
        for y in range(22):
            o = (i // 12 * 22 + y) * 128 + i % 12 * 10
            px[o:o + 10] = shapes[c][10 * y:10 * y + 10]
    clut = b"".join(bytes((255, 255, 255, (i * 128 + 7) // 15)) for i in range(16))
    head = struct.pack("<3I2H4B2H", 48 + 64 + len(px), 64, len(px), 48, 16, 0, 1, 3, 4, w, h)
    return (b" 20, 22,  12, %d,  %d\r\n" % (rows, len(used))) + b"".join(used), b"TIM2\x04\x00\x01\x00" + bytes(8) + head + bytes(48 - len(head)) + bytes(px) + clut


def build(media, niigi=None, log=print):
    """media: the project's Media folder. niigi: from niigi.py, her portraits and her pictures by name."""
    folder = os.path.join(media, "data", "xbox", "enhanced", "SCENE")
    text = os.path.join(media, "data", "xbox", "en", "enhanced", "scene")
    if not os.path.exists(os.path.join(folder, "FAI", "ST3_OP.SCN")):
        return log("Story Mode for the guests needs the Enhanced extras first (extract_enhanced.py).")
    if niigi is None and os.path.exists(os.path.join(folder, "NII.BIN")):
        return log("Story Mode for the guests: kept as niigi.py made it (run it again after a change).")
    own = ours()
    faces(os.path.join(folder, "ONI.BIN"), [own[0x10 + i] for i in range(6)])
    if niigi:
        faces(os.path.join(folder, "NII.BIN"), niigi[0])
    made = {}

    def picture(name):
        if name not in made:
            if niigi and name in niigi[1]:
                d = tim(W, H, bytes(niigi[1][name]))
            elif name in THEIRS:
                made[name] = strips(folder, *THEIRS[name])
                return made[name]
            else:
                p = own[OURS[name]]
                d = tim(W, H, p[3], p[2])
            made[name] = [(len(d), 0, pack(d))]
        return made[name]

    total = 0
    for who, source in STORIES[:2 if niigi else 1]:
        for d in (folder, text):
            os.makedirs(os.path.join(d, who), exist_ok=True)
        story = read(os.path.join(TEXT, source))
        japanese = read_japanese(os.path.join(TEXT, source.replace(".", "_ja.")), story)
        for scene, boxes in story.items():
            script, english, used = "", "# from english/story/%s (tools/enhanced/story.py)\n" % source, []
            full = scene.endswith(("_OP", "_END"))            # a whole screen; the game's own talk window wraps by itself
            for (before, name, mood, words), ours_ja in zip(boxes, japanese[scene]):
                for c in before:
                    if c[0] == "music":
                        script += "<%s>" % c[1]
                    elif c[0] == "flash":
                        script += "<SMALL_FLASH>"
                    elif c[0] == "picture":
                        n = 1
                        for u in used:
                            if u == c[1]:
                                break
                            n += 4
                        else:
                            used.append(c[1])
                        for i in range(len(picture(c[1]))):
                            script += "<CG%d %d 0 %d>" % (i + 1, n + i, 112 * i)
                    else:
                        raise SystemExit("%s [%s]: @%s?" % (source, scene, c[0]))
                tag, moods = FACES[name]
                if tag and moods[mood] is not None and (tag != "FACE_NII" or niigi):
                    script += "<%s %03d>" % (tag, moods[mood])
                ours_ja = ours_ja if ours_ja[0] == "（" else "「%s」" % ours_ja.rstrip("。")       # as the original has it
                script += "【%s】\r\n%s\r\n\\\r\n" % (JAPANESE[name], wrap(ours_ja) if full else ours_ja)
                english += "%s|%s\n" % (name, words)
            t = (script + "<END>\r\n").encode("cp932")
            items = [(b"T", 0, len(t), 0, t)]
            if full:
                letters, picture_of_them = sheet(re.sub(r"<[^>]*>", "", script))
                items += [(b"I", 0, len(letters), 0, letters), (b"F", 0, len(picture_of_them), len(pack(picture_of_them)), pack(picture_of_them))]
            for u, name in enumerate(used):
                items += [(b"P", 1 + 4 * u + i, size, len(d), d) for i, (size, _, d) in enumerate(picture(name))]
            at, table = 8 + 16 * len(items), b""
            for kind, n, size, packed, d in items:
                table += struct.pack("<cBHIII", kind, 0, n, at, size, packed)
                at += len(d)
            with open(os.path.join(folder, who, scene + ".SCN"), "wb") as f:
                f.write(b"SCN1" + struct.pack("<I", len(items)) + table + b"".join(i[4] for i in items))
            with open(os.path.join(text, who, scene + ".TXT"), "w", newline="\n", encoding="ascii") as f:
                f.write(english)
            total += 1
    log("Story Mode for the guests: %d scenes" % total)
