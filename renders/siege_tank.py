"""Dune II siege tank, traced from the game's own side-on picture.

  blender -b -P siege_tank.py -- <out dir> [samples]

Profiles are in pixels of that picture enlarged six times (1092 x 660), so they
can be checked against it: P() turns them into metres.  The tank faces +X.
"""
import bpy, bmesh, math, sys
from mathutils import Vector

args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else ["."]
OUT = args[0]
SAMPLES = int(args[1]) if len(args) > 1 else 128

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene


def P(px, py):
    return ((px - 550) / 100.0, (515 - py) / 100.0)


def lin(rgb):
    return tuple((c / 255 / 12.92) if c / 255 <= 0.04045 else ((c / 255 + 0.055) / 1.055) ** 2.4 for c in rgb)


# ---- Materials ------------------------------------------------------------------
def mat(name, rgb, metallic=0.0, rough=0.6):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    b = m.node_tree.nodes["Principled BSDF"]
    b.inputs["Base Color"].default_value = (*lin(rgb), 1)
    b.inputs["Metallic"].default_value = metallic
    b.inputs["Roughness"].default_value = rough
    return m


def armour(name, rgb):
    """Painted plate: faint mottling, and a few patches worn to bare metal."""
    m = mat(name, rgb, 0.0, 0.62)
    nt = m.node_tree
    b = nt.nodes["Principled BSDF"]
    co = nt.nodes.new("ShaderNodeNewGeometry")

    def noise(scale, detail):
        n = nt.nodes.new("ShaderNodeTexNoise")
        n.inputs["Scale"].default_value = scale
        n.inputs["Detail"].default_value = detail
        nt.links.new(co.outputs["Position"], n.inputs["Vector"])
        return n.outputs[0]

    def ramp(src, p0, c0, p1, c1):
        r = nt.nodes.new("ShaderNodeValToRGB")
        r.color_ramp.elements[0].position, r.color_ramp.elements[0].color = p0, (*c0, 1)
        r.color_ramp.elements[1].position, r.color_ramp.elements[1].color = p1, (*c1, 1)
        nt.links.new(src, r.inputs[0])
        return r.outputs[0]

    base = lin(rgb)
    paint = m_paint = ramp(noise(1.6, 6), 0.3, tuple(c * 0.78 for c in base), 0.7, tuple(min(1, c * 1.1) for c in base))
    worn = ramp(noise(1.1, 9), 0.63, (0, 0, 0), 0.645, (1, 1, 1))
    mix = nt.nodes.new("ShaderNodeMix")
    mix.data_type = "RGBA"
    nt.links.new(worn, mix.inputs[0])
    nt.links.new(paint, mix.inputs[6])
    mix.inputs[7].default_value = (*lin((176, 172, 184)), 1)
    nt.links.new(mix.outputs[2], b.inputs["Base Color"])
    nt.links.new(worn, b.inputs["Metallic"])
    m_paint.node.name = "paint"
    return m


TAN = armour("armour", (220, 172, 140))
PAD = mat("track_pad", (170, 134, 108), 0.0, 0.75)
WHEEL = mat("wheel", (112, 78, 62), 0.45, 0.38)
METAL = mat("bare_metal", (168, 166, 190), 0.85, 0.3)
DARK = mat("dark", (20, 14, 18), 0.0, 0.9)
GLASS = mat("glass", (40, 48, 70), 0.6, 0.12)


# ---- Building blocks ----------------------------------------------------------------
def finish(ob, m, bevel=0.0, segments=3):
    me = ob.data
    me.materials.append(m)
    for p in me.polygons:
        p.use_smooth = True
    me.set_sharp_from_angle(angle=math.radians(35))
    if bevel > 0:
        md = ob.modifiers.new("bevel", "BEVEL")
        md.width = bevel
        md.segments = segments
        md.limit_method = "ANGLE"
        md.angle_limit = math.radians(25)
        md.harden_normals = True
    return ob


def mesh(name, bm, m, bevel=0.0):
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    ob = bpy.data.objects.new(name, me)
    scene.collection.objects.link(ob)
    return finish(ob, m, bevel)


def prism(name, pts, near, far, m, bevel=0.05):
    """The (x, z) outline pts drawn out along Y; near and far give y for (x, z)."""
    bm = bmesh.new()
    a = [bm.verts.new((x, near(x, z), z)) for x, z in pts]
    b = [bm.verts.new((x, far(x, z), z)) for x, z in pts]
    bm.faces.new(a)
    bm.faces.new(b)
    for i in range(len(pts)):
        j = (i + 1) % len(pts)
        bm.faces.new((a[i], a[j], b[j], b[i]))
    return mesh(name, bm, m, bevel)


def across(name, px, hw, m, bevel=0.05):
    """An outline across the whole tank; hw(x, z) is its half width."""
    return prism(name, [P(*p) for p in px], lambda x, z: -hw(x, z), hw, m, bevel)


def sides(name, px, y0, y1, m, bevel=0.03):
    """The same outline on both sides of the tank."""
    for s in (-1, 1):
        prism(name, [P(*p) for p in px], lambda x, z: s * y0, lambda x, z: s * y1, m, bevel)


def box(name, loc, size, m, bevel=0.0, rot=(0, 0, 0)):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    for v in bm.verts:
        v.co = Vector((v.co.x * size[0], v.co.y * size[1], v.co.z * size[2]))
    ob = mesh(name, bm, m, bevel)
    ob.location, ob.rotation_euler = loc, rot
    return ob


def cyl(name, a, b, r, m, bevel=0.0, r2=None):
    a, b = Vector(a), Vector(b)
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=True, segments=40, radius1=r, radius2=r if r2 is None else r2, depth=(b - a).length)
    ob = mesh(name, bm, m, bevel)
    ob.location = (a + b) / 2
    ob.rotation_mode = "QUATERNION"
    ob.rotation_quaternion = (b - a).to_track_quat("Z", "Y")
    return ob


def dome(name, loc, r, squash, m):
    bm = bmesh.new()
    bmesh.ops.create_uvsphere(bm, u_segments=40, v_segments=24, radius=r)
    for v in bm.verts:
        v.co.y *= squash
    ob = mesh(name, bm, m)
    ob.location = loc
    return ob


W = 3.0     # Half the tank's width at the skirts.

# ---- Hull --------------------------------------------------------------------------
hull_w = lambda x, z: W - 0.28 * (z - 0.87)
across("hull", [(168, 358), (184, 338), (918, 338), (936, 360), (928, 390), (815, 390), (775, 428),
                (325, 428), (290, 390), (172, 390)], hull_w, TAN, 0.07)
sides("skirt", [(238, 396), (286, 398), (322, 441), (778, 441), (814, 398), (852, 396), (846, 430), (802, 476),
                (625, 482), (592, 470), (558, 482), (312, 480), (264, 440)], W - 0.35, W, TAN, 0.04)
sides("gap", [(286, 392), (820, 392), (800, 465), (310, 465)], 1.7, W - 0.22, DARK, 0)
# The body between the tracks, with a nose and a tail plate.
across("belly", [(165, 345), (935, 345), (975, 400), (930, 465), (170, 465), (128, 400)],
       lambda x, z: 1.6, TAN, 0.07)

# Side details: vents, the long slot, panel seams, rivets.
for s in (-1, 1):
    for k in range(4):
        x, z = P(200 + k * 10, 366)
        box("vent", (x, s * hull_w(x, z), z), (0.045, 0.03, 0.34), DARK, rot=(s * math.atan(0.28), 0, 0))
    x, z = P(360, 366)
    box("slot", (x, s * hull_w(x, z), z), (1.0, 0.05, 0.1), DARK, rot=(s * math.atan(0.28), 0, 0))
    for px in (400, 572, 735):
        x, z = P(px, 390)
        box("seam", (x, s * hull_w(x, z), z), (0.018, 0.03, 0.66), DARK, rot=(s * math.atan(0.28), 0, 0))
    for px in (320, 470, 518, 770):
        x, z = P(px, 462)
        cyl("rivet", (x, s * (W - 0.02), z), (x, s * (W + 0.02), z), 0.05, DARK)

# ---- Running gear ---------------------------------------------------------------------
Y0, Y1 = 1.75, 2.9          # The track's inner and outer edge.
AX, AZ, R = 3.54, 0.84, 0.70  # Wheel centres, and the radius the pads run at.
for s in (-1, 1):
    # The dark inside of the track.
    box("track_core", (0, s * (Y0 + Y1 - 0.3) / 2, AZ), (2 * AX, Y1 - Y0 - 0.3, 1.1), DARK)
    for ex in (-AX, AX):
        cyl("track_end", (ex, s * Y0, AZ), (ex, s * (Y1 - 0.3), AZ), 0.62, DARK)
        dome("wheel", (ex, s * (Y1 - 0.3), AZ), 0.57, 0.62, WHEEL)
        cyl("hub", (ex, s * 2.88, AZ), (ex, s * 2.99, AZ), 0.12, METAL, 0.02)
        cyl("hub_hole", (ex, s * 2.95, AZ), (ex, s * 3.0, AZ), 0.06, DARK)

    def pad(x, z, ang, outer, inner):
        """A pad with its broad face outwards: the gaps between two make the dark teeth."""
        bm = bmesh.new()
        sect = [(-inner / 2, -0.13), (inner / 2, -0.13), (outer / 2, 0.06), (outer / 2, 0.15), (-outer / 2, 0.15), (-outer / 2, 0.06)]
        ca, sa = math.cos(ang), math.sin(ang)     # ang: the outward direction.
        ring = []
        for y in (Y0, Y1):
            ring.append([bm.verts.new((x + ca * o - sa * t, s * y, z + sa * o + ca * t)) for t, o in sect])
        bm.faces.new(ring[0])
        bm.faces.new(ring[1])
        for i in range(6):
            j = (i + 1) % 6
            bm.faces.new((ring[0][i], ring[0][j], ring[1][j], ring[1][i]))
        mesh("pad", bm, PAD, 0.025)

    n = 12
    for k in range(n + 1):
        pad(-AX + 2 * AX * k / n, AZ - R, -math.pi / 2, 0.57, 0.24)
    for ex, sg in ((-AX, -1), (AX, 1)):
        for deg in (-46, 2, 50):
            a = math.radians(deg)
            a = a if sg > 0 else math.pi - a
            pad(ex + math.cos(a) * (R + 0.08), AZ + math.sin(a) * R, a, 0.72, 0.42)

# ---- Turret --------------------------------------------------------------------------
turret_w = lambda x, z: 1.95 - 0.55 * (z - 1.77)
cyl("turret_ring", (-0.9, 0, 1.7), (-0.9, 0, 1.84), 1.85, DARK)
across("turret_low", [(240, 334), (300, 314), (436, 312), (445, 334)], lambda x, z: 2.15 - 0.6 * (z - 1.77), TAN, 0.04)
across("turret", [(290, 334), (300, 312), (303, 264), (332, 260), (525, 265), (638, 265), (690, 252), (742, 322), (722, 334)],
       turret_w, TAN, 0.06)
across("turret_roof", [(345, 262), (375, 253), (486, 253), (500, 266)], lambda x, z: 1.1, TAN, 0.03)

gun_w = lambda x, z: 1.22 - 0.13 * (x - 0.9) - 0.12 * (z - 2.4)
across("gun_housing", [(636, 264), (690, 249), (1004, 222), (1006, 236), (958, 258), (880, 274), (838, 290),
                       (802, 317), (745, 322), (700, 322)], gun_w, TAN, 0.05)
across("gun_under", [(722, 320), (800, 316), (838, 288), (958, 256), (958, 264), (880, 280), (842, 296), (806, 324), (735, 334)],
       lambda x, z: gun_w(x, z) - 0.18, DARK, 0.02)
for y in (-0.36, 0.36):
    a, b = Vector((*P(840, 262),)), Vector((*P(1068, 246),))
    A, B = Vector((a.x, y, a.y)), Vector((b.x, y, b.y))
    d = (B - A).normalized()
    cyl("barrel", A, B, 0.165, METAL, 0.015)
    cyl("muzzle", B - d * 0.32, B, 0.2, METAL, 0.03)
    cyl("bore", B - d * 0.1, B + d * 0.004, 0.11, DARK)

for s in (-1, 1):
    # The three dark slits, seams, and the plate over the rear of the turret.
    for px, w in ((551, 0.42), (612, 0.32), (670, 0.2)):
        x, z = P(px, 296)
        box("slit", (x, s * turret_w(x, z), z), (w, 0.05, 0.085), DARK, rot=(s * math.atan(0.55), 0, 0))
    for px in (525, 580):
        x, z = P(px, 297)
        box("seam", (x, s * turret_w(x, z), z), (0.018, 0.03, 0.55), DARK, rot=(s * math.atan(0.55), 0, 0))
    # Rear lens in its housing.
    x, z = P(312, 277)
    cyl("lens_ring", (x + 0.2, s * 1.05, z), (x - 0.14, s * 1.05, z), 0.16, METAL, 0.02)
    cyl("lens", (x, s * 1.05, z), (x - 0.15, s * 1.05, z), 0.115, GLASS)

# Roof hatches and a vision block.
for y in (-0.5, 0.5):
    x, z = P(430, 253)
    cyl("hatch", (x, y, z - 0.02), (x, y, z + 0.05), 0.36, TAN, 0.02)
x, z = P(590, 265)
box("vision_block", (x, 0, z + 0.03), (0.35, 0.9, 0.12), DARK, 0.02)

# ---- Nose, tail, and the arm on the back ------------------------------------------------
for s in (-1, 1):
    cyl("lamp", (4.0, s * 1.15, 1.42), (4.13, s * 1.15, 1.37), 0.15, METAL, 0.02)
    cyl("lamp_glass", (4.1, s * 1.15, 1.385), (4.145, s * 1.15, 1.367), 0.11, GLASS)
for k in range(5):
    box("grille", (-4.06, 0, 1.0 + k * 0.1), (0.14, 1.9, 0.04), DARK, rot=(0, math.radians(0), 0))
ax, az = P(40, 362)
bx, bz = P(140, 362)
cyl("arm", (bx, 2.2, bz), (ax, 2.2, az), 0.075, WHEEL, 0.01)
cyl("arm_sleeve", (P(105, 0)[0], 2.2, az), (P(62, 0)[0], 2.2, az), 0.12, PAD, 0.02)
dome("arm_ball", (ax, 2.2, az), 0.14, 1.0, METAL)
cyl("arm_hook", (ax, 2.2, az), (ax + 0.02, 2.2, az - 0.42), 0.05, METAL, 0.01)
cyl("arm_strut", (P(62, 0)[0], 2.2, az), (P(95, 0)[0], 2.2, P(0, 400)[1]), 0.045, WHEEL)

# ---- Desert, sky, light -----------------------------------------------------------------
bm = bmesh.new()
bmesh.ops.create_grid(bm, x_segments=2, y_segments=2, size=300)
sand = mat("sand", (226, 180, 96), 0, 0.95)
nt = sand.node_tree
geo = nt.nodes.new("ShaderNodeNewGeometry")
mp = nt.nodes.new("ShaderNodeMapping")
mp.inputs["Scale"].default_value = (0.5, 1.6, 1)
nz = nt.nodes.new("ShaderNodeTexNoise")
nz.inputs["Scale"].default_value = 1.4
nz.inputs["Detail"].default_value = 8
rp = nt.nodes.new("ShaderNodeValToRGB")
rp.color_ramp.elements[0].position, rp.color_ramp.elements[0].color = 0.35, (*lin((196, 146, 72)), 1)
rp.color_ramp.elements[1].position, rp.color_ramp.elements[1].color = 0.65, (*lin((236, 194, 108)), 1)
bp = nt.nodes.new("ShaderNodeBump")
bp.inputs["Strength"].default_value = 0.5
bp.inputs["Distance"].default_value = 0.15
nt.links.new(geo.outputs["Position"], mp.inputs[0])
nt.links.new(mp.outputs[0], nz.inputs["Vector"])
nt.links.new(nz.outputs[0], rp.inputs[0])
nt.links.new(rp.outputs[0], nt.nodes["Principled BSDF"].inputs["Base Color"])
nt.links.new(nz.outputs[0], bp.inputs["Height"])
nt.links.new(bp.outputs[0], nt.nodes["Principled BSDF"].inputs["Normal"])
mesh("ground", bm, sand)

world = bpy.data.worlds.new("sky")
scene.world = world
world.use_nodes = True
nt = world.node_tree
tc = nt.nodes.new("ShaderNodeTexCoord")
sep = nt.nodes.new("ShaderNodeSeparateXYZ")
rp = nt.nodes.new("ShaderNodeValToRGB")
rp.color_ramp.elements[0].position, rp.color_ramp.elements[0].color = 0.0, (*lin((124, 200, 168)), 1)
rp.color_ramp.elements[1].position, rp.color_ramp.elements[1].color = 0.17, (*lin((126, 172, 194)), 1)
nt.links.new(tc.outputs["Generated"], sep.inputs[0])
nt.links.new(sep.outputs["Z"], rp.inputs[0])
nt.links.new(rp.outputs[0], nt.nodes["Background"].inputs["Color"])
nt.nodes["Background"].inputs["Strength"].default_value = 0.8

light = bpy.data.lights.new("sun", "SUN")
light.energy, light.color, light.angle = 3.7, (1.0, 0.95, 0.88), math.radians(1.5)
sun = bpy.data.objects.new("sun", light)
sun.rotation_euler = Vector((-0.35, 0.62, -0.85)).to_track_quat("-Z", "Y").to_euler()
scene.collection.objects.link(sun)

# ---- Render ---------------------------------------------------------------------------
scene.render.engine = "CYCLES"
scene.cycles.samples = SAMPLES
scene.cycles.use_denoising = True
scene.view_settings.view_transform = "Standard"
prefs = bpy.context.preferences.addons["cycles"].preferences
for kind in ("OPTIX", "CUDA"):
    try:
        prefs.compute_device_type = kind
        prefs.get_devices()
        if any(d.type == kind for d in prefs.devices):
            for d in prefs.devices:
                d.use = d.type == kind
            scene.cycles.device = "GPU"
            break
    except Exception:
        pass


def shot(name, loc, target, lens=50, shift=0.0, size=(1600, 900)):
    cam = bpy.data.objects.new(name, bpy.data.cameras.new(name))
    scene.collection.objects.link(cam)
    cam.location = loc
    cam.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
    cam.data.lens = lens
    cam.data.shift_y = shift
    scene.camera = cam
    scene.render.resolution_x, scene.render.resolution_y = size
    scene.render.filepath = "%s/%s.png" % (OUT, name)
    bpy.ops.render.render(write_still=True)


# The same framing as the game's picture, and then from in front.
shot("siege-tank-v2-side", (-0.04, -25, 0.83), (-0.04, 0, 0.83), lens=72.5, shift=0.093, size=(1092, 660))
shot("siege-tank-v2-rear", (-11.5, -11.0, 4.6), (0.0, 0, 1.35), lens=48)
shot("siege-tank-v2-front", (11.0, -12.0, 3.3), (0.35, 0, 1.55), lens=48)
bpy.ops.wm.save_as_mainfile(filepath="%s/siege-tank-v2.blend" % OUT)

# The same tank with its paint in the Atreides colour, as on the map.
ramp = TAN.node_tree.nodes["paint"].color_ramp
for e, k in ((ramp.elements[0], 0.78), (ramp.elements[1], 1.1)):
    e.color = (*(c * k for c in lin((66, 104, 200))), 1)
shot("siege-tank-v2-atreides", (11.0, -12.0, 3.3), (0.35, 0, 1.55), lens=48)
