"""The game's units as 3D models, and the pictures of them it draws (src/hdmodels.c).

    blender -b --python-exit-code 1 -P renders/units.py -- <out folder> sheets [unit ...]
    blender -b --python-exit-code 1 -P renders/units.py -- <out folder> looks  [unit ...]

    blender -b --python-exit-code 1 -P renders/units.py -- <out folder> voxels [unit ...]

"sheets" renders each unit from 32 directions for the map, and a mask of the parts in
the house's colours; renders/make_sheets.py turns them into static/general/gfx/units.
"voxels" is the same for the shapes in <out folder> that renders/detailed.py made after
the game's own sprites.
"looks" renders one larger picture of each, side on, to set against the briefing
pictures (renders/extract_reference.py).

The models are about as large as the sprites, a unit to a pixel, facing +X, and are
then scaled to fit the tile: see FIT.
"""
import json
import math
import os
import random
import sys

import bmesh
import bpy
import numpy as np
from mathutils import Matrix, Vector

OUT, WHAT, *ONLY = sys.argv[sys.argv.index("--") + 1:]
HERE = os.path.dirname(os.path.abspath(__file__))
ELEVATION = math.radians(50)
DIRECTIONS, COLUMNS, CELL = 32, 16, 128
VOXELS = WHAT == "voxels"

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene


# ---- Paint ------------------------------------------------------------------------------
def lin(c):
    c /= 255
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


MATS = {}


def mat(name, rgb, metallic=0.0, rough=0.65):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    b = m.node_tree.nodes["Principled BSDF"]
    b.inputs["Base Color"].default_value = (*(lin(c) for c in rgb), 1)
    b.inputs["Metallic"].default_value = metallic
    b.inputs["Roughness"].default_value = rough
    MATS[name] = m

    # Not one flat colour: darker in the creases, a little worn, and with seams between plates.
    nodes, links = m.node_tree.nodes, m.node_tree.links

    def node(kind, **inputs):
        n = nodes.new("ShaderNode" + kind)
        for k, v in inputs.items():
            n.inputs[k].default_value = v
        return n

    def times(a, b):
        n = nodes.new("ShaderNodeVectorMath")
        n.operation = "MULTIPLY"
        links.new(a, n.inputs[0])
        links.new(b, n.inputs[1])
        return n.outputs[0]

    def between(source, lo, hi, out_lo, out_hi):
        n = node("MapRange", **{"From Min": lo, "From Max": hi, "To Min": out_lo, "To Max": out_hi})
        links.new(source, n.inputs["Value"])
        return n.outputs["Result"]
    place = node("TexCoord").outputs["Object"]
    ao = node("AmbientOcclusion", Distance=1.6)
    ao.samples = 8
    noise = node("TexNoise", Scale=0.9, Detail=4.0)
    links.new(place, noise.inputs["Vector"])
    look = times(between(ao.outputs["AO"], 0.25, 0.95, 0.35, 1.0), between(noise.outputs[0], 0.35, 0.65, 0.95 if name == "white" else 0.88, 1.05))
    if name in ("house", "grey", "white", "mid", "steel"):
        seams = node("TexBrick", **{"Color1": (1, 1, 1, 1), "Color2": (0.9, 0.9, 0.9, 1), "Mortar": (0.72, 0.72, 0.72, 1) if name == "white" else (0.45, 0.45, 0.45, 1),
                                   "Scale": 1.0, "Mortar Size": 0.055, "Mortar Smooth": 0.3, "Brick Width": 3.1, "Row Height": 2.3})
        links.new(place, seams.inputs["Vector"])
        amount = nodes.new("ShaderNodeMix")
        amount.name, amount.data_type = "seams", "RGBA"
        amount.inputs["Factor"].default_value = 1
        amount.inputs[6].default_value = (1, 1, 1, 1)
        links.new(seams.outputs["Color"], amount.inputs[7])
        look = times(look, amount.outputs[2])
    base = node("RGB")
    base.outputs[0].default_value = b.inputs["Base Color"].default_value
    links.new(times(base.outputs[0], look), b.inputs["Base Color"])


mat("house", (186, 186, 186), 0, 0.6)        # Painted by the game in the house's colours.
mat("grey", (178, 178, 202))
mat("mid", (128, 128, 156))
mat("low", (86, 86, 112))
mat("track", (74, 72, 88), 0, 0.8)
mat("tyre", (56, 58, 58), 0, 0.9)
mat("hub", (150, 146, 156), 0.2, 0.5)
mat("dark", (20, 18, 26), 0, 0.9)
mat("glass", (44, 58, 84), 0.3, 0.2)
mat("steel", (196, 196, 214), 0.25, 0.4)
mat("white", (236, 236, 244), 0, 0.5)
mat("red", (214, 30, 20))
mat("gold", (250, 182, 50), 0.1, 0.45)
mat("orange", (236, 130, 40))
mat("teal", (10, 170, 168), 0, 0.3)
mat("olive", (150, 152, 112))
mat("black", (42, 40, 54))
mat("v_glass", (6, 10, 190), 0, 0.35)


# ---- Shapes -----------------------------------------------------------------------------
VOXEL = 0.11       # How finely shapes are remeshed to be made round...
CURVE = 0          # ... and how much, from 0 for a box to 1 for a ball: see CURVED.
PART = None      # The collection that shapes go to.
MOVE = Matrix()  # Applied to every new shape.


def melt(me, curve):
    """A shape made round: remeshed finely, its edges smoothed away, and then bent as when a cube
    is blown up into a ball, though only part of the way.  Its length, width and height stay."""
    ob = bpy.data.objects.new("melting", me)
    scene.collection.objects.link(ob)
    co = coordinates(me)
    thin = float((co.max(0) - co.min(0)).min())
    md = ob.modifiers.new("melt", "REMESH")
    md.mode, md.voxel_size, md.use_smooth_shade = "VOXEL", min(VOXEL, thin / 6), True
    md = ob.modifiers.new("smooth", "SMOOTH")
    md.factor, md.iterations = 0.5, round(4 * (min(0.13 * thin, 0.5) / VOXEL) ** 2) + 3
    dg = bpy.context.evaluated_depsgraph_get()
    out = bpy.data.meshes.new_from_object(ob.evaluated_get(dg))
    bpy.data.objects.remove(ob)

    now = coordinates(out)
    if not len(now):
        return me
    lo, hi = co.min(0), co.max(0)
    mid, half = (lo + hi) / 2, (hi - lo) / 2
    u = np.clip((now - now.min(0)) / (now.max(0) - now.min(0)) * 2 - 1, -1, 1)
    q = u * u
    ball = np.stack([u[:, a] * np.sqrt(1 - q[:, b] / 2 - q[:, c] / 2 + q[:, b] * q[:, c] / 3) for a, b, c in ((0, 1, 2), (1, 2, 0), (2, 0, 1))], 1)
    out.vertices.foreach_set("co", (mid + half * (u + (ball - u) * curve)).astype("f").ravel())
    for p in out.polygons:
        p.use_smooth = True
    out.update()
    return out


def coordinates(me):
    co = np.empty(len(me.vertices) * 3, "f")
    me.vertices.foreach_get("co", co)
    return co.reshape(-1, 3).astype(float)


def put(name, bm, m, bevel=0.0, smooth=False):
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    for p in me.polygons:
        p.use_smooth = True
    me.set_sharp_from_angle(angle=math.radians(60 if smooth else 35))
    co = coordinates(me)
    thin = float((co.max(0) - co.min(0)).min())
    round_it = CURVE and bevel >= 0.1 and thin > 0.7      # Not the links of a track or the lugs of a tyre.
    if round_it:
        me = melt(me, CURVE)
    me.transform(MOVE)
    if MOVE.determinant() < 0:
        me.flip_normals()
    me.materials.clear()
    me.materials.append(MATS[m])
    ob = bpy.data.objects.new(name, me)
    PART.objects.link(ob)
    if bevel and not round_it:
        md = ob.modifiers.new("bevel", "BEVEL")
        md.width, md.segments, md.limit_method, md.angle_limit = min(bevel * 1.6, thin * 0.45), 3, "ANGLE", math.radians(25)
        md.harden_normals = True
    return ob


def loft(name, a, b, m, bevel=0.0):
    """Between two outlines with as many corners."""
    bm = bmesh.new()
    va, vb = [bm.verts.new(p) for p in a], [bm.verts.new(p) for p in b]
    bm.faces.new(va)
    bm.faces.new(vb)
    for i in range(len(a)):
        j = (i + 1) % len(a)
        bm.faces.new((va[i], va[j], vb[j], vb[i]))
    return put(name, bm, m, bevel)


def box(m, x, y, z, bevel=0.12, top=0.0, name="box"):
    """x, y and z are (from, to); the top is drawn in by top, a number or (rear, front, side)."""
    r, f, s = (top, top, top) if isinstance(top, (int, float)) else top
    low = [(x[0], y[0], z[0]), (x[1], y[0], z[0]), (x[1], y[1], z[0]), (x[0], y[1], z[0])]
    high = [(x[0] + r, y[0] + s, z[1]), (x[1] - f, y[0] + s, z[1]), (x[1] - f, y[1] - s, z[1]), (x[0] + r, y[1] - s, z[1])]
    return loft(name, low, high, m, bevel)


def prism(m, xz, half, bevel=0.12, top=None, name="prism"):
    """A side view drawn out across the tank; the half width narrows to top at the highest point."""
    zs = [z for _, z in xz]
    lo, hi = min(zs), max(zs)

    def w(z):
        return half if top is None else half + (top - half) * (z - lo) / (hi - lo)
    return loft(name, [(x, -w(z), z) for x, z in xz], [(x, w(z), z) for x, z in xz], m, bevel)


def plan(m, xy, z, bevel=0.12, inset=0.0, name="plan"):
    """A top view drawn upwards, its top scaled in by inset."""
    cx, cy = (sum(p[i] for p in xy) / len(xy) for i in (0, 1))
    k = 1 - inset
    return loft(name, [(x, y, z[0]) for x, y in xy], [(cx + (x - cx) * k, cy + (y - cy) * k, z[1]) for x, y in xy], m, bevel)


def tube(m, a, b, r, r2=None, sides=20, bevel=0.0, name="tube"):
    a, b = Vector(a), Vector(b)
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=True, segments=sides, radius1=r, radius2=r if r2 is None else r2, depth=(b - a).length)
    bm.transform(Matrix.Translation((a + b) / 2) @ (b - a).to_track_quat("Z", "Y").to_matrix().to_4x4())
    return put(name, bm, m, bevel)


def ball(m, at, r, name="ball"):
    r = (r, r, r) if isinstance(r, (int, float)) else r
    bm = bmesh.new()
    bmesh.ops.create_uvsphere(bm, u_segments=24, v_segments=14, radius=1)
    bm.transform(Matrix.Translation(at) @ Matrix.Diagonal((*r, 1)))
    return put(name, bm, m, smooth=True)


class at:
    """with at(matrix): shapes made inside are moved by it."""
    def __init__(self, *ms):
        self.m = Matrix()
        for m in ms:
            self.m = self.m @ m

    def __enter__(self):
        global MOVE
        self.old, MOVE = MOVE, MOVE @ self.m

    def __exit__(self, *_):
        global MOVE
        MOVE = self.old


MIRROR = Matrix.Diagonal((1, -1, 1, 1))


def shift(x=0, y=0, z=0):
    return Matrix.Translation((x, y, z))


def turn(deg, axis):
    return Matrix.Rotation(math.radians(deg), 4, axis)


def both(f):
    """Once on the left, and mirrored on the right."""
    f()
    with at(MIRROR):
        f()


def tracks(x0, x1, y0, y1, h, cover="mid", pitch=1.0, m="track"):
    """A track on each side, its links all round, and perhaps a cover on top."""
    def one():
        r = h / 2
        box("dark", (x0 + r * 0.6, x1 - r * 0.6), (y0 + 0.15, y1 - 0.15), (0.25, h - 0.25), 0)
        n = max(3, round((x1 - x0 - h) / pitch))
        step = (x1 - x0 - h) / n
        for i in range(n):
            x = x0 + r + step * i
            for z in ((0, 0.45), (h - 0.45, h)):
                box(m, (x + 0.1, x + step - 0.1), (y0, y1), z, 0.08)
        for c, s in ((x0 + r, -1), (x1 - r, 1)):
            for k in range(4):
                a = math.radians(-67.5 + 45 * k)
                with at(shift(c, 0, r), turn(-math.degrees(a) if s > 0 else math.degrees(a) + 180, "Y")):
                    box(m, (r - 0.45, r), (y0, y1), (-r * 0.36, r * 0.36), 0.08)
            tube("hub", (c, y1 - 0.3, r), (c, y1 + 0.05, r), r * 0.45)
        if cover:
            prism_side(cover, [(x0 + r * 0.8, h * 0.72), (x0 + r, h + 0.25), (x1 - r, h + 0.25), (x1 - r * 0.8, h * 0.72)], y0 - 0.1, y1 + 0.12)
    both(one)
    box("dark", (x0 + h * 0.4, x1 - h * 0.4), (-y0 - 0.3, y0 + 0.3), (0.5, h * 0.85), 0)      # The underside.


def prism_side(m, xz, y0, y1, bevel=0.1):
    loft("side", [(x, y0, z) for x, z in xz], [(x, y1, z) for x, z in xz], m, bevel)


def wheel(x, y, r, w, hub="hub", tread=14):
    """Standing at the ground, w wide outwards from y."""
    s = 1 if y > 0 else -1
    a, b = (x, y, r), (x, y + s * w, r)
    tube("tyre", a, b, r * 0.93, sides=28, bevel=0.15, name="tyre")
    for k in range(tread):
        with at(shift(x, 0, r), turn(360 / tread * k, "Y")):
            lo, hi = sorted((y - s * 0.02, y + s * w))
            box("track", (r * 0.8, r), (lo, hi), (-r * 0.11, r * 0.11), 0.04)
    tube(hub, (x, y + s * w * 0.7, r), (x, y + s * (w + 0.12), r), r * 0.5, r * 0.32)
    tube("dark", (x, y + s * w, r), (x, y + s * (w + 0.16), r), r * 0.14)


def slats(m, x0, x1, n, y, z, width=0.5):
    """Upright vents along both sides."""
    for i in range(n):
        x = x0 + (x1 - x0) * (i + 0.5) / n
        w = (x1 - x0) / n * width / 2
        both(lambda: box(m, (x - w, x + w), (y - 0.1, y + 0.08), z, 0))


# ---- The units --------------------------------------------------------------------------
# Each has a function that builds a frame of its animation, and the turret of those that turn.

def tank_body(f):
    tracks(-7.5, 7.5, 3.9, 6.2, 2.5, "mid")
    prism("house", [(-7.2, 1.4), (-7.4, 2.4), (-6.4, 3.5), (5.6, 3.5), (7.4, 2.6), (7.2, 1.4)], 3.9, 0.25)
    box("house", (-6.6, -4.6), (-3.2, 3.2), (3.4, 3.85), 0.12)
    for k in range(4):
        box("dark", (-6.3 + 0.42 * k, -6.1 + 0.42 * k), (-2.6, 2.6), (3.8, 3.92), 0)
    box("dark", (5.0, 5.8), (1.4, 2.8), (3.4, 3.62), 0.05)
    box("dark", (5.0, 5.8), (-2.8, -1.4), (3.4, 3.62), 0.05)
    # The stripes on its side.
    for k, c in enumerate(("low", "steel", "low")):
        both(lambda: box(c, (-1.2 + k * 0.9, -0.6 + k * 0.9), (6.2, 6.36), (1.6, 2.6), 0))
    both(lambda: tube("steel", (5.8, 2.5, 2.6), (7.3, 2.5, 2.6), 0.35))


def tank_turret(f):
    tube("low", (0, 0, 3.4), (0, 0, 3.9), 2.9, sides=28)
    plan("grey", [(-4.6, -1.5), (-1.6, -2.7), (1.6, -2.5), (2.4, -1.4), (2.4, 1.4), (1.6, 2.5), (-1.6, 2.7), (-4.6, 1.5)], (3.8, 6.0), 0.25, 0.22)
    slats("dark", -1.8, 1.6, 5, 2.45, (4.3, 5.3))
    tube("mid", (-1.2, 0.7, 5.9), (-1.2, 0.7, 6.3), 0.75)
    box("low", (-3.6, -2.4), (-0.7, 0.7), (5.8, 6.12), 0.05)
    with at(shift(2.6, 0, 5.2), turn(-14, "Y")):         # The upright shield.
        box("steel", (-0.18, 0.18), (-1.9, 1.9), (-1.2, 1.7), 0.1)
    tube("low", (2.6, 0, 5.1), (8.2, 0, 5.3), 0.36, name="gun")
    for k in range(4):
        tube("mid", (6.9 + 0.45 * k, 0, 5.28), (7.15 + 0.45 * k, 0, 5.28), 0.62, name="gun")


SIEGE = {"armour": "house", "track_pad": "track", "wheel": "low", "bare_metal": "steel", "dark": "dark", "glass": "glass"}
SIEGE_TURRET = ("turret", "gun_", "barrel", "muzzle", "bore", "lens", "hatch", "vision", "slit")


def siege(which):
    """Traced off its briefing picture."""
    def f(_):
        with bpy.data.libraries.load(HERE + "/siege-tank-v2.blend") as (src, dst):
            dst.objects = list(src.objects)
        for ob in dst.objects:
            if ob is None or ob.type != "MESH" or ob.name.startswith("ground"):
                continue
            on_turret = ob.name.startswith(SIEGE_TURRET) or (ob.name.startswith("seam") and ob.location.z > 1.77)
            if on_turret != (which == "turret") or ob.name.startswith("arm"):
                continue
            kind = SIEGE[ob.data.materials[0].name.split(".")[0]]
            if on_turret and kind == "house":
                kind = "grey"
            ob.data.materials[0] = MATS[kind]
            for md in ob.modifiers:
                md.segments = 4
            # Shorter and higher than the picture, for a tile that is square.
            squash = Matrix.Diagonal((1.72, 1.98, 1.85, 1))
            ob.data.transform(squash @ ob.matrix_basis)
            ob.matrix_basis = Matrix()
            co = coordinates(ob.data)
            if CURVE and kind in ("house", "grey") and (co.max(0) - co.min(0)).min() > 0.7:
                ob.modifiers.clear()
                ob.data = melt(ob.data, CURVE / 2)
                ob.data.materials.clear()
                ob.data.materials.append(MATS[kind])
            if ob.name.startswith(("gun", "barrel", "muzzle", "bore")):
                ob.name = "gun." + ob.name
            PART.objects.link(ob)
    return f


def hauler(cab):
    """The long chassis with a cab that the launcher, the deviator and the sonic tank share."""
    tracks(-7.5, 7.5, 3.9, 6.2, 2.5, "mid")
    s = 1 if cab == "front" else -1
    with at(Matrix.Diagonal((s, 1, 1, 1))):
        prism("house", [(-7.4, 1.4), (-7.4, 3.0), (1.0, 3.2), (3.6, 5.2), (6.0, 5.4), (7.4, 4.2), (7.6, 1.6)], 3.9, 0.3, 3.1)
        prism("glass", [(5.95, 5.55), (7.45, 4.4), (7.2, 4.1), (5.8, 5.2)], 2.5, 0.05)
        box("dark", (3.7, 5.2), (1.2, 2.5), (5.1, 5.36), 0.05)
        both(lambda: box("mid", (-0.5, 2.2), (2.2, 3.5), (3.0, 3.6), 0.1, (0.1, 0.7, 0.1)))
        both(lambda: tube("steel", (5.8, 2.4, 2.5), (7.5, 2.4, 2.5), 0.4))
        for k in range(5):
            both(lambda: box("dark", (-6.4 + k, -6.0 + k), (3.7, 4.0), (2.2, 2.8), 0))


def launcher(body, tip, band):
    def f(_):
        hauler("front")
        tube("low", (-3.4, 0, 3.0), (-3.4, 0, 4.2), 2.0, sides=24)
        box("mid", (-4.4, -2.4), (-0.6, 0.6), (4.0, 6.0), 0.1)
        with at(shift(-3.4, 0, 6.0), turn(-13, "Y")):
            def pod():
                box(body, (-4.0, 3.4), (0.35, 2.7), (-1.0, 1.1), 0.18)
                box("low", (-4.6, -3.9), (0.6, 2.4), (-0.7, 0.8), 0.1)
                for k in range(5):
                    box("dark", (-3.0 + 0.55 * k, -2.75 + 0.55 * k), (0.7, 2.4), (1.05, 1.17), 0)
                box(band, (0.6, 1.1), (0.33, 2.74), (-1.04, 1.16), 0)
                for y in (0.95, 2.1):
                    for z in (-0.45, 0.55):
                        tube(tip, (3.2, y, z), (3.9, y, z), 0.42, name="gun")
                        tube(tip, (3.9, y, z), (4.8, y, z), 0.42, 0.05, name="gun")
            both(pod)
            box("low", (-2.6, 1.8), (-0.4, 0.4), (-0.8, 0.5), 0.05)
    return f


def sonic(_):
    hauler("rear")
    tube("mid", (2.0, 0, 3.0), (2.0, 0, 3.7), 3.0, sides=28)
    tube("low", (2.0, 0, 3.6), (2.0, 0, 5.2), 0.9)
    with at(shift(2.0, 0, 6.0)):
        tube("grey", (-3.2, 0, 0), (0.6, 0, 0), 0.7, 1.7, sides=24)
        for k in range(4):
            r = 0.95 + 0.25 * k
            tube("low", (-2.6 + 0.8 * k, 0, 0), (-2.3 + 0.8 * k, 0, 0), r + 0.25, sides=24)
        # The dish, a bowl open to the front.
        bm = bmesh.new()
        rings = []
        for side in (0.0, 0.22):
            for i in range(7):
                t = i / 6 if side == 0 else 1 - i / 6
                r, x = 0.5 + 2.9 * t, 0.5 + 2.2 * t * t + side
                rings.append([bm.verts.new((x, r * math.cos(a), r * math.sin(a))) for a in (math.tau * k / 28 for k in range(28))])
        for p, q in zip(rings, rings[1:] + rings[:1]):
            for k in range(28):
                bm.faces.new((p[k], p[(k + 1) % 28], q[(k + 1) % 28], q[k]))
        put("dish", bm, "gold", smooth=True)
        tube("steel", (0.6, 0, 0), (3.0, 0, 0), 0.3, 0.15)
        for a in (55, 180, 305):
            y, z = math.cos(math.radians(a)), math.sin(math.radians(a))
            tube("steel", (-1.4, 1.2 * y, 1.2 * z), (2.4, 3.2 * y, 3.2 * z), 0.16, sides=8)


def devastator(_):
    tracks(-7.8, 7.8, 3.7, 6.6, 3.6, None, 1.1)
    both(lambda: prism_side("house", [(-6.8, 2.0), (-7.0, 4.0), (6.6, 4.0), (7.6, 3.4), (7.2, 2.0)], 3.4, 6.75, 0.2))
    prism("house", [(-7.4, 1.6), (-7.6, 5.6), (4.6, 5.6), (7.2, 4.6), (7.4, 1.6)], 3.7, 0.3)
    prism("teal", [(5.0, 5.0), (5.0, 5.62), (6.9, 4.9), (6.9, 4.4)], 2.5, 0.05)
    for k in range(4):
        both(lambda: box("low", (3.0 + 0.7 * k, 3.35 + 0.7 * k), (4.2, 6.3), (3.95, 4.12), 0))
    both(lambda: box("orange", (-6.6, -5.0), (4.3, 6.0), (3.95, 4.1), 0))
    # The superstructure and the turret on it, in the house's colours too.
    box("house", (-6.4, 3.4), (-3.3, 3.3), (5.4, 6.8), 0.2, 0.3)
    box("low", (-6.9, -6.0), (-2.4, 2.4), (5.0, 6.6), 0.1)
    plan("house", [(-5.6, -2.6), (1.6, -2.9), (3.0, -1.8), (3.0, 1.8), (1.6, 2.9), (-5.6, 2.6)], (6.7, 8.8), 0.3, 0.16)
    for k in range(5):
        box("orange" if k % 2 else "dark", (-4.6 + 0.4 * k, -4.35 + 0.4 * k), (-1.6, 1.6), (8.75, 8.9), 0)
    box("dark", (-1.6, 0.6), (-0.9, 0.9), (8.75, 8.92), 0.03)

    def gun():
        prism_side("low", [(1.6, 7.2), (1.6, 8.6), (5.0, 8.5), (5.0, 7.7)], 0.7, 2.1, 0.12)
        tube("steel", (4.6, 1.4, 8.1), (9.2, 1.4, 8.3), 0.42, name="gun")
        for k in range(3):
            tube("grey", (7.8 + 0.5 * k, 1.4, 8.25), (8.1 + 0.5 * k, 1.4, 8.25), 0.66, name="gun")
    both(gun)


def lathe(m, x, y, z, profile, sides=36, name="lathe"):
    """Turned about an axle across the vehicle; profile is (out along the axle, radius)."""
    bm = bmesh.new()
    rings = [[bm.verts.new((x + r * math.cos(a), y + o, z + r * math.sin(a))) for a in (math.tau * k / sides for k in range(sides))] for o, r in profile]
    for p, q in zip(rings, rings[1:]):
        for k in range(sides):
            bm.faces.new((p[k], p[(k + 1) % sides], q[(k + 1) % sides], q[k]))
    bm.faces.new(rings[0])
    bm.faces.new(rings[-1])
    return put(name, bm, m, smooth=True)


def balloon(x, y, r, w, s=None):
    """A soft desert tyre with shallow slanted lugs, on a domed hub; it is w wide outwards from y,
    or to the side s."""
    s = s or (1 if y > 0 else -1)
    lathe("tyre", x, y, r, [(s * w * o, r * k) for o, k in ((0.0, 0.6), (0.03, 0.8), (0.14, 0.92), (0.32, 0.97), (0.68, 0.97), (0.86, 0.92), (0.97, 0.8), (1.0, 0.62), (0.9, 0.52))])
    n = 18
    for k in range(n):
        for half in (0, 1):
            with at(shift(x, y + s * w * (0.29 + 0.42 * half), r), turn(360 / n * (k + 0.5 * half), "Y"), turn(18 if half else -18, "X")):
                box("track", (r * 0.93, r * 1.0), (-w * 0.21, w * 0.21), (-r * 0.075, r * 0.075), 0.03)
    lathe("low", x, y, r, [(s * w * 0.8, r * 0.56), (s * w * 0.93, r * 0.54), (s * w * 0.93, r * 0.42)])
    lathe("hub", x, y, r, [(s * w * 0.88, r * 0.42), (s * w * 1.0, r * 0.36), (s * w * 1.1, r * 0.2), (s * w * 1.13, r * 0.06)])


def fender(x, y0, y1, r, m="house", start=35, stop=150):
    """A curved guard over a wheel."""
    n = 9
    steps = [math.radians(start + (stop - start) * k / n) for k in range(n + 1)]
    bm = bmesh.new()
    rows = [[bm.verts.new((x + q * math.cos(a), y, r + q * math.sin(a))) for a in steps] for q, y in ((r * 1.1, y0), (r * 1.1, y1), (r * 1.22, y1), (r * 1.22, y0))]
    for p, q in zip(rows, rows[1:] + rows[:1]):
        for k in range(n):
            bm.faces.new((p[k], p[k + 1], q[k + 1], q[k]))
    bm.faces.new([row[0] for row in rows])
    bm.faces.new([row[-1] for row in rows])
    put("fender", bm, m)


def lamp(x, y, z, r=0.42):
    tube("low", (x - 0.7, y, z), (x, y, z), r * 0.8, r * 1.15, sides=14)
    tube("white", (x, y, z), (x + 0.1, y, z), r * 0.9, r * 0.8, sides=14)


def trike(camo):
    def f(_):
        for y in (2.5, -2.5):
            balloon(-3.7, y, 2.5, 2.4)
        balloon(5.2, -0.95, 2.1, 1.9, 1)
        both(lambda: fender(-3.7, 2.35, 3.7, 2.5))
        tube("low", (-3.7, -2.6, 2.5), (-3.7, 2.6, 2.5), 0.55)
        # The frame, and the fork with its springs.
        box("low", (-5.6, 3.0), (-1.5, 1.5), (1.5, 2.4), 0.12)
        for s in (1, -1):
            tube("steel", (3.2, 1.3 * s, 5.0), (5.2, 1.3 * s, 2.1), 0.26, sides=10)
            for k in range(4):
                a, b = Vector((3.2, 1.3 * s, 5.0)), Vector((5.2, 1.3 * s, 2.1))
                tube("low", a.lerp(b, 0.25 + 0.1 * k), a.lerp(b, 0.3 + 0.1 * k), 0.42, sides=10)
            tube("low", (5.2, 0.9 * s, 2.1), (5.2, 1.5 * s, 2.1), 0.4, sides=12)
        fender(5.2, -0.95, 0.95, 2.1, "house", 40, 140)
        # Bodywork: the cabin, wide over the engine behind and narrow in front, stepped as in the picture.
        loft("lower", [(-6.3, -1.9, 2.2), (2.9, -1.5, 2.0), (2.9, 1.5, 2.0), (-6.3, 1.9, 2.2)],
             [(-6.6, -2.2, 4.3), (3.4, -1.6, 4.5), (3.4, 1.6, 4.5), (-6.6, 2.2, 4.3)], "house", 0.2)
        loft("cabin", [(-5.2, -2.1, 4.2), (1.9, -1.8, 4.3), (1.9, 1.8, 4.3), (-5.2, 2.1, 4.2)],
             [(-3.2, -1.5, 6.1), (0.7, -1.3, 6.1), (0.7, 1.3, 6.1), (-3.2, 1.5, 6.1)], "house", 0.25)
        box("grey", (-2.8, 0.2), (-0.95, 0.95), (6.0, 6.28), 0.1, 0.12)                       # Its roof hatch,
        both(lambda: loft("window", [(-2.4, 1.86, 5.0), (0.7, 1.68, 5.0), (0.3, 1.45, 5.65), (-2.2, 1.66, 5.65)],
                          [(-2.4, 2.02, 5.0), (0.7, 1.84, 5.0), (0.3, 1.61, 5.65), (-2.2, 1.82, 5.65)], "glass", 0.03))
        loft("screen", [(1.75, -1.25, 4.75), (1.75, 1.25, 4.75), (0.95, 1.0, 5.85), (0.95, -1.0, 5.85)],
             [(1.95, -1.25, 4.8), (1.95, 1.25, 4.8), (1.15, 1.0, 5.9), (1.15, -1.0, 5.9)], "glass", 0.03)
        for k in range(4):                                                                     # and the engine.
            box("low", (-6.2 + 0.5 * k, -5.95 + 0.5 * k), (-1.3, 1.3), (4.3, 4.85), 0.05)
        both(lambda: tube("steel", (-4.6, 1.75, 4.6), (-7.1, 1.75, 5.0), 0.3, 0.36, sides=12))
        both(lambda: tube("dark", (-7.1, 1.75, 5.0), (-7.14, 1.75, 5.0), 0.26, sides=12))
        # The gunner's head and shoulders behind the gun, and the lamps.
        box("low", (1.8, 3.1), (-0.95, 0.95), (4.4, 5.5), 0.15, 0.15)
        ball("grey", (2.4, 0, 6.05), (0.72, 0.62, 0.66))
        box("glass", (2.75, 3.12), (-0.42, 0.42), (5.9, 6.2), 0.05)
        box("mid", (3.0, 4.6), (-0.35, 0.35), (5.15, 5.75), 0.08)
        tube("steel", (4.4, 0, 5.5), (7.4, 0, 5.5), 0.17, sides=10, name="gun")
        tube("low", (4.4, 0, 5.5), (5.4, 0, 5.5), 0.28, sides=10, name="gun")
        both(lambda: lamp(4.2, 0.95, 4.85))
        if camo:
            both(lambda: box("olive", (-4.0, -2.9), (1.0, 1.9), (5.0, 5.85), 0.08, (0.5, 0.2, 0.25)))
            box("olive", (-1.9, -1.1), (-0.96, 0.96), (6.05, 6.34), 0.05)
            both(lambda: box("olive", (0.9, 2.6), (1.5, 1.72), (3.0, 4.2), 0.05))
    return f


def quad(_):
    for x in (-4.6, 4.6):
        for y in (3.0, -3.0):
            balloon(x, y, 2.6, 2.5)
        tube("low", (x, -3.2, 2.5), (x, 3.2, 2.5), 0.42)
        both(lambda: tube("steel", (x - 1.0, 1.8, 3.6), (x, 3.1, 2.6), 0.24, sides=10))
        both(lambda: tube("steel", (x + 1.0, 1.8, 3.6), (x, 3.1, 2.6), 0.24, sides=10))
        both(lambda: fender(x, 2.8, 4.2, 2.6))
    # A low hull that swells between the wheels and runs out in a wedge of a nose.
    plan("low", [(-6.4, -1.8), (-2.0, -2.0), (-1.4, -3.4), (1.4, -3.4), (2.0, -2.0), (6.2, -1.5), (6.2, 1.5), (2.0, 2.0), (1.4, 3.4), (-1.4, 3.4), (-2.0, 2.0), (-6.4, 1.8)], (1.5, 2.4), 0.1)
    plan("house", [(-6.6, -2.2), (-2.1, -2.4), (-1.5, -4.2), (1.5, -4.2), (2.1, -2.4), (6.0, -1.9), (6.0, 1.9), (2.1, 2.4), (1.5, 4.2), (-1.5, 4.2), (-2.1, 2.4), (-6.6, 2.2)], (2.3, 4.1), 0.2, 0.08)
    loft("nose", [(4.8, -1.9, 2.3), (4.8, 1.9, 2.3), (4.8, 1.75, 4.05), (4.8, -1.75, 4.05)],
         [(8.2, -1.1, 2.5), (8.2, 1.1, 2.5), (8.2, 1.0, 2.95), (8.2, -1.0, 2.95)], "house", 0.12)
    loft("deck", [(-5.4, -2.0, 4.0), (4.6, -1.7, 4.0), (4.6, 1.7, 4.0), (-5.4, 2.0, 4.0)],
         [(-5.0, -1.8, 4.7), (3.4, -1.5, 4.7), (3.4, 1.5, 4.7), (-5.0, 1.8, 4.7)], "house", 0.12)
    # The dark canopy, in a frame.
    loft("canopy", [(-3.6, -1.65, 4.6), (2.9, -1.45, 4.6), (2.9, 1.45, 4.6), (-3.6, 1.65, 4.6)],
         [(-1.9, -1.05, 6.3), (0.9, -0.95, 6.3), (0.9, 0.95, 6.3), (-1.9, 1.05, 6.3)], "glass", 0.12)
    box("grey", (-1.8, 0.8), (-0.8, 0.8), (6.2, 6.5), 0.1, 0.1)
    box("red", (-0.75, -0.25), (-0.4, 0.4), (6.45, 6.62), 0.03)
    both(lambda: tube("grey", (0.85, 0.95, 6.3), (2.95, 1.45, 4.65), 0.17, sides=8))
    both(lambda: tube("grey", (-1.85, 1.05, 6.3), (-3.65, 1.65, 4.65), 0.17, sides=8))
    both(lambda: tube("grey", (-0.5, 1.02, 6.3), (-0.4, 1.6, 4.65), 0.15, sides=8))
    # The engine behind, its grille and pipes.
    box("low", (-7.4, -5.0), (-1.7, 1.7), (3.2, 5.1), 0.15, (0, 0.3, 0.1))
    for k in range(5):
        box("dark", (-7.46, -5.3), (-1.4 + 0.62 * k, -1.08 + 0.62 * k), (3.5, 5.16), 0.03)
    both(lambda: tube("steel", (-5.0, 2.05, 4.4), (-7.7, 2.05, 4.8), 0.3, 0.36, sides=12))
    both(lambda: tube("dark", (-7.7, 2.05, 4.8), (-7.74, 2.05, 4.8), 0.26, sides=12))
    both(lambda: box("dark", (-1.0, 0.9), (4.0, 4.16), (2.9, 3.4), 0.03))                      # Steps between the wheels.

    def gun():
        box("mid", (0.6, 3.2), (1.75, 2.55), (4.5, 5.3), 0.1)
        tube("low", (3.0, 2.15, 4.95), (4.6, 2.15, 4.95), 0.33, sides=12, name="gun")
        tube("steel", (4.5, 2.15, 4.95), (8.0, 2.15, 4.95), 0.19, sides=12, name="gun")
        tube("low", (7.6, 2.15, 4.95), (8.1, 2.15, 4.95), 0.27, sides=12, name="gun")
        lamp(7.2, 0.85, 3.4, 0.3)
    both(gun)


def harvester(_):
    both(lambda: box("dark", (-8.4, 7.2), (2.8, 5.2), (0.3, 2.4), 0.2))
    tracks(0.6, 7.8, 3.0, 5.7, 2.6, None, 1.0)
    tracks(-8.8, -1.4, 3.0, 5.7, 2.6, None, 1.0)

    def ring(x, wide, roof, low, waist, top):
        """Across the body: upright sides, then shoulders sloping in to a flat roof."""
        return [(x, -wide * 0.94, low), (x, -wide, waist), (x, -roof, top), (x, roof, top), (x, wide, waist), (x, wide * 0.94, low)]
    # One long hold, a groove, and the front section with its sloping face.
    loft("hold", ring(-9.6, 5.5, 3.2, 1.9, 4.0, 7.0), ring(3.0, 6.0, 3.5, 1.7, 4.4, 8.0), "house", 0.4)
    loft("groove", ring(2.7, 5.6, 3.2, 1.8, 4.2, 7.5), ring(4.2, 5.6, 3.2, 1.8, 4.2, 7.5), "low")
    loft("front", ring(3.8, 6.1, 3.6, 1.7, 4.5, 8.2), ring(6.0, 6.1, 3.6, 1.7, 4.5, 8.0), "house", 0.3)
    loft("face", ring(5.8, 6.1, 3.6, 1.7, 4.5, 8.0), ring(8.8, 5.2, 3.0, 1.9, 4.0, 5.0), "house", 0.3)
    # The snout, and the scoop under it.
    loft("snout", [(7.0, -3.0, 1.6), (7.0, -2.6, 5.7), (7.0, 2.6, 5.7), (7.0, 3.0, 1.6)],
         [(11.0, -1.7, 1.5), (10.6, -1.3, 3.4), (10.6, 1.3, 3.4), (11.0, 1.7, 1.5)], "house", 0.3)
    box("dark", (7.6, 11.1), (-1.9, 1.9), (0.5, 1.6), 0.1)
    # Its long window, the lamps, the vents in the hold's sides, and a hatch.
    prism("teal", [(6.35, 7.8), (6.7, 7.45), (6.6, 7.35), (6.25, 7.7)], 2.7, 0)
    both(lambda: ball("teal", (8.5, 3.9, 4.6), 0.38))
    both(lambda: prism_side("dark", [(-7.6, 2.7), (-7.6, 3.5), (-3.6, 3.7), (-3.6, 2.8)], 5.2, 5.75, 0))
    box("low", (-7.6, -6.2), (-1.2, 1.2), (7.0, 7.32), 0.08)


def mcv(_):
    for x in (-8.6, -5.2, 1.8, 5.2, 8.6):
        for y in (3.6, -3.6):
            wheel(x, y, 1.75, 2.0, tread=10)
    prism("low", [(-10.6, 1.4), (-10.8, 2.8), (10.6, 2.8), (10.4, 1.4)], 3.6, 0.15)
    prism("house", [(-11.0, 2.6), (-11.2, 4.6), (-7.0, 4.4), (3.4, 4.4), (4.6, 5.4), (9.6, 5.2), (11.4, 3.6), (11.0, 2.4)], 4.6, 0.3, 4.0)
    both(lambda: box("house", (-10.8, -7.4), (3.9, 5.9), (3.7, 4.5), 0.15))
    both(lambda: box("house", (0.6, 10.0), (3.9, 5.9), (3.7, 4.4), 0.15))
    # The cab, stores on the deck, and tail fins.
    box("mid", (5.4, 8.8), (-2.6, 2.6), (5.1, 6.7), 0.25, (0.2, 0.8, 0.3))
    box("glass", (8.0, 8.95), (-2.1, 2.1), (5.4, 6.3), 0.05, (0, 0.6, 0.2))
    both(lambda: box("grey", (1.2, 4.0), (1.6, 3.4), (4.3, 5.6), 0.15))
    both(lambda: box("mid", (-3.0, 0.2), (2.0, 3.6), (4.3, 5.1), 0.15))
    both(lambda: prism_side("house", [(-11.6, 4.4), (-11.8, 6.6), (-9.8, 4.8)], 3.4, 3.9, 0.05))
    # The crane, turned to the rear, its lattice jib over the deck.
    tube("low", (-7.2, 0, 4.3), (-7.2, 0, 5.2), 2.1, sides=24)
    box("steel", (-9.0, -5.8), (-1.5, 1.5), (5.1, 7.4), 0.2, 0.2)
    box("dark", (-6.0, -5.6), (-1.0, 1.0), (6.0, 7.0), 0)

    def joint(k, y, up):
        return (-6.0 + 1.5 * k, y * (1.0 - 0.07 * k), 6.6 + 0.42 * k - 0.028 * k * k + (0.9 - 0.07 * k if up else 0))
    for k in range(7):
        for y in (-1, 1):
            for up in (0, 1):
                tube("steel", joint(k, y, up), joint(k + 1, y, up), 0.17, sides=6)
            tube("steel", joint(k, y, 0), joint(k + 1, y, 1), 0.12, sides=6)
        tube("steel", joint(k, -1, 1), joint(k + 1, 1, 1), 0.12, sides=6)
        tube("steel", joint(k + 1, -1, 1), joint(k + 1, 1, 1), 0.14, sides=6)
    tube("low", joint(7, 0, 0), Vector(joint(7, 0, 0)) - Vector((0, 0, 1.4)), 0.1, sides=6)


def carryall(loaded):
    """The shape of its map sprites."""
    # The spine, ribbed, wider where the tail joins; and the round head with its canopy.
    tube("white", (-7.4, 0, 8.4), (5, 0, 8.4), 1.55, 1.45, sides=28)
    for x in (-3.4, -1.4, 1.0, 3.0):
        tube("mid", (x, 0, 8.4), (x + 0.35, 0, 8.4), 1.64, sides=28)
    loft("tail", [(-3.2, y, z) for y, z in ((-1.2, 7.4), (-1.2, 9.4), (1.2, 9.4), (1.2, 7.4))],
         [(-7.6, y, z) for y, z in ((-2.6, 7.2), (-2.4, 9.2), (2.4, 9.2), (2.6, 7.2))], "grey", 0.4)
    tube("dark", (-8.3, 0, 8.3), (-7.2, 0, 8.3), 1.0, 1.4, sides=24)
    head = [(4.0, 1.6), (5.0, 3.0), (6.6, 3.5), (8.2, 3.0), (9.4, 1.4), (9.4, -1.4), (8.2, -3.0), (6.6, -3.5), (5.0, -3.0), (4.0, -1.6)]
    plan("grey", head, (6.4, 8.6), 0.4)
    plan("white", [(x * 0.94 + 0.35, y * 0.9) for x, y in head], (8.4, 10.0), 0.4, 0.22)
    # The canopy, a band round the front.
    band = [(math.radians(a), r) for r, arc in ((2.95, range(-66, 67, 12)), (1.7, range(66, -67, -12))) for a in arc]
    plan("v_glass", [(5.9 + r * math.cos(a), r * math.sin(a)) for a, r in band], (9.0, 10.12), 0.06, 0.06)

    def side():
        for x in (0.5, 2.5):
            tube("steel", (x, 1.2, 8.3), (x, 6.6, 8.3), 0.42, sides=12)
        box("house", (-0.2, 3.2), (6.0, 10.0), (6.4, 10.0), 0.4, 0.3)
        box("grey", (-0.9, 3.9), (6.4, 9.6), (6.8, 9.5), 0.35)
        both_ends = ((3.8, 4.05), (-1.05, -0.8))
        for xs in both_ends:
            box("dark", xs, (7.0, 9.0), (7.3, 9.0), 0.05)
        low, high = 7.6, 8.7
        fin = [(-4.6, 1.8), (-7.0, 1.8), (-10.2, 5.6), (-9.2, 5.9)]
        loft("fin", [(x, y, low) for x, y in fin], [(x, y, high) for x, y in fin], "house", 0.15)
        tip = [(-9.1, 5.5), (-10.0, 5.2), (-11.3, 6.9), (-10.9, 7.0)]
        loft("tip", [(x, y, low + 0.1) for x, y in tip], [(x, y, high + 0.1) for x, y in tip], "white", 0.12)
    both(side)
    if loaded:
        box("house", (-7.8, 7.8), (-6.8, 6.8), (2.4, 6.0), 0.6, 0.5)
        box("low", (-3.1, -2.6), (-6.4, 6.4), (5.6, 6.12), 0.05)
    else:
        for x in (1.2, -2.6):
            tube("low", (x, 0, 7.0), (x, 0, 5.0), 0.5, 0.3, sides=12)


def ornithopter(frame):
    ball("white", (3.4, 0, 5.0), (3.4, 1.7, 1.6))
    ball("glass", (5.0, 0, 5.6), (1.6, 1.05, 0.95))
    prism("white", [(-1.6, 3.8), (-1.6, 6.0), (3.0, 6.4), (3.4, 3.6)], 1.3, 0.3)
    tube("white", (-1.4, 0, 5.0), (-9.4, 0, 5.4), 1.0, 0.34, sides=18)
    box("house", (-0.8, 1.6), (-1.0, 1.0), (6.05, 6.7), 0.2, 0.2)
    tube("house", (-4.6, 0, 5.15), (-3.6, 0, 5.1), 0.86, 0.93, sides=18)
    both(lambda: loft("fin", [(-8.0, 0.2, 5.3), (-9.8, 0.2, 5.3), (-11.2, 2.9, 6.6), (-10.2, 2.9, 6.6)],
                      [(-8.0, 0.2, 5.6), (-9.8, 0.2, 5.6), (-11.2, 2.9, 6.8), (-10.2, 2.9, 6.8)], "white", 0.04))
    both(lambda: loft("tip", [(-9.3, 2.1, 6.24), (-10.7, 2.1, 6.24), (-11.25, 3.0, 6.62), (-10.15, 3.0, 6.62)],
                      [(-9.3, 2.1, 6.5), (-10.7, 2.1, 6.5), (-11.25, 3.0, 6.9), (-10.15, 3.0, 6.9)], "house", 0.03))
    both(lambda: tube("dark", (5.6, 0.6, 4.2), (7.4, 0.6, 4.2), 0.18, sides=8))
    # The wings beat: raised and swept forward, level, and down and swept back.
    lift, sweep = ((38, 24), (4, 2), (-24, -20))[frame]

    def wing():
        with at(shift(0.8, 0.9, 6.0), turn(-sweep, "Z"), turn(lift, "X")):
            for x0, x1 in ((0.15, 1.7), (-1.6, -0.1)):
                loft("wing", [(x0, 0, 0), (x1, 0, 0), (x1 * 0.8, 10.4, 0), (x0 * 0.8, 10.4, 0)],
                     [(x0, 0, 0.22), (x1, 0, 0.22), (x1 * 0.8, 10.4, 0.14), (x0 * 0.8, 10.4, 0.14)], "white", 0.03)
                loft("wingtip", [(x0 * 0.86, 7.6, -0.05), (x1 * 0.86, 7.6, -0.05), (x1 * 0.79, 10.45, -0.05), (x0 * 0.79, 10.45, -0.05)],
                     [(x0 * 0.86, 7.6, 0.24), (x1 * 0.86, 7.6, 0.24), (x1 * 0.79, 10.45, 0.2), (x0 * 0.79, 10.45, 0.2)], "house", 0.03)
            box("orange", (-1.4, 1.5), (3.6, 4.3), (-0.02, 0.26), 0)
    both(wing)


def frigate(_):
    """Only its map sprite to go by: a ribbed hull, four pods, a wedge of a nose with red windows."""
    for k in range(5):
        x = -11.0 + 4.1 * k
        prof = [(-7.0, 3.4), (-6.0, 6.6), (-3.4, 9.0), (3.4, 9.0), (6.0, 6.6), (7.0, 3.4), (5.0, 1.4), (-5.0, 1.4)]
        loft("rib", [(x, y, z) for y, z in prof], [(x + 3.5, y, z) for y, z in prof], "white" if k % 2 else "steel", 0.35)
        loft("core", [(x + 3.3, y * 0.9, 1 + z * 0.86) for y, z in prof], [(x + 4.3, y * 0.9, 1 + z * 0.86) for y, z in prof], "low", 0)
    loft("nose", [(9.4, y, z) for y, z in prof], [(13.6, y * 0.92, 2.0 + (z - 1.4) * 0.36) for y, z in prof], "white", 0.3)
    with at(shift(11.7, 0, 7.05), turn(50, "Y")):
        both(lambda: box("red", (-0.6, 0.6), (0.5, 2.6), (-0.1, 0.25), 0.03))
    for x in (-8.6, 6.4):
        both(lambda: box("mid", (x - 2.0, x + 2.0), (6.4, 9.6), (3.2, 5.8), 0.4, 0.5))
        both(lambda: box("house", (x - 1.3, x + 1.3), (8.0, 9.7), (3.9, 5.95), 0.2, 0.4))
    for y in (-3.4, 0, 3.4):
        tube("low", (-13.4, y, 5.0), (-10.8, y, 5.0), 1.6, 1.4, sides=20)
        tube("dark", (-13.5, y, 5.0), (-13.2, y, 5.0), 1.15, sides=20)


# name: (body, frames, turret, how far behind the middle it turns, largest size on the map).
# Nothing on the ground is larger than the 16 pixels of a tile, whichever way it faces, though
# guns may stick out as they did in the sprites.  Aircraft are the size of theirs.
UNITS = {
    "tank": (tank_body, 1, tank_turret, 0.6, 15),
    "siege_tank": (siege("body"), 1, siege("turret"), 1.55, 16),
    "launcher": (launcher("grey", "white", "orange"), 1, None, 0, 15.5),
    "deviator": (launcher("mid", "black", "olive"), 1, None, 0, 15.5),
    "sonic_tank": (sonic, 1, None, 0, 15.5),
    "devastator": (devastator, 1, None, 0, 16),
    "trike": (trike(False), 1, None, 0, 14),
    "raider_trike": (trike(True), 1, None, 0, 14),
    "quad": (quad, 1, None, 0, 16),
    "harvester": (harvester, 1, None, 0, 16),
    "mcv": (mcv, 1, None, 0, 16),
    "carryall": (carryall, 2, None, 0, 25),
    "ornithopter": (ornithopter, 3, None, 0, 23),
    "frigate": (frigate, 1, None, 0, 28),
}


# The tanks are plate armour, with only their edges taken off.
CURVED = {"trike": 0.12, "raider_trike": 0.12, "quad": 0.1, "harvester": 0.42, "mcv": 0.42,
          "ornithopter": 0.42, "frigate": 0.42}


# ---- Building ---------------------------------------------------------------------------
def heading(d):
    return Matrix.Rotation(math.radians(90 - 360 / DIRECTIONS * d), 4, "Z")


def points(part, guns):
    return np.concatenate([coordinates(ob.data) for ob in part.objects if guns or not ob.name.startswith("gun")])


def extents(pts):
    """Half the width and the highest and lowest, over every direction."""
    w, lo, hi = 0, 1e9, -1e9
    for d in range(DIRECTIONS):
        p = pts @ np.array(heading(d).to_3x3()).T
        y = p[:, 1] * math.sin(ELEVATION) + p[:, 2] * math.cos(ELEVATION)
        w, lo, hi = max(w, abs(p[:, 0]).max()), min(lo, y.min()), max(hi, y.max())
    return float(w), float(lo), float(hi)


def build(name):
    """The parts, in the size they are drawn at, and what the game must know of them."""
    global PART, CURVE
    CURVE = CURVED.get(name, 0)
    body, frames, turret, pivot, fit = UNITS[name]
    random.seed(1)
    parts = []
    for f in list(range(frames)) + (["turret"] if turret else []):
        PART = bpy.data.collections.new("%s_%s" % (name, f))
        turret(0) if f == "turret" else body(f)
        parts.append(PART)

    # Turrets are modelled about the point they turn on, except the traced siege tank's.
    if name == "siege_tank":
        for ob in parts[-1].objects:
            ob.data.transform(shift(pivot))

    solid = np.concatenate([points(part, False) for part in parts[:frames]])
    # In the middle, whichever way it faces.
    mid = float(solid[:, 0].max() + solid[:, 0].min()) / 2
    solid = solid - (mid, 0, 0)
    pivot += mid
    w, lo, hi = extents(solid)
    k = fit / max(2 * w, hi - lo)

    size = shift() @ Matrix.Scale(k, 4)
    for i, part in enumerate(parts):
        for ob in part.objects:
            ob.data.transform(size if turret and i == len(parts) - 1 else size @ shift(-mid))
            for md in ob.modifiers:
                if md.type == "BEVEL":
                    md.width *= k

    centre = (lo + hi) / 2 * k
    reach = 0
    for i, part in enumerate(parts):
        w, lo, hi = extents(points(part, True))
        reach = max(reach, w, hi - centre, centre - lo)
    frame = math.ceil(2 * reach * 1.04 + 0.5)
    print("UNIT %s scale %.2f body %.1f x %.1f, picture %d px" % (name, k, 2 * extents(solid)[0] * k, (extents(solid)[2] - extents(solid)[1]) * k, frame))
    return parts, {"frame": frame, "frames": frames, "turret": bool(turret), "pivot": round(pivot * k, 3), "centre": centre}


def cubes(cells, size, origin, palette):
    """A mesh of cubes, each side in its own palette entry.  Where the edge of a shape goes up in
    even steps, one along and one up or across, the steps are filled to a slanted face."""
    bm, paint = bmesh.new(), []
    corners = {}

    def face(points, colour, towards):
        # Its corners the right way round, seen from outside.
        a, b, c = (Vector(p) for p in points[:3])
        if (b - a).cross(c - a).dot(Vector(towards)) < 0:
            points = points[::-1]
        for p in points:
            if p not in corners:
                corners[p] = bm.verts.new([o + q * size for o, q in zip(origin, p)])
        try:
            bm.faces.new([corners[p] for p in points])
        except ValueError:
            return
        paint.append(colour)

    def step(c, axis, s):
        c = list(c)
        c[axis] += s
        return tuple(c)

    def slot(axis, s):
        return 2 * axis + (s > 0)

    # Wedges: an empty cell with a cube on just one side along u and just one along v, whose own next
    # cubes make it part of a staircase.
    wedges = {}
    for c in cells:
        for axis, s in ((a, s) for a in range(3) for s in (-1, 1)):
            e = step(c, axis, s)
            if e in cells or e in wedges:
                continue
            for u, v in ((0, 1), (0, 2), (1, 2)):
                us = [k for k in (-1, 1) if step(e, u, k) in cells]
                vs = [k for k in (-1, 1) if step(e, v, k) in cells]
                if len(us) != 1 or len(vs) != 1 or (v == 2 and vs[0] > 0):
                    continue
                (p,), (q,) = us, vs
                # The steps are one cube in each direction, on either side.
                if step(step(e, u, p), v, -q) in cells or step(step(e, v, q), u, -p) in cells:
                    continue
                on = step(step(step(e, u, p), v, -q), u, p) in cells or step(step(step(e, v, q), u, -p), v, q) in cells
                if on:
                    wedges[e] = (u, v, p, q)
                    break
    for c, colours in cells.items():
        for axis in range(3):
            for s in (-1, 1):
                e = step(c, axis, s)
                if e in cells or (e in wedges and any(wedges[e][k] == axis and wedges[e][k + 2] == -s for k in (0, 1))):
                    continue
                u, v = [i for i in range(3) if i != axis]
                points = []
                for du, dv in ((0, 0), (1, 0), (1, 1), (0, 1)):
                    p = list(c)
                    p[axis] += s > 0
                    p[u] += du
                    p[v] += dv
                    points.append(tuple(p))
                face(points, colours[slot(axis, s)], [s if i == axis else 0 for i in range(3)])
    for e, (u, v, p, q) in wedges.items():
        w = 3 - u - v
        # The slanted face takes the colour of the cube below or beside it.
        below = cells[step(e, v, q)][slot(v, -q)]

        def corner(du, dv, dw):
            r = list(e)
            r[u] += du
            r[v] += dv
            r[w] += dw
            return tuple(r)
        pu, qv = p > 0, q > 0
        towards = [0, 0, 0]
        towards[u], towards[v] = -p, -q
        face([corner(pu, not qv, 0), corner(not pu, qv, 0), corner(not pu, qv, 1), corner(pu, not qv, 1)], below, towards)
        for s in (-1, 1):
            side = step(e, w, s)
            if side in cells or wedges.get(side) == (u, v, p, q):
                continue
            face([corner(pu, not qv, s > 0), corner(not pu, qv, s > 0), corner(pu, qv, s > 0)], below, [s if i == w else 0 for i in range(3)])
    me = bpy.data.meshes.new("cubes")
    bm.to_mesh(me)
    bm.free()

    # The house's shades as greys, which make_sheets.py turns back into them.
    rgb, house = [], []
    for colour, polygon in zip(paint, me.polygons):
        ours = 0x90 <= colour <= 0x96
        c = [0.1 + 0.72 * (0x96 - colour) / 6] * 3 if ours else [k / 255 for k in palette[colour]]
        rgb += [*(lin(255 * k) for k in c), 1] * polygon.loop_total
        house += [ours, ours, ours, 1] * polygon.loop_total
    for a, values in (("paint", rgb), ("house", house)):
        me.attributes.new(a, "FLOAT_COLOR", "CORNER")
        me.attributes[a].data.foreach_set("color", np.array(values, "f"))
    me.materials.append(MATS["sprite"])
    return bpy.data.objects.new("cubes", me)


def from_cubes(name):
    """The cubes of renders/detailed.py: in the size and the place of the sprites already."""
    global ELEVATION
    told = json.load(open("%s/%s.cells.json" % (OUT, name)))
    ELEVATION = math.radians(told["slope"])
    if "sprite" not in MATS:
        MATS["sprite"] = m = bpy.data.materials.new("sprite")
        m.use_nodes = True
        nodes, links = m.node_tree.nodes, m.node_tree.links
        for a in ("paint", "house"):
            n = nodes.new("ShaderNodeAttribute")
            n.name = n.attribute_name = a
        nodes["Principled BSDF"].inputs["Roughness"].default_value = 0.8
        links.new(nodes["paint"].outputs["Color"], nodes["Principled BSDF"].inputs["Base Color"])
    parts, reach = [], 0
    for shapes in told["pictures"]:
        part = bpy.data.collections.new(name)
        for cells, origin in shapes:
            ob = cubes({tuple(k): v for k, v in cells}, told["cube"], origin, told["palette"])
            part.objects.link(ob)
            w, lo, hi = extents(coordinates(ob.data))
            reach = max(reach, w, hi - told["centre"], told["centre"] - lo)
        parts.append(part)
    frame = math.ceil(2 * reach + 0.5)
    print("UNIT %s picture %d px" % (name, frame))
    return parts, {"frame": frame, "frames": len(parts) - told["turret"], "turret": told["turret"], "pivot": 0.0, "centre": told["centre"]}


# ---- Pictures ---------------------------------------------------------------------------
scene.render.engine = "CYCLES"
scene.view_settings.view_transform = "Standard"
scene.cycles.use_denoising = False
scene.render.film_transparent = True
scene.render.image_settings.color_mode = "RGBA"
prefs = bpy.context.preferences.addons["cycles"].preferences if "cycles" in bpy.context.preferences.addons else None
if prefs is None:
    bpy.ops.preferences.addon_enable(module="cycles")
    prefs = bpy.context.preferences.addons["cycles"].preferences
prefs.compute_device_type = "OPTIX"
prefs.get_devices()
for dev in prefs.devices:
    dev.use = dev.type == "OPTIX"
scene.cycles.device = "GPU"

world = bpy.data.worlds.new("sky")
scene.world = world
world.use_nodes = True
background = world.node_tree.nodes.get("Background") or world.node_tree.nodes.new("ShaderNodeBackground")
background.inputs["Color"].default_value = (1, 1, 1, 1)
background.inputs["Strength"].default_value = 0.62 if VOXELS else 0.3      # The sprites have their own shading.
sun = bpy.data.objects.new("sun", bpy.data.lights.new("sun", "SUN"))
sun.data.energy, sun.data.angle = 1.75 if VOXELS else 3.2, math.radians(7)
scene.collection.objects.link(sun)
cam = bpy.data.objects.new("cam", bpy.data.cameras.new("cam"))
cam.data.type = "ORTHO"
cam.data.clip_end = 5000
scene.collection.objects.link(cam)
scene.camera = cam


def clear():
    for ob in list(scene.collection.objects):
        if ob.type == "EMPTY":
            bpy.data.objects.remove(ob)


def instance(part, m):
    e = bpy.data.objects.new("i", None)
    e.instance_type, e.instance_collection = "COLLECTION", part
    e.matrix_world = m
    scene.collection.objects.link(e)


def only_mask(on):
    for name, m in MATS.items():
        nodes, links = m.node_tree.nodes, m.node_tree.links
        e = nodes.get("mask") or nodes.new("ShaderNodeEmission")
        e.name = "mask"
        e.inputs["Color"].default_value = (1, 1, 1, 1) if name == "house" else (0, 0, 0, 1)
        if name == "sprite":
            links.new(nodes["house"].outputs["Color"], e.inputs["Color"])
        out = next(n for n in nodes if n.type == "OUTPUT_MATERIAL")
        links.new((e if on else nodes["Principled BSDF"]).outputs[0], out.inputs["Surface"])


def sheet(name, parts, info):
    """All directions of all parts side by side in one picture, and again as a mask."""
    clear()
    frame, rows = info["frame"], 2 * len(parts)
    for i, part in enumerate(parts):
        for d in range(DIRECTIONS):
            x = (d % COLUMNS + 0.5) * frame
            y = -(2 * i + d // COLUMNS + 0.5) * frame
            # Along the ground, so that it lands in its cell.
            instance(part, shift(x, (y - info["centre"]) / math.sin(ELEVATION), 0) @ heading(d))
    sun.rotation_euler = Vector((0.62, -0.3, -0.72)).to_track_quat("-Z", "Y").to_euler()
    w, h = COLUMNS * frame, rows * frame
    aim = Vector((w / 2, -h / 2 / math.sin(ELEVATION), 0))
    cam.location = aim + Vector((0, -math.cos(ELEVATION), math.sin(ELEVATION))) * 2000
    cam.rotation_euler = (math.pi / 2 - ELEVATION, 0, 0)
    cam.data.ortho_scale = max(w, h)
    scene.render.resolution_x, scene.render.resolution_y = COLUMNS * CELL, rows * CELL
    for kind, samples in (("colour", 96), ("mask", 24)):
        only_mask(kind == "mask")
        scene.cycles.samples = samples
        scene.render.filepath = "%s/%s_%s.png" % (OUT, name, kind)
        bpy.ops.render.render(write_still=True)
    only_mask(False)
    json.dump(info, open("%s/%s.json" % (OUT, name), "w"))


def look(name, parts, info):
    """Side on and from above, larger."""
    clear()
    k = info["frame"]
    sun.rotation_euler = Vector((0.4, 0.6, -0.7)).to_track_quat("-Z", "Y").to_euler()
    turret = [parts[-1]] if info["turret"] else []
    for p in [parts[0]] + turret:
        o = shift(-info["pivot"]) if p in turret else shift()
        instance(p, o)
        instance(p, shift(k * 1.05) @ turn(-35, "Z") @ o)
    el = math.radians(12)
    cam.data.ortho_scale = 2.1 * k
    cam.location = Vector((k * 0.52, -math.cos(el) * 500, math.sin(el) * 500 + k * 0.14))
    cam.rotation_euler = (math.pi / 2 - el, 0, 0)
    scene.render.resolution_x, scene.render.resolution_y = 840, 300
    scene.cycles.samples = 48
    scene.render.filepath = "%s/%s_look.png" % (OUT, name)
    bpy.ops.render.render(write_still=True)


for unit in ONLY or UNITS:
    unit_parts, unit_info = (from_cubes if VOXELS else build)(unit)
    (look if WHAT == "looks" else sheet)(unit, unit_parts, unit_info)
