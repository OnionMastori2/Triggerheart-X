"""rig.py - rig.json: Faintear's joints and motions, from your own PS2 disc (not for the repo).

    python rig.py "Triggerheart Exelica Enhanced (Japan).iso"
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "enhanced"))
import faintear
import gxx
from extract_enhanced import find

with open(sys.argv[1], "rb") as f:
    def read(path):
        at = find(f, path)
        f.seek(at[0] * 2048)
        return f.read(at[1])
    player = faintear.opened(read)("DATA/PLAYER2.BIN")
out = {}
for name in ("FAIS08", "FAIS07", "FAIS20_S", "FAIS20_M", "FAIS20_E", "FAISAC_S", "FAISBK_S", "FAISLM_S", "FAISRM_S"):
    m = gxx.Motion(player[name + ".GMK"])
    out[name] = dict(frames=m.frames, name=m.name, parent=m.parent, rest=m.rest,
                     pose=[[[*p, *a] for p, a in (m.pose(k, f) for k in range(len(m.name)))] for f in range(0, m.frames + 1, 4)])
with open(os.path.join(HERE, "rig.json"), "w") as f:
    json.dump(out, f)
