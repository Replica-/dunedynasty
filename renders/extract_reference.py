"""Pull the pictures of the units out of the Dune II data files, for modelling from.

    python renders/extract_reference.py dist/data renders/reference

Writes <name>_brief.png (several frames of the briefing animation, enlarged) and
<name>_map.png (the map sprites: body, then turret).  They are Westwood's artwork:
only for looking at, not to be committed.
"""
import sys

import numpy as np
from PIL import Image

import dune2

data, out = sys.argv[1:]


sprites, pal = dune2.sprites(data)
mentat = dune2.pak(data, "MENTAT")
bene = dune2.palette(dune2.pak(data, "DUNE")["BENE.PAL"])


def coloured(s):
    s = np.where((s >= 0x90) & (s <= 0x96), s + 16, s)    # Atreides.
    rgb = pal[s].copy()
    rgb[s == 0] = (150, 120, 80)
    return rgb


UNITS = {
    "launcher": ("RTANK", (111, 5), (146, 5)), "deviator": ("ORDRTANK", (111, 5), (146, 5)),
    "tank": ("LTANK", (111, 5), (116, 5)), "siege_tank": ("HTANK", (121, 5), (126, 5)),
    "devastator": ("HARKTANK", (131, 5), (136, 5)), "sonic_tank": ("STANK", (111, 5), (141, 5)),
    "trike": ("TRIKE", (243, 5)), "raider_trike": ("OTRIKE", (243, 5)), "quad": ("QUAD", (238, 5)),
    "harvester": ("HARVEST", (248, 5), (223, 15)), "mcv": ("MCV", (253, 5)),
    "carryall": ("CARRYALL", (283, 6)), "ornithopter": ("ORNI", (289, 9)), "frigate": (None, (298, 3)),
    "infantry": ("INFANTRY", (329, 12), (311, 9)), "troopers": ("HYINFY", (341, 12), (320, 9)),
    "saboteur": ("SABOTURE", (301, 9)), "rockets": (None, (258, 20), (278, 5)),
}

for name, (anim, *groups) in UNITS.items():
    if anim:
        frames = dune2.wsa(mentat[anim + ".WSA"])
        pick = [frames[len(frames) * i // 4] for i in range(4)]
        if len(frames) == 1:
            pick = frames[:1]
        rows = [np.concatenate([bene[f] for f in pick[a:a + 2]], 1) for a in range(0, len(pick), 2)]
        im = Image.fromarray(np.concatenate(rows, 0))
        im.resize((im.width * 3, im.height * 3), 0).save("%s/%s_brief.png" % (out, name))
    cells = [[coloured(sprites[g + i]) for i in range(n)] for g, n in groups]
    size = max(max(c.shape[:2]) for r in cells for c in r) + 2
    sheet = np.full((size * len(cells), size * max(len(r) for r in cells), 3), 60, np.uint8)
    for y, r in enumerate(cells):
        for x, c in enumerate(r):
            sheet[y * size:y * size + c.shape[0], x * size:x * size + c.shape[1]] = c
    im = Image.fromarray(sheet)
    im.resize((im.width * 8, im.height * 8), 0).save("%s/%s_map.png" % (out, name))
    print(name, [c.shape[:2] for r in cells for c in r][:6], len(frames) if anim else "")

if True:
    print("drawn size, width x height, per frame:")
    for name, (_, *groups) in UNITS.items():
        for g, n in groups:
            r = []
            for i in range(n):
                ys, xs = np.nonzero(sprites[g + i])
                r.append("%dx%d" % (np.ptp(xs) + 1, np.ptp(ys) + 1))
            print("  %-13s %d: %s" % (name, g, " ".join(r)))
