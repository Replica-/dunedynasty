"""Put the pictures of renders/units.py together as the game's sheets:

    python renders/make_sheets.py <smooth folder> <voxel folder> static/general/gfx/units src/table/hdmodels.h

The voxel ones go to a folder voxel in there.

A sheet is 16 cells of 128 pixels across.  Every frame, and then the turret if it has one,
takes two rows: 32 directions, clockwise from north.  The lower half has the same
again, white where the unit is painted in the house's colours; there the upper half has
only the shade, which src/hdmodels.c looks up in the house's palette entries.
"""
import glob
import json
import os
import sys

import numpy as np
from PIL import Image

smooth, voxel, target, table = sys.argv[1:]
rows = {smooth: [], voxel: []}
os.makedirs(target + "/voxel", exist_ok=True)

for folder, out, f in [(s, o, f) for s, o in ((smooth, target), (voxel, target + "/voxel")) for f in sorted(glob.glob(s + "/*.json")) if ".cells." not in f]:
    name, info = os.path.basename(f)[:-5], json.load(open(f))
    colour = np.asarray(Image.open("%s/%s_colour.png" % (folder, name)).convert("RGBA"), float) / 255
    mask = np.asarray(Image.open("%s/%s_mask.png" % (folder, name)).convert("RGBA"), float)[..., :1] / 255
    rgb, alpha = colour[..., :3], colour[..., 3:]

    # A flat roof comes out at the brighter of the house's colours, about as in the sprites.
    shade = np.interp(rgb.mean(-1, keepdims=True), (0.1, 0.69, 0.82), (0, 0.78, 1))
    rgb = rgb * (1 - mask) + shade * mask

    # Carry the colours past the edges, so that filtering does not darken them.
    known = alpha[..., 0] > 0.02
    both = np.where(known[..., None], np.concatenate([rgb, mask], -1), 0)
    for _ in range(6):
        total, count = np.zeros_like(both), np.zeros(known.shape)
        for axis in (0, 1):
            for step in (-1, 1):
                k = np.roll(known, step, axis)
                total += np.roll(both, step, axis) * k[..., None]
                count += k
        new = ~known & (count > 0)
        both[new] = total[new] / count[new][:, None]
        known = known | new

    top = np.concatenate([both[..., :3], alpha], -1)
    low = np.concatenate([np.repeat(both[..., 3:], 3, -1), np.ones_like(alpha)], -1)
    sheet = (np.concatenate([top, low], 0) * 255 + 0.5).astype("uint8")
    Image.fromarray(sheet, "RGBA").save("%s/%s.png" % (out, name), optimize=True)
    rows[folder].append('	{ "%s", %d, %s, %.1ff, %.3ff },' % (name, info["frames"], "true" if info["turret"] else "false", info["frame"], info["pivot"]))
    print(name, sheet.shape, os.path.getsize("%s/%s.png" % (out, name)) // 1024, "KB")

assert [r.split('"')[1] for r in rows[smooth]] == [r.split('"')[1] for r in rows[voxel]]
open(table, "w", newline="\n").write("""/** @file src/table/hdmodels.h The sheets in gfx/units.  Written by renders/make_sheets.py. */

typedef struct HDModelInfo {
	const char *name;
	int frames;             /* Of its animation. */
	bool hasTurret;         /* Drawn on its own, after the frames. */
	float size;             /* Of a cell, in the game's pixels. */
	float pivot;            /* How far behind the middle the turret turns. */
} HDModelInfo;

#define HD_NUM_MODELS %d

/* The smooth ones, and those made of voxels, in the same order. */
static const HDModelInfo s_models[2][HD_NUM_MODELS] = {
	{
%s
	}, {
%s
	},
};
""" % (len(rows[smooth]), *("\n".join("\t" + r for r in rows[k]) for k in (smooth, voxel))))
