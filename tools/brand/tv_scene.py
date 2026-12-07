"""Popcorn & Play's pictures as 3D scenes: a soft, round little television on a sideboard in the evening,
with popcorn and a lamp, the room's lights out of focus behind it.

    blender -b --factory-startup --python tools/brand/tv_scene.py -- <screen.png> <out folder> [jobs] [--samples N] [--scale F]

jobs (default: all of them):
  banner   tv_banner.png, 1024x512: the whole scene for the HOME Menu
  icon     tv_icon.png, 768x768: the television alone, transparent
  title    title_*.png, 1200x720: the title screen's scene, a picture for each stage of the opening
           (dark; the lamp on and the bucket filling up, 0 to 4; the television on)
  wide     wide.png, 1920x720: the same with more of the room, for the README and the PC's dashboard
  kernels  kernel_*.png, 192x192: popped kernels to drop into the bucket, transparent
  set      set_room.png and set_tv.png, 1200x720: the wide television the highlighted video is shown on,
           straight on, and the room behind it
  wood     wood.png, 960x720: the table under the bottom screen
  curtain  curtain.png, 720x1440: one half of a velvet curtain, for going between screens, transparent
tools/brand/make_brand.py --render makes screen.png (what's on the television), runs this, and keeps the
pictures in tools/brand/art, so a normal build needs no Blender. Everything is modelled here; nothing is
downloaded.
"""
from __future__ import annotations

import math
import random
import sys
from pathlib import Path

import bpy
from mathutils import Vector

ARGS = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []


def opt(name: str, default: float) -> float:
    return float(ARGS[ARGS.index(name) + 1]) if name in ARGS else default


def srgb(h: str, a: float = 1.0):
    h = h.lstrip("#")
    c = [int(h[i:i + 2], 16) / 255 for i in (0, 2, 4)]
    return (*[v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4 for v in c], a)


# ---- set-up ---------------------------------------------------------------------------------------


def reset(samples: int, transparent: bool):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    sc = bpy.context.scene
    sc.render.engine = "CYCLES"
    sc.cycles.device = "CPU"
    sc.cycles.samples = samples
    sc.cycles.use_denoising = True
    sc.cycles.denoiser = "OPENIMAGEDENOISE"
    sc.render.film_transparent = transparent
    sc.render.image_settings.file_format = "PNG"
    sc.render.image_settings.color_mode = "RGBA" if transparent else "RGB"
    sc.view_settings.view_transform = "Filmic"  # keeps the orange orange and the play glyph white
    sc.view_settings.look = "High Contrast"
    sc.view_settings.exposure = 0.55
    w = bpy.data.worlds.new("World")
    sc.world = w
    w.use_nodes = True
    return sc


def world(color: str, strength: float):
    bg = bpy.context.scene.world.node_tree.nodes["Background"]
    bg.inputs["Color"].default_value = srgb(color)
    bg.inputs["Strength"].default_value = strength


def area(loc, target, energy, size, color):
    d = bpy.data.lights.new("area", "AREA")
    d.energy, d.size, d.color = energy, size, srgb(color)[:3]
    ob = bpy.data.objects.new("area", d)
    bpy.context.scene.collection.objects.link(ob)
    ob.location = loc
    ob.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
    return ob


def camera(loc, target, lens, res, focus=None, fstop=2.0):
    sc = bpy.context.scene
    cam = bpy.data.cameras.new("cam")
    cam.lens = lens
    ob = bpy.data.objects.new("cam", cam)
    sc.collection.objects.link(ob)
    ob.location = loc
    ob.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
    if focus is not None:
        cam.dof.use_dof = True
        cam.dof.focus_distance = (Vector(focus) - Vector(loc)).length
        cam.dof.aperture_fstop = fstop
    sc.camera = ob
    k = opt("--scale", 1.0)
    sc.render.resolution_x, sc.render.resolution_y = int(res[0] * k), int(res[1] * k)
    return ob


def render(path: Path):
    bpy.context.scene.render.filepath = str(path)
    bpy.ops.render.render(write_still=True)
    print("wrote", path)


# ---- materials ------------------------------------------------------------------------------------


def plain(name, color, rough=0.45, metal=0.0, coat=0.0, emit=None, strength=0.0, sss=0.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    b = m.node_tree.nodes["Principled BSDF"]
    b.inputs["Base Color"].default_value = srgb(color)
    b.inputs["Roughness"].default_value = rough
    b.inputs["Metallic"].default_value = metal
    b.inputs["Coat Weight"].default_value = coat
    b.inputs["Coat Roughness"].default_value = 0.08
    if emit:
        b.inputs["Emission Color"].default_value = srgb(emit)
        b.inputs["Emission Strength"].default_value = strength
    if sss:
        b.inputs["Subsurface Weight"].default_value = sss
        b.inputs["Subsurface Radius"].default_value = (0.05, 0.03, 0.015)
    return m


def wood(name, dark, light, scale=1.0, rough=0.38, along=0.7):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    b = nt.nodes["Principled BSDF"]
    co = nt.nodes.new("ShaderNodeTexCoord")
    mp = nt.nodes.new("ShaderNodeMapping")
    mp.inputs["Scale"].default_value = (along * scale, 7.0 * scale, 7.0 * scale)  # grain runs along x
    n = nt.nodes.new("ShaderNodeTexNoise")
    n.inputs["Scale"].default_value = 2.2
    n.inputs["Detail"].default_value = 9
    n.inputs["Distortion"].default_value = 0.7
    r = nt.nodes.new("ShaderNodeValToRGB")
    r.color_ramp.elements[0].position, r.color_ramp.elements[1].position = 0.34, 0.68
    r.color_ramp.elements[0].color, r.color_ramp.elements[1].color = srgb(dark), srgb(light)
    nt.links.new(co.outputs["Object"], mp.inputs["Vector"])
    nt.links.new(mp.outputs["Vector"], n.inputs["Vector"])
    nt.links.new(n.outputs["Fac"], r.inputs["Fac"])
    nt.links.new(r.outputs["Color"], b.inputs["Base Color"])
    b.inputs["Roughness"].default_value = rough
    b.inputs["Coat Weight"].default_value = 0.25
    b.inputs["Coat Roughness"].default_value = 0.2
    return m


def screen_mat(png: str, strength: float):
    """What's on the television: the picture gives its own light, under a glossy tube."""
    m = bpy.data.materials.new("screen")
    m.use_nodes = True
    nt = m.node_tree
    b = nt.nodes["Principled BSDF"]
    t = nt.nodes.new("ShaderNodeTexImage")
    t.image = bpy.data.images.load(png)
    nt.links.new(t.outputs["Color"], b.inputs["Emission Color"])
    b.inputs["Emission Strength"].default_value = strength
    b.inputs["Base Color"].default_value = (0.004, 0.006, 0.008, 1)
    b.inputs["Roughness"].default_value = 0.12
    return m


# ---- shapes ---------------------------------------------------------------------------------------


def add(ob, mat=None, parent=None, smooth=True):
    if ob.name not in bpy.context.scene.collection.objects:
        bpy.context.scene.collection.objects.link(ob)
    if mat:
        ob.data.materials.clear()
        ob.data.materials.append(mat)
    if parent:
        ob.parent = parent
    if smooth and ob.type == "MESH":
        for p in ob.data.polygons:
            p.use_smooth = True
    return ob


def mesh(name, verts, faces, mat=None, parent=None, smooth=True, uvs=None):
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts, [], faces)
    if uvs:
        lay = me.uv_layers.new(name="uv")
        for poly in me.polygons:
            for li in poly.loop_indices:
                lay.data[li].uv = uvs[me.loops[li].vertex_index]
    me.update()
    return add(bpy.data.objects.new(name, me), mat, parent, smooth)


def superellipse(a, b, n, k=96):
    pts = []
    for i in range(k):
        t = 2 * math.pi * i / k
        c, s = math.cos(t), math.sin(t)
        pts.append((a * math.copysign(abs(c) ** (2 / n), c), b * math.copysign(abs(s) ** (2 / n), s)))
    return pts


def pillow(name, a, b, rings, n=4.5, mat=None, parent=None):
    """A soft solid from superellipse rings along y: rings = [(y, inset)], closed at both ends."""
    K = 96
    verts, faces = [], []
    for y, inset in rings:
        for x, z in superellipse(max(0.001, a - inset), max(0.001, b - inset), n, K):
            verts.append((x, y, z))
    for r in range(len(rings) - 1):
        for i in range(K):
            j = (i + 1) % K
            faces.append((r * K + i, (r + 1) * K + i, (r + 1) * K + j, r * K + j))
    faces.append(tuple(range(K)))
    faces.append(tuple(reversed(range((len(rings) - 1) * K, len(rings) * K))))
    ob = mesh(name, verts, faces, mat, parent)
    return ob


def soft_box(name, a, b, depth, r, n=4.5, y0=0.0, mat=None, parent=None, seg=14):
    """a, b: half width and height; the front (-y) and back edges are rounded by r."""
    rings = []
    for i in range(seg + 1):
        t = math.pi / 2 * i / seg
        rings.append((y0 + r * (1 - math.cos(t)), r * (1 - math.sin(t))))  # the front face, then outwards
    back = [(2 * y0 + depth - y, inset) for y, inset in reversed(rings)]
    return pillow(name, a, b, rings + back, n, mat, parent)


def frame(name, a, b, width, depth, n, y, mat, parent):
    """A rounded ring (the trim round the screen)."""
    K, R = 96, 12
    verts, faces = [], []
    for i in range(K):
        t = 2 * math.pi * i / K
        c, s = math.cos(t), math.sin(t)
        px, pz = math.copysign(abs(c) ** (2 / n), c), math.copysign(abs(s) ** (2 / n), s)
        for j in range(R):
            q = 2 * math.pi * j / R
            o = width * math.cos(q)
            verts.append(((a + o) * px, y - depth * math.sin(q), (b + o) * pz))
    for i in range(K):
        for j in range(R):
            i2, j2 = (i + 1) % K, (j + 1) % R
            faces.append((i * R + j, i * R + j2, i2 * R + j2, i2 * R + j))
    return mesh(name, verts, faces, mat, parent)


def tube_glass(name, a, b, bulge, n, y, mat, parent):
    """The picture tube: a bulging superellipse with the picture mapped straight onto it."""
    K, R = 96, 24
    verts, uvs, faces = [(0, y - bulge, 0)], [(0.5, 0.5)], []
    for r in range(1, R + 1):
        f = r / R
        for x, z in superellipse(a * f, b * f, n, K):
            verts.append((x, y - bulge * (1 - f * f), z))
            uvs.append((0.5 + x / (2 * a), 0.5 + z / (2 * b)))
    for i in range(K):
        faces.append((0, 1 + i, 1 + (i + 1) % K))
    for r in range(R - 1):
        for i in range(K):
            j = (i + 1) % K
            p, q = 1 + r * K, 1 + (r + 1) * K
            faces.append((p + i, q + i, q + j, p + j))
    return mesh(name, verts, faces, mat, parent, uvs=uvs)


def lathe(name, profile, mat=None, parent=None, k=64, loc=(0, 0, 0), mats=None, pick=None):
    """Turned round z: profile = [(radius, z)]. mats + pick(sector) give stripes."""
    verts, faces, idx = [], [], []
    for r, z in profile:
        for i in range(k):
            t = 2 * math.pi * i / k
            verts.append((r * math.cos(t), r * math.sin(t), z))
    for p in range(len(profile) - 1):
        for i in range(k):
            j = (i + 1) % k
            faces.append((p * k + i, p * k + j, (p + 1) * k + j, (p + 1) * k + i))
            idx.append(pick(i) if pick else 0)
    ob = mesh(name, verts, faces, mat, parent)
    if mats:
        ob.data.materials.clear()
        for m in mats:
            ob.data.materials.append(m)
        for poly, i in zip(ob.data.polygons, idx):
            poly.material_index = i
    ob.location = loc
    return ob


def rod(name, p0, p1, r0, r1, mat, parent=None):
    p0, p1 = Vector(p0), Vector(p1)
    d = p1 - p0
    ob = lathe(name, [(0.0001, 0), (r0, 0), (r1, d.length), (0.0001, d.length)], mat, parent, 24)
    ob.location = p0
    ob.rotation_euler = d.to_track_quat("Z", "Y").to_euler()
    return ob


def ball(name, loc, r, mat, parent=None, sub=4):
    bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=sub, radius=r, location=loc)
    ob = bpy.context.active_object
    ob.name = name
    return add(ob, mat, parent)


# ---- the television -------------------------------------------------------------------------------


def television(screen_png: str | None, glow: float, bold: bool):
    """No picture: switched off. Feet at z = 0, the front faces -y. `bold` is the 48 px icon's: thicker thin parts, and the aerial
    (in the banner it would stand behind the lettering, its tip like an accent on a letter)."""
    root = bpy.data.objects.new("tv", None)
    bpy.context.scene.collection.objects.link(root)
    shell = plain("shell", "#F0702A", rough=0.32, coat=0.6)
    face = plain("face", "#FFE9C9", rough=0.4, coat=0.3)
    dark = plain("dark", "#14222A", rough=0.35, coat=0.3)
    chrome = plain("chrome", "#E8E6E0", rough=0.18, metal=1.0)
    leg = wood("leg", "#5A2F17", "#A0612F", 2.0)
    A, B, CZ = 0.80, 0.60, 0.80  # half width, half height, centre height

    body = soft_box("body", A, B, 0.78, 0.17, 4.2, 0.0, shell, root)
    body.location.z = CZ
    plate = soft_box("plate", A - 0.095, B - 0.095, 0.10, 0.035, 4.6, -0.035, face, root)
    plate.location.z = CZ
    sx = -0.135 if not bold else -0.115   # the screen sits to the left, the controls to the right
    sa, sb = (0.495, 0.405) if not bold else (0.525, 0.43)
    ring = frame("trim", sa + 0.012, sb + 0.012, 0.036, 0.034, 3.6, -0.035, dark, root)
    ring.location = (sx, 0, CZ)
    tube = screen_mat(screen_png, glow) if screen_png else plain("tube", "#1B2A2E", 0.10, coat=0.6)
    glass = tube_glass("glass", sa, sb, 0.075, 3.6, -0.03, tube, root)
    glass.location = (sx, 0, CZ)
    kx = 0.535
    for i, kz in enumerate((CZ + 0.27, CZ + 0.055)):
        r = 0.082 if not bold else 0.088
        k = lathe("knob", [(0.0001, 0.085), (r * 0.80, 0.085), (r * 0.93, 0.075), (r, 0.055), (r, 0.0)], dark if i else shell, root, 48)
        k.rotation_euler = (math.radians(90), 0, 0)
        k.location = (kx, -0.03, kz)
        o = lathe("knob_ring", [(r * 1.0, 0.02), (r * 1.22, 0.016), (r * 1.26, 0.0)], chrome, root, 48)
        o.rotation_euler = (math.radians(90), 0, 0)
        o.location = (kx, -0.033, kz)
        mark = soft_box("mark", 0.011, r * 0.36, 0.012, 0.004, 4, 0, face, root, 4)
        a = math.radians(35 if i else -28)
        mark.rotation_euler = (0, a, 0)
        mark.location = (kx + math.sin(a) * r * 0.42, -0.122, kz + math.cos(a) * r * 0.42)
    for i in range(4):  # the speaker
        s = soft_box("slot", 0.088, 0.0135, 0.02, 0.006, 4, 0, dark, root, 4)
        s.location = (kx, -0.045, CZ - 0.135 - i * 0.055)
    for x in (-0.50, 0.50):
        for y, out in ((0.16, -0.05), (0.62, 0.05)):
            rod("leg", (x * 1.14, y + out, 0.0), (x, y, 0.28), 0.030, 0.052, leg, root)
    if bold:
        base = lathe("aerial", [(0.17, 0), (0.168, 0.03), (0.14, 0.07), (0.08, 0.098), (0.0001, 0.104)], dark, root)
        base.location = (0, 0.36, CZ + B - 0.012)
        top = CZ + B + 0.06
        for side in (-1, 1):
            tip = (0.40 * side, 0.37, top + 0.36)
            rod("ear", (0.05 * side, 0.36, top), tip, 0.030, 0.020, chrome, root)
            ball("tip", tip, 0.060, face, root, 3)
    return root


# ---- the rest of the room -------------------------------------------------------------------------


def popped(c, rnd, tones, kern, root):
    """One popped kernel: a handful of puffs, sometimes with a bit of its shell."""
    m = rnd.choice(tones)
    for _ in range(rnd.randint(5, 7)):
        d = Vector((rnd.gauss(0, 1), rnd.gauss(0, 1), rnd.gauss(0, 1))).normalized()
        b = ball("puff", c + d * 0.033, rnd.uniform(0.024, 0.038), m, root, 2)
        b.scale = (rnd.uniform(.85, 1.15), rnd.uniform(.85, 1.15), rnd.uniform(.85, 1.15))
    if rnd.random() < 0.5:
        ball("seed", c + Vector((rnd.uniform(-.02, .02), -0.036, rnd.uniform(-.01, .02))), 0.016, kern, root, 2)


def corn_tones():
    return ([plain(f"corn{i}", c, 0.62, sss=0.25) for i, c in enumerate(("#FFF3D2", "#FFE9B4", "#FFDD8E", "#FFF8E4"))],
            plain("kernel", "#E39A2B", 0.5))


def popcorn(loc, s=1.0, seed=4, level=4):
    """The bucket, filled up to `level` layers (0 empty, 4 heaped, with two that got away beside it)."""
    rnd = random.Random(seed)
    root = bpy.data.objects.new("popcorn", None)
    bpy.context.scene.collection.objects.link(root)
    red, white = plain("stripe_r", "#D8362C", 0.5), plain("stripe_w", "#FFF6E6", 0.5)
    H, r0, r1, K = 0.62, 0.205, 0.285, 96
    prof = [(0.0001, 0.0), (r0, 0.0)] + [(r0 + (r1 - r0) * i / 8, H * i / 8) for i in range(1, 9)] + [(r1 + 0.012, H + 0.012), (r1 - 0.012, H + 0.006), (r0, 0.2)]
    lathe("bucket", prof, None, root, K, mats=[red, white], pick=lambda i: (i // 6) % 2)
    tones, kern = corn_tones()
    spots = []
    for ring, (rad, z, cnt) in enumerate(((0.245, H + 0.00, 17), (0.19, H + 0.075, 13), (0.12, H + 0.14, 9), (0.04, H + 0.185, 4))):
        for i in range(cnt):
            a = 2 * math.pi * (i + 0.5 * (ring % 2)) / cnt + rnd.uniform(-.12, .12)
            spots.append((rad * math.cos(a), rad * math.sin(a), z + rnd.uniform(-.02, .03), ring + 1))
    spots += [(0.42, -0.16, 0.035, 4), (0.33, -0.30, 0.035, 4)]  # two that got away
    for x, y, z, at in spots:
        if at <= level:
            popped(Vector((x, y, z)), random.Random(f"{seed} {x:.4f} {y:.4f}"), tones, kern, root)
    root.location = loc
    root.scale = (s, s, s)
    root.rotation_euler.z = math.radians(8)
    return root


def lamp(loc, s=1.0, on=True):
    """A table lamp: a cloth shade on a round glazed foot."""
    root = bpy.data.objects.new("lamp", None)
    bpy.context.scene.collection.objects.link(root)
    glaze = plain("glaze", "#F2B632", 0.22, coat=0.7)
    brass = plain("brass", "#D9A441", 0.25, metal=1.0)
    trim = plain("shade_trim", "#E08A3C", 0.8, emit="#FF8A30", strength=0.25 if on else 0)
    shade = plain("shade", "#FFE3B8", 0.85, emit="#FFA04A", strength=1.15 if on else 0)
    foot = [(0.0001, 0), (0.13, 0), (0.135, 0.02)] + [(0.215 * math.sin(math.pi * (0.16 + 0.76 * i / 16)) ** 0.8, 0.02 + 0.40 * i / 16) for i in range(1, 17)]
    lathe("foot", foot + [(0.045, 0.44)], glaze, root)
    lathe("neck", [(0.034, 0.42), (0.034, 0.54)], brass, root, 32)
    lathe("shade", [(0.365, 0.50), (0.225, 0.95), (0.215, 0.95), (0.355, 0.50)], shade, root)
    for rad, z in ((0.366, 0.505), (0.226, 0.945)):
        lathe("band", [(rad - 0.004, z - 0.016), (rad + 0.005, z - 0.014), (rad + 0.003, z + 0.014), (rad - 0.006, z + 0.016)], trim, root)
    root.location = loc
    root.scale = (s, s, s)
    for z, e in ((1.25, 14), (0.42, 5)) if on else ():  # up the wall, and down onto the wood
        d = bpy.data.lights.new("bulb", "POINT")
        d.energy, d.color, d.shadow_soft_size = e, srgb("#FFA550")[:3], 0.2
        o = bpy.data.objects.new("bulb", d)
        bpy.context.scene.collection.objects.link(o)
        o.location = (loc[0], loc[1] - (0.0 if z > 1 else 0.30 * s), loc[2] + z * s)
    return root


def room(lights=15.0, gap=2.35, high=0.0, sag2=0.95):
    """lights: how bright the string lights are; gap: how far either side of the middle the upper ones
    stay away from the lettering; high: hung this much higher; sag2: how far the lower string hangs."""
    rnd = random.Random(11)
    top = wood("walnut", "#4A2412", "#9A5A2C", 0.9, 0.33)
    b = soft_box("sideboard", 5.0, 0.16, 2.4, 0.05, 12, -0.95, top)
    b.location.z = -0.16
    wall = plain("wall", "#12605F", 0.9)
    mesh("wall", [(-9, 4.6, -3), (9, 4.6, -3), (9, 4.6, 6), (-9, 4.6, 6)], [(0, 1, 2, 3)], wall, smooth=False)
    # String lights in two swags, far out of focus.
    colors = ("#FFC36B", "#FFD9A0", "#FF9A5C", "#7FE3D2", "#FFC36B")
    mats = [plain(f"bulb{i}", c, emit=c, strength=lights) for i, c in enumerate(colors)]
    for x0, x1, z, sag, n in ((-4.4, 0.1, 2.35, 0.85, 9), (0.1, 4.4, 2.35, 0.75, 9), (-5.2, 5.2, 1.75, sag2, 12)):
        for i in range(n):
            f = i / (n - 1)
            x = x0 + (x1 - x0) * f
            if z > 2 and abs(x) < gap:
                continue  # behind the lettering: a glow in a gap reads as an accent
            ball("light", (x, 4.2, high + z - sag * 4 * f * (1 - f) + rnd.uniform(-.05, .05)), 0.055, mats[(i + (x0 > -1)) % 5], None, 2)
    # A plant in the corner, only a soft shape from here.
    leaf = plain("leaf", "#2E8B57", 0.5)
    clay, soil = plain("clay", "#C9683E", 0.7), plain("soil", "#3A2216", 0.9)
    lathe("pot", [(0.0001, -0.62), (0.27, -0.62), (0.37, 0.40), (0.42, 0.40), (0.43, 0.56), (0.37, 0.56), (0.36, 0.48)], clay, loc=(3.05, 3.0, 0))
    lathe("soil", [(0.0001, 0.50), (0.37, 0.49)], soil, loc=(3.05, 3.0, 0))
    for i in range(16):
        a = rnd.uniform(-1.15, 1.15)
        L = rnd.uniform(0.9, 1.5)
        o = ball("leaf", (3.05 + math.sin(a) * L * 0.55, 3.0 + rnd.uniform(-.3, .3), 0.55 + math.cos(a) * L * 0.62), 0.5, leaf, None, 3)
        o.scale = (0.20, 0.06, L * 0.75)
        o.rotation_euler = (rnd.uniform(-.3, .3), a, 0)


def banner(png: str, out: Path):
    reset(int(opt("--samples", 160)), False)
    world("#2A5A66", 0.35)
    room()
    tv = television(png, 2.1, False)
    tv.rotation_euler.z = math.radians(-5)
    tv.location = (0.0, 0.0, 0.0)
    popcorn((1.33, -0.10, 0.0), 1.12)
    lamp((-1.40, 0.20, 0.0), 1.12)
    area((-3.2, -3.8, 4.2), (0, 0, 0.7), 210, 2.6, "#FFD9AE")
    area((3.8, -3.0, 2.4), (0, 0, 0.7), 80, 3.0, "#A9D8FF")
    area((0.5, 3.4, 3.6), (0, 0.4, 1.0), 170, 2.0, "#FFE0B8")
    area((0, 2.2, 5.5), (0, 4.6, 1.2), 160, 3.0, "#8FE0D6")
    camera((0.0, -7.6, 1.70), (0.0, 0.0, 0.99), 59, (1024, 512), focus=(0, -0.05, 0.8), fstop=0.22)
    render(out / "tv_banner.png")


def icon(png: str, out: Path):
    reset(int(opt("--samples", 128)), True)
    bpy.context.scene.view_settings.exposure = 0.1
    world("#BFE6E2", 0.30)
    tv = television(png, 2.0, True)
    tv.rotation_euler.z = math.radians(-17)
    area((-3.0, -3.6, 4.4), (0, 0, 0.8), 250, 2.4, "#FFEBD2")
    area((3.6, -2.4, 2.0), (0, 0, 0.8), 46, 3.2, "#FFD9B8")
    area((0.6, 3.6, 3.4), (0, 0.4, 1.0), 150, 2.0, "#FFF1DC")
    camera((0.0, -9.0, 2.15), (0.02, 0.15, 0.92), 138, (768, 768))
    render(out / "tv_icon.png")


def title(png: str, out: Path, wide=False):
    """The title screen's scene from one camera, stage by stage."""
    def stage(name, lamp_on, tv_on, level, border=None):
        reset(int(opt("--samples", 160)), False)
        sc = bpy.context.scene
        world("#2A5A66" if lamp_on else "#1C3550", 0.35 if lamp_on else 0.16)
        room(15.0 if lamp_on else 0.05, gap=2.6 if wide else 3.3, high=0.36, sag2=0.50)
        tv = television(png if tv_on else None, 2.1, False)
        tv.rotation_euler.z = math.radians(-5)
        popcorn((1.36, -0.16, 0.0), 1.18, level=level)
        lamp((-1.42, 0.16, 0.0), 1.16, lamp_on)
        if lamp_on:
            k = 1.0 if tv_on else 0.72
            area((-3.2, -3.8, 4.2), (0, 0, 0.7), 210 * k, 2.6, "#FFD9AE")
            area((3.8, -3.0, 2.4), (0, 0, 0.7), 80 * k, 3.0, "#A9D8FF")
            area((0.5, 3.4, 3.6), (0, 0.4, 1.0), 170 * k, 2.0, "#FFE0B8")
            area((0, 2.2, 5.5), (0, 4.6, 1.2), 160 * k, 3.0, "#8FE0D6")
        else:  # the moon, from a window off to the right
            area((4.6, -2.2, 3.4), (0, 0, 0.6), 60, 1.6, "#7FA8E8")
            area((0, 2.2, 5.5), (0, 4.6, 1.2), 14, 3.0, "#6F9FE0")
        camera((0.0, -7.6, 1.86), (0.0, 0.0, 1.17), 57.5, (1200, 720), focus=(0, -0.05, 0.8), fstop=0.22)
        if wide:
            camera((0.0, -7.6, 1.80), (0.0, 0.0, 1.16), 39, (1920, 720), focus=(0, -0.05, 0.8), fstop=0.15)
            render(out / "wide.png")
            return
        if border:  # only what changes
            sc.render.use_border, sc.render.use_crop_to_border = True, False
            sc.render.border_min_x, sc.render.border_max_x, sc.render.border_min_y, sc.render.border_max_y = border
        render(out / f"title_{name}.png")

    if wide:
        stage("wide", True, True, 4)
        return
    stage("dark", False, False, 0)
    stage("fill0", True, False, 0)
    for n in range(1, 5):
        stage(f"fill{n}", True, False, n, (0.70, 0.95, 0.0, 0.60))
    stage("on", True, True, 4)


def kernels(out: Path):
    for i in range(4):
        reset(int(opt("--samples", 96)), True)
        world("#BFD6D2", 0.45)
        tones, kern = corn_tones()
        popped(Vector((0, 0, 0)), random.Random(50 + i), tones, kern, None)
        area((-2.2, -2.8, 3.4), (0, 0, 0), 120, 2.0, "#FFE4C4")
        area((2.4, 1.6, 1.4), (0, 0, 0), 40, 2.0, "#FFC890")
        camera((0.0, -3.0, 0.5), (0, 0, 0), 420, (192, 192))
        render(out / f"kernel_{i}.png")


def rounded(a, b, r, k=24):
    """A rounded rectangle's outline, half sizes a and b."""
    pts = []
    for q, (sx, sy) in enumerate(((1, 1), (-1, 1), (-1, -1), (1, -1))):
        for i in range(k):
            t = math.pi / 2 * (q + i / (k - 1))
            pts.append((sx * (a - r) + r * math.cos(t), sy * (b - r) + r * math.sin(t)))
    return pts


# The wide television, in the top screen's pixels (400 x 240): where the picture goes, and the set round it.
SET_PICTURE = (54, 13, 256, 144)  # x, y, w, h
SET_BODY = (35, -5, 333, 178)
SET_R = 13


def px(x, y):
    """A point of the top screen in the straight-on scene: 100 px to a unit, the middle at the origin."""
    return (x - 200) / 100, (120 - y) / 100


def wide_set(out: Path):
    """The television the highlighted video is shown on. Two pictures: the room and the sideboard with
    nothing on it, and the television with its shadow (its screen cut out: the video is drawn behind)."""
    def scene(transparent):
        reset(int(opt("--samples", 160)), transparent)
        world("#2A5A66", 0.35)
        area((-3.4, -4.6, 3.8), (0, 0, 0), 250, 2.6, "#FFD9AE")
        area((3.8, -3.6, 1.6), (0, 0, 0), 90, 3.0, "#A9D8FF")
        area((-0.4, 2.0, 3.4), (0, 0.2, 0.6), 110, 2.0, "#FFE0B8")
        cam = camera((0, -12, 0), (0, 0, 0), 50, (1200, 720))
        cam.data.type = "ORTHO"
        cam.data.ortho_scale = 4.0

    # The room: the title's, from its own camera, with nothing standing on the sideboard.
    reset(int(opt("--samples", 160)), False)
    world("#2A5A66", 0.35)
    room(15.0, gap=0, high=0.35, sag2=0.55)
    area((-3.2, -3.8, 4.2), (0, 0, 0.7), 160, 2.6, "#FFD9AE")
    area((0.5, 3.4, 3.6), (0, 0.4, 1.0), 130, 2.0, "#FFE0B8")
    area((0, 2.2, 5.5), (0, 4.6, 1.2), 160, 3.0, "#8FE0D6")
    camera((0.0, -7.6, 1.86), (0.0, 0.0, 1.17), 57.5, (1200, 720), focus=(0, -0.6, 0.0), fstop=0.16)
    render(out / "set_room.png")

    scene(True)
    shell = plain("shell", "#F0702A", rough=0.32, coat=0.6)
    face = plain("face", "#FFE9C9", rough=0.4, coat=0.3)
    dark = plain("dark", "#14222A", rough=0.35, coat=0.3)
    chrome = plain("chrome", "#E8E6E0", rough=0.18, metal=1.0)
    leg = wood("leg", "#5A2F17", "#A0612F", 2.0)
    bx, by, bw, bh = SET_BODY
    cx, cz = px(bx + bw / 2, by + bh / 2)
    body = soft_box("body", bw / 200, bh / 200, 0.9, 0.13, 7.5, 0.0, shell)
    body.location = (cx, 0, cz)
    plate = soft_box("plate", bw / 200 - 0.075, bh / 200 - 0.075, 0.10, 0.03, 9.0, -0.03, face)
    plate.location = (cx, 0, cz)
    sx, sy, sw, sh = SET_PICTURE
    px0, pz0 = px(sx + sw / 2, sy + sh / 2)
    # The trim: a rounded ring just outside the picture.
    K, R = 96, 12
    outline = rounded(sw / 200 + 0.022, sh / 200 + 0.022, SET_R / 100 + 0.022)
    n = len(outline)
    verts, faces = [], []
    for i, (x, z) in enumerate(outline):
        (xa, za), (xb, zb) = outline[i - 1], outline[(i + 1) % n]
        tx, tz = xb - xa, zb - za
        L = math.hypot(tx, tz) or 1
        nx, nz = tz / L, -tx / L
        for j in range(R):
            q = 2 * math.pi * j / R
            verts.append((x + nx * 0.030 * math.cos(q), -0.035 - 0.030 * math.sin(q), z + nz * 0.030 * math.cos(q)))
    for i in range(n):
        for j in range(R):
            i2, j2 = (i + 1) % n, (j + 1) % R
            faces.append((i * R + j, i * R + j2, i2 * R + j2, i2 * R + j))
    ring = mesh("trim", verts, faces, dark)
    ring.location = (px0, 0, pz0)
    # The picture's place: nothing at all there (the app draws the video behind it).
    hole = bpy.data.materials.new("hole")
    hole.use_nodes = True
    nt = hole.node_tree
    nt.nodes.clear()
    h, o = nt.nodes.new("ShaderNodeHoldout"), nt.nodes.new("ShaderNodeOutputMaterial")
    nt.links.new(h.outputs[0], o.inputs["Surface"])
    pts = rounded(sw / 200 + 0.02, sh / 200 + 0.02, SET_R / 100 + 0.02)
    cut = mesh("cut", [(x, -0.04, z) for x, z in pts], [tuple(range(len(pts)))], hole, smooth=False)
    cut.location = (px0, 0, pz0)
    kx = (sx + sw + 11 + bx + bw - 9) / 2
    for i, ky in enumerate((36, 72)):
        r = 0.115
        x, z = px(kx, ky)
        k = lathe("knob", [(0.0001, 0.085), (r * 0.80, 0.085), (r * 0.93, 0.075), (r, 0.055), (r, 0.0)], dark if i else shell, None, 48)
        k.rotation_euler = (math.radians(90), 0, 0)
        k.location = (x, -0.03, z)
        ringk = lathe("knob_ring", [(r * 1.0, 0.02), (r * 1.20, 0.016), (r * 1.24, 0.0)], chrome, None, 48)
        ringk.rotation_euler = (math.radians(90), 0, 0)
        ringk.location = (x, -0.033, z)
        mark = soft_box("mark", 0.014, r * 0.36, 0.012, 0.004, 4, 0, face, None, 4)
        a = math.radians(35 if i else -28)
        mark.rotation_euler = (0, a, 0)
        mark.location = (x + math.sin(a) * r * 0.42, -0.122, z + math.cos(a) * r * 0.42)
    for i in range(6):
        x, z = px(kx, 100 + i * 9)
        s = soft_box("slot", 0.12, 0.016, 0.02, 0.007, 4, 0, dark, None, 4)
        s.location = (x, -0.045, z)
    for lx in (bx + 44, bx + bw - 44):
        x, z = px(lx, by + bh - 4)
        rod("leg", (x + (0.05 if lx > 200 else -0.05), 0.2, z - 0.28), (x, 0.2, z), 0.05, 0.08, leg)
    render(out / "set_tv.png")


def table(out: Path):
    """The walnut the bottom screen's buttons lie on, seen from above in the lamp's light."""
    reset(int(opt("--samples", 128)), False)
    world("#2A3A40", 0.25)
    top = wood("walnut", "#3A1D10", "#7A4A28", 0.9, 0.45, along=0.42)
    nt = top.node_tree  # and the fine dark pores of real walnut
    b = nt.nodes["Principled BSDF"]
    base = b.inputs["Base Color"].links[0].from_socket
    co, mp, n = nt.nodes.new("ShaderNodeTexCoord"), nt.nodes.new("ShaderNodeMapping"), nt.nodes.new("ShaderNodeTexNoise")
    mp.inputs["Scale"].default_value = (2.4, 46, 1)
    n.inputs["Scale"].default_value, n.inputs["Detail"].default_value = 2.0, 4
    ramp, mix = nt.nodes.new("ShaderNodeValToRGB"), nt.nodes.new("ShaderNodeMixRGB")
    ramp.color_ramp.elements[0].position, ramp.color_ramp.elements[1].position = 0.30, 0.52
    ramp.color_ramp.elements[0].color, ramp.color_ramp.elements[1].color = (0.42, 0.40, 0.38, 1), (1, 1, 1, 1)
    mix.blend_type = "MULTIPLY"
    mix.inputs[0].default_value = 1.0
    nt.links.new(co.outputs["Object"], mp.inputs["Vector"])
    nt.links.new(mp.outputs["Vector"], n.inputs["Vector"])
    nt.links.new(n.outputs["Fac"], ramp.inputs["Fac"])
    nt.links.new(base, mix.inputs[1])
    nt.links.new(ramp.outputs["Color"], mix.inputs[2])
    nt.links.new(mix.outputs[0], b.inputs["Base Color"])
    mesh("top", [(-3, -3, 0), (3, -3, 0), (3, 3, 0), (-3, 3, 0)], [(0, 1, 2, 3)], top, smooth=False)
    for y in (-0.62, 0.40):  # the joints between three boards
        b = plain("joint", "#140804", 0.8)
        mesh("joint", [(-3, y - 0.006, 0.001), (3, y - 0.006, 0.001), (3, y + 0.006, 0.001), (-3, y + 0.006, 0.001)], [(0, 1, 2, 3)], b, smooth=False)
    area((-2.4, 2.6, 2.6), (0.2, 0.2, 0), 62, 1.8, "#FFC88E")
    area((2.6, -1.6, 2.6), (0, 0, 0), 26, 2.4, "#8FC8D8")
    cam = camera((0, 0, 6), (0, 0.0001, 0), 50, (960, 720))
    cam.rotation_euler = (0, 0, 0)
    cam.data.type = "ORTHO"
    cam.data.ortho_scale = 3.2
    render(out / "wood.png")


def curtain(out: Path):
    """The left half of a velvet curtain, as tall as both screens, with a gold trim along its hem."""
    reset(int(opt("--samples", 128)), True)
    world("#6A3A40", 0.55)
    red = plain("velvet", "#96101A", 0.9)
    b = red.node_tree.nodes["Principled BSDF"]
    b.inputs["Sheen Weight"].default_value = 0.9
    b.inputs["Sheen Roughness"].default_value = 0.35
    b.inputs["Sheen Tint"].default_value = srgb("#FF8A78")
    gold = plain("gold", "#E2A93C", 0.45, metal=0.6)
    W, H, NX, NZ = 2.4, 4.8, 420, 60

    def depth(x, z):
        f = (z + H / 2) / H  # 0 at the hem
        u = x * 1.0 + 0.007 * math.sin(1.3 * z + x * 2.0)
        fold = math.sin(u * 15.2) + 0.35 * math.sin(u * 30.4 + 0.8) + 0.25 * math.sin(u * 7.1 + 1.3)
        return 0.125 * fold * (1.12 - 0.22 * f)

    verts, faces, mats = [], [], []
    for j in range(NZ + 1):
        z = -H / 2 + H * j / NZ
        for i in range(NX + 1):
            x = -W / 2 + W * i / NX
            edge = 0
            verts.append((x * 0.985 + edge, depth(x, z), z))
    for j in range(NZ):
        for i in range(NX):
            p = j * (NX + 1) + i
            faces.append((p, p + 1, p + NX + 2, p + NX + 1))
            mats.append(1 if j in (3, 4) else 0)
    ob = mesh("curtain", verts, faces, red)
    ob.data.materials.append(gold)
    for poly, m in zip(ob.data.polygons, mats):
        poly.material_index = m
    area((-4.6, -3.0, 2.6), (0, 0, 0.2), 340, 1.4, "#FFE2C0")
    area((3.0, -3.0, -1.0), (0, 0, -0.6), 70, 2.4, "#FFB890")
    cam = camera((0, -12, 0), (0, 0, 0), 50, (720, 1440))
    cam.data.type = "ORTHO"
    cam.data.ortho_scale = 4.8
    render(out / "curtain.png")


JOBS = ("banner", "icon", "title", "wide", "kernels", "set", "wood", "curtain")


def main():
    png, out = ARGS[0], Path(ARGS[1])
    jobs = [a for a in ARGS[2:] if a in JOBS] or JOBS
    for job in jobs:
        {"banner": lambda: banner(png, out), "icon": lambda: icon(png, out), "title": lambda: title(png, out), "wide": lambda: title(png, out, True),
         "kernels": lambda: kernels(out), "set": lambda: wide_set(out), "wood": lambda: table(out),
         "curtain": lambda: curtain(out)}[job]()  # fmt: skip


main()
