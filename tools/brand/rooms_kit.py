"""What the rooms are built from (tools/brand/rooms_scene.py): materials, furniture, snacks and lamps, all modelled
here. Metres; the television hangs on or stands before the wall at y = 0 and faces -y; x goes right, z up.

Every light belongs to one of two sets, the room's own and the television's, and each set is rendered by itself
(main() in rooms_scene.py), so the app can let the television flicker and take on a video's colours.
"""
from __future__ import annotations

import math
import random
from pathlib import Path

import bpy
from mathutils import Matrix, Vector

TEX = Path(__file__).resolve().parent / "tex"  # materials from Poly Haven (CC0), put there by make_rooms.py

ART = Path(__file__).resolve().parent / "art2d"  # posters, skies and views, drawn by make_rooms.py

ROOM: list = []  # lights and glowing materials of the room
SCREEN: list = []  # the television's


def srgb(h: str, a: float = 1.0):
    h = h.lstrip("#")
    c = [int(h[i:i + 2], 16) / 255 for i in (0, 2, 4)]
    return (*[v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4 for v in c], a)


def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    ROOM.clear()
    SCREEN.clear()
    sc = bpy.context.scene
    sc.render.engine = "CYCLES"
    prefs = bpy.context.preferences.addons["cycles"].preferences
    for kind in ("OPTIX", "CUDA"):
        try:
            prefs.compute_device_type = kind
            prefs.get_devices()
            if any(d.type == kind for d in prefs.devices):
                for d in prefs.devices:
                    d.use = d.type == kind
                sc.cycles.device = "GPU"
                break
        except TypeError:
            continue
    sc.cycles.use_denoising = True
    sc.cycles.denoiser = "OPENIMAGEDENOISE"
    sc.cycles.max_bounces = 10
    sc.cycles.diffuse_bounces = 5
    sc.cycles.sample_clamp_indirect = 6.0
    sc.cycles.caustics_reflective = sc.cycles.caustics_refractive = False
    sc.render.image_settings.file_format = "OPEN_EXR"
    sc.render.image_settings.color_mode = "RGB"
    sc.render.image_settings.color_depth = "16"
    w = bpy.data.worlds.new("World")
    sc.world = w
    w.use_nodes = True
    world("#000000", 0)
    return sc


def world(color: str, strength: float):
    """Light from everywhere: the last bit of evening that fills the shadows. Belongs to the room."""
    bg = bpy.context.scene.world.node_tree.nodes["Background"]
    bg.inputs["Color"].default_value = srgb(color)
    bg.inputs["Strength"].default_value = strength
    ROOM[:] = [r for r in ROOM if r[0] != "world"]
    ROOM.append(("world", bg, strength))


# ---- materials ------------------------------------------------------------------------------------


def _mat(name):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    return m, m.node_tree, m.node_tree.nodes["Principled BSDF"]


def glows(m, node_input, strength, owner=None):
    (ROOM if owner is None else owner).append(("input", node_input, strength))
    return m


def plain(name, color, rough=0.5, metal=0.0, coat=0.0, sheen=0.0, sss=0.0, bump=0.0, bump_scale=200.0, spec=0.5):
    m, nt, b = _mat(name)
    b.inputs["Base Color"].default_value = srgb(color)
    b.inputs["Roughness"].default_value = rough
    b.inputs["Metallic"].default_value = metal
    b.inputs["Coat Weight"].default_value = coat
    b.inputs["Coat Roughness"].default_value = 0.1
    b.inputs["Sheen Weight"].default_value = sheen
    b.inputs["Specular IOR Level"].default_value = spec
    if sss:
        b.inputs["Subsurface Weight"].default_value = sss
        b.inputs["Subsurface Radius"].default_value = (0.02, 0.012, 0.006)
    if bump:
        n = nt.nodes.new("ShaderNodeTexNoise")
        n.inputs["Scale"].default_value = bump_scale
        n.inputs["Detail"].default_value = 4
        co = nt.nodes.new("ShaderNodeTexCoord")
        bu = nt.nodes.new("ShaderNodeBump")
        bu.inputs["Strength"].default_value = bump
        bu.inputs["Distance"].default_value = 0.004
        nt.links.new(co.outputs["Object"], n.inputs["Vector"])
        nt.links.new(n.outputs["Fac"], bu.inputs["Height"])
        nt.links.new(bu.outputs["Normal"], b.inputs["Normal"])
    return m


def cloth(name, color, weave=0.35):
    """Upholstery: soft, with a nap that catches the light at its edges, mottled a little."""
    m, nt, b = _mat(name)
    co = nt.nodes.new("ShaderNodeTexCoord")
    n = nt.nodes.new("ShaderNodeTexNoise")
    n.inputs["Scale"].default_value = 9
    n.inputs["Detail"].default_value = 6
    r = nt.nodes.new("ShaderNodeValToRGB")
    c = srgb(color)
    r.color_ramp.elements[0].color = (*[v * 0.72 for v in c[:3]], 1)
    r.color_ramp.elements[1].color = (*[min(1, v * 1.18) for v in c[:3]], 1)
    r.color_ramp.elements[0].position, r.color_ramp.elements[1].position = 0.3, 0.7
    nt.links.new(co.outputs["Object"], n.inputs["Vector"])
    nt.links.new(n.outputs["Fac"], r.inputs["Fac"])
    nt.links.new(r.outputs["Color"], b.inputs["Base Color"])
    b.inputs["Roughness"].default_value = 0.92
    b.inputs["Sheen Weight"].default_value = 0.6
    b.inputs["Sheen Roughness"].default_value = 0.4
    b.inputs["Specular IOR Level"].default_value = 0.2
    fine = nt.nodes.new("ShaderNodeTexNoise")
    fine.inputs["Scale"].default_value = 260
    bu = nt.nodes.new("ShaderNodeBump")
    bu.inputs["Strength"].default_value = weave
    bu.inputs["Distance"].default_value = 0.003
    nt.links.new(co.outputs["Object"], fine.inputs["Vector"])
    nt.links.new(fine.outputs["Fac"], bu.inputs["Height"])
    nt.links.new(bu.outputs["Normal"], b.inputs["Normal"])
    return m


def pbr(name, folder, size=1.0, tint=None, mix=1.0, rough=None, turn=0.0, bump=1.0, gain=1.0, coat=0.0):
    """A Poly Haven material laid on from every side (`size` metres a tile), its colour pulled towards `tint`."""
    m, nt, b = _mat(name)
    co = nt.nodes.new("ShaderNodeTexCoord")
    mp = nt.nodes.new("ShaderNodeMapping")
    mp.inputs["Scale"].default_value = (1 / size,) * 3
    mp.inputs["Rotation"].default_value = (0, 0, math.radians(turn))
    geo = nt.nodes.new("ShaderNodeNewGeometry")
    nt.links.new(geo.outputs["Position"], mp.inputs["Vector"])

    def image(kind, colour):
        files = sorted((TEX / folder).glob(f"*_{kind}_1k.jpg"))
        if not files:
            return None
        t = nt.nodes.new("ShaderNodeTexImage")
        t.image = bpy.data.images.load(str(files[0]), check_existing=True)
        t.image.colorspace_settings.name = "sRGB" if colour else "Non-Color"
        t.projection, t.projection_blend = "BOX", 0.25
        nt.links.new(mp.outputs["Vector"], t.inputs["Vector"])
        return t

    col = image("Diffuse", True)
    out = col.outputs["Color"] if col else None
    if out and tint:
        bw = nt.nodes.new("ShaderNodeRGBToBW")
        nt.links.new(out, bw.inputs["Color"])
        mul = nt.nodes.new("ShaderNodeMix")
        mul.data_type, mul.blend_type = "RGBA", "MULTIPLY"
        mul.inputs["Factor"].default_value = 1
        sc_ = nt.nodes.new("ShaderNodeMath")
        sc_.operation = "MULTIPLY"
        sc_.inputs[1].default_value = 2.2
        nt.links.new(bw.outputs["Val"], sc_.inputs[0])
        nt.links.new(sc_.outputs[0], mul.inputs["A"])
        mul.inputs["B"].default_value = srgb(tint)
        blend = nt.nodes.new("ShaderNodeMix")
        blend.data_type = "RGBA"
        blend.inputs["Factor"].default_value = mix
        nt.links.new(out, blend.inputs["A"])
        nt.links.new(mul.outputs["Result"], blend.inputs["B"])
        out = blend.outputs["Result"]
    if out and gain != 1:
        g = nt.nodes.new("ShaderNodeMix")
        g.data_type, g.blend_type = "RGBA", "MULTIPLY"
        g.inputs["Factor"].default_value = 1
        g.inputs["B"].default_value = (gain, gain, gain, 1)
        nt.links.new(out, g.inputs["A"])
        out = g.outputs["Result"]
    if out:
        nt.links.new(out, b.inputs["Base Color"])
    elif tint:
        b.inputs["Base Color"].default_value = srgb(tint)
    ro = image("Rough", False)
    if rough is not None:
        b.inputs["Roughness"].default_value = rough
    elif ro:
        nt.links.new(ro.outputs["Color"], b.inputs["Roughness"])
    di = image("Displacement", False)
    if di and bump:
        bu = nt.nodes.new("ShaderNodeBump")
        bu.inputs["Strength"].default_value = 0.5 * bump
        bu.inputs["Distance"].default_value = 0.01
        nt.links.new(di.outputs["Color"], bu.inputs["Height"])
        nt.links.new(bu.outputs["Normal"], b.inputs["Normal"])
    b.inputs["Coat Weight"].default_value = coat
    b.inputs["Coat Roughness"].default_value = 0.15
    return m


def wood(name, dark, light, scale=1.0, rough=0.4, along="x", coat=0.2):
    m, nt, b = _mat(name)
    co = nt.nodes.new("ShaderNodeTexCoord")
    mp = nt.nodes.new("ShaderNodeMapping")
    k = {"x": (0.7, 8, 8), "y": (8, 0.7, 8), "z": (8, 8, 0.7)}[along]
    mp.inputs["Scale"].default_value = tuple(v * scale for v in k)
    n = nt.nodes.new("ShaderNodeTexNoise")
    n.inputs["Scale"].default_value = 2.4
    n.inputs["Detail"].default_value = 10
    n.inputs["Distortion"].default_value = 0.8
    r = nt.nodes.new("ShaderNodeValToRGB")
    r.color_ramp.elements[0].position, r.color_ramp.elements[1].position = 0.33, 0.70
    r.color_ramp.elements[0].color, r.color_ramp.elements[1].color = srgb(dark), srgb(light)
    nt.links.new(co.outputs["Object"], mp.inputs["Vector"])
    nt.links.new(mp.outputs["Vector"], n.inputs["Vector"])
    nt.links.new(n.outputs["Fac"], r.inputs["Fac"])
    nt.links.new(r.outputs["Color"], b.inputs["Base Color"])
    bu = nt.nodes.new("ShaderNodeBump")
    bu.inputs["Strength"].default_value = 0.15
    bu.inputs["Distance"].default_value = 0.002
    nt.links.new(n.outputs["Fac"], bu.inputs["Height"])
    nt.links.new(bu.outputs["Normal"], b.inputs["Normal"])
    b.inputs["Roughness"].default_value = rough
    b.inputs["Coat Weight"].default_value = coat
    b.inputs["Coat Roughness"].default_value = 0.2
    return m


def light_mat(name, color, strength, owner=None):
    """Something that shines by itself."""
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    nt.nodes.clear()
    e = nt.nodes.new("ShaderNodeEmission")
    e.inputs["Color"].default_value = srgb(color)
    e.inputs["Strength"].default_value = strength
    o = nt.nodes.new("ShaderNodeOutputMaterial")
    nt.links.new(e.outputs[0], o.inputs["Surface"])
    return glows(m, e.inputs["Strength"], strength, owner)


def picture_mat(name, png, strength=0.0, rough=0.5, owner=None, base=1.0):
    """A picture: printed (strength 0) or lit from behind."""
    m, nt, b = _mat(name)
    t = nt.nodes.new("ShaderNodeTexImage")
    t.image = bpy.data.images.load(str(png), check_existing=True)
    t.extension = "EXTEND"
    uv = nt.nodes.new("ShaderNodeUVMap")
    nt.links.new(uv.outputs["UV"], t.inputs["Vector"])
    if base:
        nt.links.new(t.outputs["Color"], b.inputs["Base Color"])
    else:
        b.inputs["Base Color"].default_value = (0, 0, 0, 1)
    b.inputs["Roughness"].default_value = rough
    if strength:
        nt.links.new(t.outputs["Color"], b.inputs["Emission Color"])
        b.inputs["Emission Strength"].default_value = strength
        glows(m, b.inputs["Emission Strength"], strength, owner)
    return m


def shade_mat(name, color, glow=0.25):
    """A lampshade: cloth the bulb shines through."""
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    nt.nodes.clear()
    t = nt.nodes.new("ShaderNodeBsdfTranslucent")
    d = nt.nodes.new("ShaderNodeBsdfDiffuse")
    for n in (t, d):
        n.inputs["Color"].default_value = srgb(color)
    mix = nt.nodes.new("ShaderNodeMixShader")
    mix.inputs[0].default_value = 0.35
    nt.links.new(t.outputs[0], mix.inputs[1])
    nt.links.new(d.outputs[0], mix.inputs[2])
    e = nt.nodes.new("ShaderNodeEmission")
    e.inputs["Color"].default_value = srgb(color)
    e.inputs["Strength"].default_value = glow
    ad = nt.nodes.new("ShaderNodeAddShader")
    nt.links.new(mix.outputs[0], ad.inputs[0])
    nt.links.new(e.outputs[0], ad.inputs[1])
    o = nt.nodes.new("ShaderNodeOutputMaterial")
    nt.links.new(ad.outputs[0], o.inputs["Surface"])
    return glows(m, e.inputs["Strength"], glow)


def glass(name, color="#FFFFFF", rough=0.03):
    """Thin glass: what's behind it shows through unbent, and its edges shine."""
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    nt.nodes.clear()
    N, L = nt.nodes.new, nt.links.new
    t, g, f, mix, o = N("ShaderNodeBsdfTransparent"), N("ShaderNodeBsdfGlossy"), N("ShaderNodeLayerWeight"), N("ShaderNodeMixShader"), N("ShaderNodeOutputMaterial")
    k = N("ShaderNodeMath")
    k.operation = "MULTIPLY"
    k.inputs[1].default_value = 0.55
    t.inputs["Color"].default_value = g.inputs["Color"].default_value = srgb(color)
    g.inputs["Roughness"].default_value = rough
    f.inputs["Blend"].default_value = 0.15
    L(f.outputs["Facing"], k.inputs[0])
    L(k.outputs[0], mix.inputs[0])
    L(t.outputs[0], mix.inputs[1])
    L(g.outputs[0], mix.inputs[2])
    L(mix.outputs[0], o.inputs["Surface"])
    return m


# ---- lights ---------------------------------------------------------------------------------------


def _light(kind, loc, energy, color, owner=None):
    d = bpy.data.lights.new(kind, kind)
    d.energy, d.color = energy, srgb(color)[:3]
    ob = bpy.data.objects.new(kind, d)
    bpy.context.scene.collection.objects.link(ob)
    ob.location = loc
    (ROOM if owner is None else owner).append(("light", d, energy))
    return ob


def bulb(loc, energy, color="#FFB060", r=0.04):
    ob = _light("POINT", loc, energy, color)
    ob.data.shadow_soft_size = r
    return ob


def panel(loc, target, energy, size, color, size_y=None, owner=None):
    ob = _light("AREA", loc, energy, color, owner)
    ob.data.size = size
    if size_y:
        ob.data.shape, ob.data.size_y = "RECTANGLE", size_y
    ob.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
    ob.visible_camera = False
    return ob


def spot(loc, target, energy, color, angle=50, blend=0.7, r=0.05):
    ob = _light("SPOT", loc, energy, color)
    ob.data.spot_size, ob.data.spot_blend, ob.data.shadow_soft_size = math.radians(angle), blend, r
    ob.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
    return ob


def sun(direction, energy, color, soft=1.0):
    ob = _light("SUN", (0, 0, 5), energy, color)
    ob.data.angle = math.radians(soft)
    ob.rotation_euler = Vector(direction).to_track_quat("-Z", "Y").to_euler()
    return ob


# ---- shapes ---------------------------------------------------------------------------------------


def add(ob, mat=None, smooth=True):
    if ob.name not in bpy.context.scene.collection.objects:
        bpy.context.scene.collection.objects.link(ob)
    if mat:
        ob.data.materials.clear()
        ob.data.materials.append(mat)
    if smooth and ob.type == "MESH":
        for p in ob.data.polygons:
            p.use_smooth = True
    return ob


def mesh(name, verts, faces, mat=None, smooth=True, uvs=None):
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(v) for v in verts], [], faces)
    if uvs:
        lay = me.uv_layers.new(name="uv")
        for poly in me.polygons:
            for li in poly.loop_indices:
                lay.data[li].uv = uvs[me.loops[li].vertex_index]
    me.update()
    return add(bpy.data.objects.new(name, me), mat, smooth)


def box(size, loc, mat, bevel=0.01, rot=(0, 0, 0), seg=3):
    """size: whole width, depth, height; loc: the middle of its underside."""
    w, d, h = (v / 2 for v in size)
    v = [(x * w, y * d, z * h) for z in (-1, 1) for y in (-1, 1) for x in (-1, 1)]
    f = [(0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)]
    ob = mesh("box", v, f, mat, smooth=bevel > 0)
    ob.location = Vector(loc) + Vector((0, 0, h))
    ob.rotation_euler = rot
    if bevel > 0:
        b = ob.modifiers.new("bevel", "BEVEL")
        b.width, b.segments = min(bevel, w * 0.98, d * 0.98, h * 0.98), seg
        b.limit_method = "NONE"
        ob.modifiers.new("wn", "WEIGHTED_NORMAL")
    return ob


def quad(p0, p1, p2, p3, mat):
    """Corners: lower left, lower right, upper right, upper left, as seen; a picture fits it exactly."""
    return mesh("quad", [p0, p1, p2, p3], [(0, 1, 2, 3)], mat, False, [(0, 0), (1, 0), (1, 1), (0, 1)])


def wall_picture(x, z, w, h, y, mat):
    return quad((x - w / 2, y, z - h / 2), (x + w / 2, y, z - h / 2), (x + w / 2, y, z + h / 2), (x - w / 2, y, z + h / 2), mat)


def cushion(size, loc, mat, rot=(0, 0, 0), plump=0.55, n=40, seed=0):
    """A stuffed pillow: a box swollen in the middle, its edges drawn in. loc: its middle."""
    rnd = random.Random(seed)
    w, d, h = (v / 2 for v in size)
    ph = [rnd.uniform(0, 6.28) for _ in range(4)]
    verts, faces = [], []
    for side in (1, -1):
        for j in range(n + 1):
            for i in range(n + 1):
                u, v = i / n * 2 - 1, j / n * 2 - 1
                e = max(0.0, 1 - abs(u) ** 3.2) ** 0.5 * max(0.0, 1 - abs(v) ** 3.2) ** 0.5
                pull = 1 - 0.07 * (1 - abs(u)) * abs(v) ** 6
                pull2 = 1 - 0.07 * (1 - abs(v)) * abs(u) ** 6
                dent = 0.04 * math.sin(3.1 * u + ph[0]) * math.sin(2.7 * v + ph[1])
                verts.append((u * w * pull2, side * d * (e ** plump) * (1 + dent), v * h * pull))
    m = (n + 1) * (n + 1)
    for s in range(2):
        for j in range(n):
            for i in range(n):
                a = s * m + j * (n + 1) + i
                q = (a, a + 1, a + n + 2, a + n + 1)
                faces.append(q if s else tuple(reversed(q)))
    ob = mesh("cushion", verts, faces, mat)
    ob.location, ob.rotation_euler = loc, rot
    return ob


def lathe(profile, loc, mat, k=64, mats=None, pick=None, rot=(0, 0, 0)):
    """Turned round z: profile = [(radius, z)]. mats + pick(sector) give stripes."""
    verts, faces, idx = [], [], []
    for r, z in profile:
        for i in range(k):
            t = 2 * math.pi * i / k
            verts.append((max(r, 0.0001) * math.cos(t), max(r, 0.0001) * math.sin(t), z))
    for p in range(len(profile) - 1):
        for i in range(k):
            j = (i + 1) % k
            faces.append((p * k + i, p * k + j, (p + 1) * k + j, (p + 1) * k + i))
            idx.append(pick(i) if pick else 0)
    ob = mesh("turned", verts, faces, mat)
    if mats:
        ob.data.materials.clear()
        for m in mats:
            ob.data.materials.append(m)
        for poly, i in zip(ob.data.polygons, idx):
            poly.material_index = i
    ob.location, ob.rotation_euler = loc, rot
    return ob


def rod(p0, p1, r0, mat, r1=None, k=20):
    p0, p1 = Vector(p0), Vector(p1)
    d = p1 - p0
    r1 = r0 if r1 is None else r1
    ob = lathe([(0, 0), (r0, 0), (r1, d.length), (0, d.length)], p0, mat, k)
    ob.rotation_euler = d.to_track_quat("Z", "Y").to_euler()
    return ob


def ball(loc, r, mat, squash=(1, 1, 1), sub=4):
    bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=sub, radius=r, location=loc)
    ob = bpy.context.active_object
    ob.scale = squash
    return add(ob, mat)


def tube(points, r, mat, closed=False, res=4):
    cu = bpy.data.curves.new("tube", "CURVE")
    cu.dimensions, cu.bevel_depth, cu.bevel_resolution = "3D", r, res
    s = cu.splines.new("POLY")
    s.points.add(len(points) - 1)
    for p, q in zip(s.points, points):
        p.co = (*q, 1)
    s.use_cyclic_u = closed
    ob = bpy.data.objects.new("tube", cu)
    bpy.context.scene.collection.objects.link(ob)
    cu.materials.append(mat)
    return ob


def drape(x0, x1, z0, z1, y, mat, folds=9, deep=0.05, seed=0, gather=0.0):
    """A curtain: folds that widen towards the floor. gather pulls it to x0's side at mid height."""
    rnd = random.Random(seed)
    N, M = folds * 14, 28
    ph = [rnd.uniform(-0.5, 0.5) for _ in range(folds + 2)]
    verts, faces = [], []
    for j in range(M + 1):
        v = j / M
        for i in range(N + 1):
            u = i / N
            f = u * folds
            k = int(f)
            a = 2 * math.pi * f + ph[k] * 0.8 * math.sin(math.pi * (f - k))
            dd = deep * (0.75 + 0.35 * (1 - v)) * (1 + 0.2 * ph[k])
            x = x0 + (x1 - x0) * u + 0.35 * dd * math.sin(a * 2)
            if gather:
                g = gather * math.exp(-((v - 0.42) / 0.2) ** 2)
                x = x + (x0 - x) * g * 0.6
            verts.append((x, y + dd * math.sin(a), z0 + (z1 - z0) * v))
    for j in range(M):
        for i in range(N):
            a = j * (N + 1) + i
            faces.append((a, a + 1, a + N + 2, a + N + 1))
    return mesh("drape", verts, faces, mat)


# ---- the room's shell -----------------------------------------------------------------------------


def shell(wall, floor, wide=7.0, deep=6.0, high=2.7, skirting=None, side=None, sunny=False):
    """The wall behind the television, the floor, the side walls and the ceiling (which nobody sees)."""
    x = wide / 2
    quad((-x, 0, 0), (x, 0, 0), (x, 0, high), (-x, 0, high), wall)
    quad((-x, -deep, 0), (x, -deep, 0), (x, 0, 0), (-x, 0, 0), floor)
    s = side or wall
    if skirting:
        box((wide, 0.018, 0.12), (0, -0.009, 0), skirting, 0.004)
    if sunny:  # daylight comes in from the left and above
        return
    quad((-x, -deep, 0), (-x, 0, 0), (-x, 0, high), (-x, -deep, high), s)
    quad((x, 0, 0), (x, -deep, 0), (x, -deep, high), (x, 0, high), s)
    quad((-x, 0, high), (x, 0, high), (x, -deep, high), (-x, -deep, high), plain("ceiling", "#5A544C", 0.9))


def panelling(x0, x1, z0, z1, mat, board=0.14, gap=0.006, y=-0.012, upright=True):
    """Boards along the wall."""
    n = max(1, round(((x1 - x0) if upright else (z1 - z0)) / board))
    for i in range(n):
        if upright:
            w = (x1 - x0) / n
            box((w - gap, 0.024, z1 - z0), (x0 + w * (i + 0.5), y, z0), mat, 0.004, seg=2)
        else:
            h = (z1 - z0) / n
            box((x1 - x0, 0.024, h - gap), ((x0 + x1) / 2, y, z0 + h * i), mat, 0.004, seg=2)


# ---- the television -------------------------------------------------------------------------------


def screen(x, z, w, y, h=None, glow=1.0, color="#DCE8FF"):
    """The lit face of a screen, w wide and 16:9. The app draws the picture over it."""
    h = h or w * 9 / 16
    off = plain("screen_off", "#040506", 0.18)
    nt = off.node_tree
    b = nt.nodes["Principled BSDF"]
    b.inputs["Emission Color"].default_value = srgb(color)
    b.inputs["Emission Strength"].default_value = glow
    SCREEN.append(("input", b.inputs["Emission Strength"], glow))
    ob = wall_picture(x, z, w, h, y, off)
    bpy.context.scene["screen"] = [x, y, z, w, h]
    return ob


def flat_tv(x, z, w, y=-0.06, glow=9.0, rim=0.012, body="#0B0B0D", stand=None, halo=7.0):
    """A thin set; `stand`: the height it stands on (feet), None hangs it."""
    h = w * 9 / 16
    m = plain("tv_body", body, 0.35, coat=0.2)
    box((w + 2 * rim, 0.035, h + 2 * rim), (x, y + 0.019, z - h / 2 - rim), m, 0.006)
    screen(x, z, w, y - 0.0005, glow=glow)
    if stand is not None:
        for s in (-1, 1):
            rod((x + s * w * 0.36, y - 0.10, stand + 0.006), (x + s * w * 0.33, y + 0.02, z - h / 2 - rim), 0.007, m)
            rod((x + s * w * 0.36, y + 0.14, stand + 0.006), (x + s * w * 0.33, y + 0.02, z - h / 2 - rim), 0.007, m)
    # the light the set throws back on the wall
    panel((x, y + 0.04, z), (x, 1, z), halo, w * 0.86, "#DCE8FF", h * 0.86, owner=SCREEN)
    return h


# ---- furniture ------------------------------------------------------------------------------------


def console(x, w, h, d, mat, doors=4, legs=0.16, leg_mat=None, y=-0.04, handle=None):
    """A low sideboard on legs."""
    cy = y - d / 2
    box((w, d, h - legs), (x, cy, legs), mat, 0.008)
    dw = (w - 0.05) / doors
    dark = plain("gap", "#050403", 0.9)
    for i in range(doors):
        dx = x - w / 2 + 0.025 + dw * (i + 0.5)
        box((dw, 0.004, h - legs - 0.05), (dx, cy - d / 2 - 0.0015, legs + 0.025), dark, 0)
        box((dw - 0.010, 0.018, h - legs - 0.06), (dx, cy - d / 2 - 0.008, legs + 0.03), mat, 0.004)
        if handle:
            side = 1 if i % 2 == 0 else -1
            rod((dx + side * (dw / 2 - 0.035), cy - d / 2 - 0.030, legs + (h - legs) * 0.42), (dx + side * (dw / 2 - 0.035), cy - d / 2 - 0.030, legs + (h - legs) * 0.66), 0.005, handle)
    for sx in (-1, 1):
        for sy in (-1, 1):
            rod((x + sx * (w / 2 - 0.10), cy + sy * (d / 2 - 0.06), 0), (x + sx * (w / 2 - 0.13), cy + sy * (d / 2 - 0.08), legs + 0.01), 0.012, leg_mat or mat, 0.02)


def table(x0, x1, y0, y1, top, mat, thick=0.045, bevel=0.012, apron=None):
    box((x1 - x0, y1 - y0, thick), ((x0 + x1) / 2, (y0 + y1) / 2, top - thick), mat, bevel, seg=4)
    if apron:
        box((x1 - x0 - 0.1, y1 - y0 - 0.1, 0.07), ((x0 + x1) / 2, (y0 + y1) / 2, top - thick - 0.07), apron, 0.004)


def floor_lamp(x, y, h, shade, metal, energy=42, color="#FFA850", r=0.20, tall=0.30, tripod=False, shade_glow=0.6):
    if tripod:
        for a in (90, 210, 330):
            q = math.radians(a)
            rod((x + 0.28 * math.cos(q), y + 0.28 * math.sin(q), 0), (x + 0.02 * math.cos(q), y + 0.02 * math.sin(q), h - 0.02), 0.016, metal, 0.012)
    else:
        lathe([(0, 0), (0.15, 0), (0.15, 0.015), (0.02, 0.03), (0.011, 0.06)], (x, y, 0), metal)
        rod((x, y, 0.03), (x, y, h + 0.05), 0.010, metal)
    lathe([(r, 0), (r * 0.78, tall)], (x, y, h), shade_mat("shade", shade, shade_glow), 72)
    for zz, rr in ((0, r), (tall, r * 0.78)):
        lathe([(rr * 1.004, -0.006), (rr * 1.012, 0), (rr * 1.004, 0.006)], (x, y, h + zz), plain("trim", "#3A2A18", 0.7), 72)
    bulb((x, y, h + tall * 0.45), energy, color, 0.035)


def table_lamp(x, y, z, s, foot_mat, shade, energy=14, color="#FFA850", shade_glow=0.6):
    prof = [(0, 0), (0.075, 0), (0.078, 0.012)] + [(0.018 + 0.085 * math.sin(math.pi * (0.1 + 0.85 * i / 16)) ** 0.9, 0.012 + 0.20 * i / 16) for i in range(1, 17)] + [(0.014, 0.23), (0.012, 0.27)]
    lathe([(r * s, h * s) for r, h in prof], (x, y, z), foot_mat)
    lathe([(0.15 * s, 0.25 * s), (0.105 * s, 0.43 * s)], (x, y, z), shade_mat("shade2", shade, shade_glow), 72)
    bulb((x, y, z + 0.33 * s), energy, color, 0.025)


def books(x0, x1, y, z, seed=1, tall=(0.17, 0.25), tones=("#7A2E24", "#27454A", "#B88A3C", "#2E3B57", "#8A8170", "#4B2B3C", "#3D5A3A", "#C9BBA0"), deep=0.14):
    rnd = random.Random(seed)
    mats = [plain(f"book{i}", c, 0.7) for i, c in enumerate(tones)]
    x = x0
    while x < x1 - 0.012:
        w, h = rnd.uniform(0.016, 0.042), rnd.uniform(*tall)
        if x + w > x1:
            break
        if rnd.random() < 0.06:
            x += rnd.uniform(0.03, 0.08)
            continue
        box((w, deep * rnd.uniform(0.85, 1), h), (x + w / 2, y, z), rnd.choice(mats), 0.002, (0, rnd.choice((0, 0, 0, 0, 0.10)), 0), 2)
        x += w + 0.001


def shelf(x0, x1, z, mat, deep=0.2, thick=0.025, y=0.0):
    box((x1 - x0, deep, thick), ((x0 + x1) / 2, y - deep / 2, z - thick), mat, 0.003)


def framed(x, z, w, h, png, frame_mat, y=-0.004, mat_board=0.0, rim=0.018):
    box((w + 2 * rim, 0.022, h + 2 * rim), (x, y - 0.008, z - h / 2 - rim), frame_mat, 0.003)
    if mat_board:
        wall_picture(x, z, w, h, y - 0.0205, plain("board", "#EFE8DA", 0.9))
    wall_picture(x, z, w - 2 * mat_board, h - 2 * mat_board, y - 0.0212, picture_mat("print", png, rough=0.35))


def leaf(length, width, mat, at, heading, rise, droop=0.8, fold=0.25, seed=0):
    """One long leaf, growing from `at`."""
    rnd = random.Random(seed)
    N, M = 14, 4
    verts, faces = [], []
    p, a = Vector((0, 0, 0)), rise
    for i in range(N + 1):
        t = i / N
        w = width * math.sin(math.pi * min(1, t * 0.94 + 0.06) ** 0.8) ** 0.8 * 0.5
        for j in range(-M, M + 1):
            s = j / M
            verts.append((p.x, s * w, p.z + abs(s) * w * fold * 2 + 0.01 * math.sin(9 * t + s * 3 + seed)))
        p = p + Vector((math.cos(a), 0, math.sin(a))) * length / N
        a -= droop / N * (0.4 + 1.3 * t)
    k = 2 * M + 1
    for i in range(N):
        for j in range(k - 1):
            q = i * k + j
            faces.append((q, q + 1, q + k + 1, q + k))
    ob = mesh("leaf", verts, faces, mat)
    ob.location = at
    ob.rotation_euler = (rnd.uniform(-0.15, 0.15), 0, heading)
    return ob


def leaf_mat(name, color="#2F6B36"):
    m, nt, b = _mat(name)
    b.inputs["Base Color"].default_value = srgb(color)
    b.inputs["Roughness"].default_value = 0.38
    b.inputs["Transmission Weight"].default_value = 0.0
    b.inputs["Subsurface Weight"].default_value = 0.15
    b.inputs["Subsurface Radius"].default_value = (0.01, 0.02, 0.004)
    return m


def pendant(x, y, z, r, energy, color="#FFB066", cord=1.5, cap=None):
    """A frosted globe on a cord."""
    ball((x, y, z), r, shade_mat("globe", "#FFD6A0", 0.5), sub=5)
    cap = cap or plain("cap", "#B98A45", 0.3, metal=1.0)
    lathe([(r * 0.42, 0), (r * 0.42, r * 0.30), (r * 0.12, r * 0.42), (0, r * 0.42)], (x, y, z + r * 0.86), cap)
    rod((x, y, z + r), (x, y, z + cord), 0.0035, plain("cord", "#0C0A08", 0.7))
    bulb((x, y, z), energy, color, r * 0.6)


def plant(x, y, z, s, pot, seed=3, n=13, color="#2F6B36", wide=0.13, long=0.55, up=1.15):
    """A pot of long arching leaves."""
    rnd = random.Random(seed)
    lathe([(0, 0), (0.10 * s, 0), (0.135 * s, 0.22 * s), (0.142 * s, 0.24 * s), (0.125 * s, 0.24 * s), (0.12 * s, 0.20 * s), (0, 0.20 * s)], (x, y, z), pot)
    ms = [leaf_mat(f"leaf{i}", c) for i, c in enumerate((color, "#3E7F40", "#255A34"))]
    for i in range(n):
        a = 2 * math.pi * i / n + rnd.uniform(-0.3, 0.3)
        ring = i % 3
        leaf(long * s * rnd.uniform(0.75, 1.15), wide * s * rnd.uniform(0.8, 1.2), ms[i % 3],
             (x + 0.03 * s * math.cos(a), y + 0.03 * s * math.sin(a), z + 0.20 * s), a, up - ring * 0.28 + rnd.uniform(-0.12, 0.12), rnd.uniform(0.9, 1.6), seed=i)


def rug(x0, x1, y0, y1, mat, thick=0.018):
    ob = box((x1 - x0, y1 - y0, thick), ((x0 + x1) / 2, (y0 + y1) / 2, 0), mat, 0.008)
    return ob


# ---- snacks ---------------------------------------------------------------------------------------


_KERNELS: list = []


def _kernel_meshes():
    """Popped corn: lumps run together, creamy, butter in the folds, a bit of brown hull where it burst."""
    m, nt, b = _mat("popcorn")
    geo = nt.nodes.new("ShaderNodeNewGeometry")
    r = nt.nodes.new("ShaderNodeValToRGB")
    e = r.color_ramp.elements
    e[0].position, e[0].color = 0.44, srgb("#D98E1E")
    e[1].position, e[1].color = 0.53, srgb("#FFF4D6")
    mid = e.new(0.485)
    mid.color = srgb("#FFD978")
    nt.links.new(geo.outputs["Pointiness"], r.inputs["Fac"])
    nt.links.new(r.outputs["Color"], b.inputs["Base Color"])
    b.inputs["Roughness"].default_value = 0.7
    b.inputs["Subsurface Weight"].default_value = 0.35
    b.inputs["Subsurface Radius"].default_value = (0.006, 0.004, 0.002)
    hull = plain("hull", "#8A4A12", 0.4, coat=0.3)
    out = []
    for k in range(7):
        rnd = random.Random(40 + k)
        parts = []
        for i in range(rnd.randint(6, 9)):
            d = Vector((rnd.gauss(0, 1), rnd.gauss(0, 1), rnd.gauss(0.2, 0.8))).normalized() * rnd.uniform(0.5, 0.95)
            bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=3, radius=rnd.uniform(0.36, 0.62), location=d * 0.62)
            o = bpy.context.active_object
            o.scale = tuple(rnd.uniform(0.8, 1.2) for _ in range(3))
            parts.append(o)
        bpy.ops.object.select_all(action="DESELECT")
        for o in parts:
            o.select_set(True)
        bpy.context.view_layer.objects.active = parts[0]
        bpy.ops.object.join()
        o = bpy.context.active_object
        rm = o.modifiers.new("remesh", "REMESH")
        rm.mode, rm.voxel_size = "VOXEL", 0.075
        t = bpy.data.textures.new(f"pop{k}", "CLOUDS")
        t.noise_scale = 0.42
        dm = o.modifiers.new("lumps", "DISPLACE")
        dm.texture, dm.strength = t, 0.34
        sm = o.modifiers.new("smooth", "SMOOTH")
        sm.iterations = 2
        dg = bpy.context.evaluated_depsgraph_get()
        me = bpy.data.meshes.new_from_object(o.evaluated_get(dg))
        bpy.data.objects.remove(o)
        me.materials.clear()
        me.materials.append(m)
        me.materials.append(hull)
        away = Vector((rnd.gauss(0, 1), rnd.gauss(0, 1), rnd.gauss(0, 1))).normalized()
        for p in me.polygons:
            p.use_smooth = True
            if k % 2 and p.normal.dot(away) > 0.93:
                p.material_index = 1
        out.append(me)
    return out


def kernel(at, size, rnd):
    if not _KERNELS or not _valid(_KERNELS[0]):
        _KERNELS[:] = _kernel_meshes()
    ob = bpy.data.objects.new("kernel", rnd.choice(_KERNELS))
    bpy.context.scene.collection.objects.link(ob)
    ob.location = at
    ob.rotation_euler = tuple(rnd.uniform(0, 6.28) for _ in range(3))
    s = size * rnd.uniform(0.85, 1.15)
    ob.scale = (s, s, s)
    return ob


def _valid(m):
    try:
        return bool(m.name)
    except ReferenceError:
        return False


def heap(at, r, rise, size, seed=1, under=2):
    """Popcorn heaped in a round mouth of radius r, its middle `rise` above the rim."""
    rnd = random.Random(seed)
    x, y, z = at
    step = size * 1.35
    for layer in range(under + 1):
        ring = 0.0
        while ring <= r - size * 0.45:
            n = max(1, int(2 * math.pi * ring / step))
            for i in range(n):
                a = 2 * math.pi * (i + rnd.random() * 0.6) / n + layer
                q = min(r - size * 0.3, ring + rnd.uniform(-0.3, 0.3) * step)
                top = rise * (1 - (q / r) ** 2)
                kernel((x + q * math.cos(a), y + q * math.sin(a), z + top - layer * size * 0.95 + rnd.uniform(-0.25, 0.3) * size), size, rnd)
            ring += step * 0.85


def popcorn(x, y, z, s=1.0, seed=2, red="#B3201C", white="#F3E7D0", lip=True, spill=3, kernel_size=0.0135):
    """The striped paper bucket, heaped. s = 1: 24 cm tall."""
    H, r0, r1 = 0.185 * s, 0.072 * s, 0.103 * s
    K = 120
    a, b = plain("stripe_r", red, 0.55, coat=0.1), plain("stripe_w", white, 0.6, coat=0.1)
    prof = [(0, 0.003), (r0 * 0.96, 0.003), (r0, 0)] + [(r0 + (r1 - r0) * i / 8, H * i / 8) for i in range(1, 9)]
    prof += [(r1 + 0.0035 * s, H + 0.002 * s), (r1 + 0.002 * s, H + 0.006 * s), (r1 - 0.003 * s, H + 0.003 * s), (r1 - 0.004 * s, H * 0.7)]
    lathe(prof, (x, y, z), None, K, [a, b], lambda i: (i // 6) % 2)
    heap((x, y, z + H), r1 - 0.002 * s, 0.052 * s, kernel_size * s, seed, 2)
    rnd = random.Random(seed + 9)
    for i in range(spill):
        q = rnd.uniform(-2.6, -0.4)
        kernel((x + math.cos(q) * r0 * rnd.uniform(1.5, 2.4), y + math.sin(q) * r0 * rnd.uniform(1.3, 2.0), z + 0.011 * s), kernel_size * s, rnd)


def soda(x, y, z, s=1.0, cup="#B3201C", band="#F3E7D0", straw="#E9DCC4"):
    """A paper cup with a lid and a bent straw."""
    H, r0, r1 = 0.155 * s, 0.032 * s, 0.045 * s
    c, w = plain("cup", cup, 0.5, coat=0.2), plain("cup_band", band, 0.6)
    at = lambda q: r0 + (r1 - r0) * q  # noqa: E731
    lathe([(0, 0.002), (r0, 0)] + [(at(i / 6 * 0.45), H * i / 6 * 0.45) for i in range(7)], (x, y, z), c)
    lathe([(at(0.45) + 0.0002, H * 0.45), (at(0.72) + 0.0002, H * 0.72)], (x, y, z), w)
    lathe([(at(0.72), H * 0.72), (r1, H)], (x, y, z), c)
    lid = plain("lid", "#E8E4DC", 0.25, coat=0.4)
    lathe([(r1 + 0.003 * s, H - 0.004 * s), (r1 + 0.003 * s, H + 0.004 * s), (r1 - 0.003 * s, H + 0.010 * s), (r1 - 0.008 * s, H + 0.005 * s), (0, H + 0.005 * s)], (x, y, z), lid)
    st = plain("straw", straw, 0.4)
    top = Vector((x + 0.004 * s, y, z + H + 0.075 * s))
    tube([(x, y, z + H), top, top + Vector((0.030 * s, 0.004, 0.018 * s))], 0.0032 * s, st)


def mug(x, y, z, s, mat, drink="#2A130A", marsh=0, turn=0.0):
    lathe([(0, 0.004 * s), (0.036 * s, 0), (0.040 * s, 0.006 * s), (0.041 * s, 0.088 * s), (0.0395 * s, 0.091 * s), (0.037 * s, 0.088 * s), (0.036 * s, 0.07 * s)], (x, y, z), mat)
    lathe([(0.0365 * s, 0.078 * s), (0, 0.078 * s)], (x, y, z), plain("drink", drink, 0.15))
    pts = [(x + math.cos(turn) * (0.040 + 0.026 * math.sin(math.pi * i / 10)) * s, y + math.sin(turn) * (0.040 + 0.026 * math.sin(math.pi * i / 10)) * s, z + (0.020 + 0.052 * i / 10) * s) for i in range(11)]
    tube(pts, 0.0055 * s, mat)
    rnd = random.Random(5)
    wh = plain("marshmallow", "#FFF6EC", 0.8, sss=0.4)
    for i in range(marsh):
        a, q = 6.28 * i / marsh, 0.019 * s if i else 0
        box((0.017 * s, 0.017 * s, 0.015 * s), (x + q * math.cos(a), y + q * math.sin(a), z + 0.075 * s), wh, 0.005 * s, (rnd.uniform(-0.3, 0.3), rnd.uniform(-0.3, 0.3), rnd.uniform(0, 3)))


def remote(x, y, z, turn=0.3, s=1.0):
    ob = box((0.045 * s, 0.17 * s, 0.018 * s), (x, y, z), plain("remote", "#141416", 0.4, coat=0.2), 0.007 * s, (0, 0, turn))
    c, si = math.cos(turn), math.sin(turn)
    key = plain("keys", "#B9B4AA", 0.5)
    red = plain("power", "#D8301E", 0.4)
    for j in range(6):
        for i in range(3):
            dx, dy = (i - 1) * 0.011 * s, (0.066 - j * 0.021) * s
            if j == 0 and i:
                continue
            p = (x + dx * c - dy * si, y + dx * si + dy * c, z + 0.017 * s)
            lathe([(0.0036 * s, 0), (0.0036 * s, 0.002 * s), (0, 0.0022 * s)], p, red if j == 0 else key, 16)
    return ob


# ---- camera ---------------------------------------------------------------------------------------

W, H = 400, 240


def camera(loc, look, lens, shift=(0, 0), focus=None, fstop=8.0):
    bpy.context.scene.render.resolution_x, bpy.context.scene.render.resolution_y = W, H
    cam = bpy.data.cameras.new("cam")
    cam.lens, cam.sensor_width = lens, 36
    cam.shift_x, cam.shift_y = shift
    cam.clip_start, cam.clip_end = 0.02, 500
    ob = bpy.data.objects.new("cam", cam)
    bpy.context.scene.collection.objects.link(ob)
    ob.location = loc
    ob.rotation_euler = (Vector(look) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
    if focus is not None:
        cam.dof.use_dof = True
        cam.dof.focus_distance = focus
        cam.dof.aperture_fstop = fstop
    bpy.context.scene.camera = ob
    return ob


def face_on(center, width, px, at, lens=50, fstop=None):
    """A camera straight before a screen `width` metres wide, so it is `px` pixels wide on the 400 x 240 picture with
    its middle at `at`. The picture plane stays parallel: the screen is an exact upright rectangle."""
    x, y, z = center
    dist = width * W / px * lens / 36
    sx, sy = -(at[0] - W / 2) / W, (at[1] - H / 2) / W
    return camera((x, y - dist, z), (x, y, z), lens, (sx, sy), dist if fstop else None, fstop or 8)


def screen_rect():
    """Where the screen is on the picture: x, y, w, h in the top screen's pixels."""
    from bpy_extras.object_utils import world_to_camera_view

    sc = bpy.context.scene
    bpy.context.view_layer.update()
    x, y, z, w, h = sc["screen"]
    a = world_to_camera_view(sc, sc.camera, Vector((x - w / 2, y, z + h / 2)))
    b = world_to_camera_view(sc, sc.camera, Vector((x + w / 2, y, z - h / 2)))
    return [a.x * W, (1 - a.y) * H, (b.x - a.x) * W, (a.y - b.y) * H]


def render(path, owner, scale, samples, size=(W, H)):
    """One picture with only `owner`'s lights on."""
    for group in (ROOM, SCREEN):
        for kind, what, strength in group:
            v = strength if group is owner else 0.0
            if kind == "light":
                what.energy = v
            elif kind == "world":
                what.inputs["Strength"].default_value = v
            else:
                what.default_value = v
    sc = bpy.context.scene
    sc.cycles.samples = samples
    sc.render.resolution_x, sc.render.resolution_y = round(size[0] * scale), round(size[1] * scale)
    sc.render.resolution_percentage = 100
    sc.render.filepath = str(path)
    bpy.ops.render.render(write_still=True)


__all__ = [n for n in dir() if not n.startswith("__")]
_ = Matrix  # (kept for the rooms that turn whole groups)
