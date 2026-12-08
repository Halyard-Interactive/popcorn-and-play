"""The eleven rooms. Each is a function that builds the place; `view` is "title" (from your seat, the table and what's on
it before you) or "set" (straight before the screen). Parts come from rooms_kit.py. All of it is our own."""
from __future__ import annotations

import math
import random

import bpy

from rooms_kit import *  # noqa: F403

# ---- things on the table ------------------------------------------------------------------------------


def along(p, t):
    """A smooth path through points, t from 0 to 1."""
    f = t * (len(p) - 1)
    i = min(len(p) - 2, int(f))
    u = f - i
    a, b, c, d = p[max(0, i - 1)], p[i], p[i + 1], p[min(len(p) - 1, i + 2)]
    return tuple(0.5 * (2 * b[k] + (c[k] - a[k]) * u + (2 * a[k] - 5 * b[k] + 4 * c[k] - d[k]) * u * u + (3 * b[k] - a[k] - 3 * c[k] + d[k]) * u ** 3) for k in range(3))


def can(x, y, z, color, band, s=1.0):
    metal, c = plain("alu", "#D4D6DA", 0.22, metal=1.0), plain("can", color, 0.28, metal=0.35, coat=0.4)
    b = plain("canband", band, 0.35, coat=0.3)
    r, h = 0.033 * s, 0.122 * s
    lathe([(0, 0.004), (0.024 * s, 0), (r, 0.010 * s)], (x, y, z), metal)
    lathe([(r, 0.010 * s), (r, 0.040 * s)], (x, y, z), c)
    lathe([(r, 0.040 * s), (r, 0.070 * s)], (x, y, z), b)
    lathe([(r, 0.070 * s), (r, h - 0.012 * s)], (x, y, z), c)
    lathe([(r, h - 0.012 * s), (0.028 * s, h), (0.027 * s, h + 0.002 * s), (0.025 * s, h - 0.004 * s), (0, h - 0.004 * s)], (x, y, z), metal)


def noodle_box(x, y, z, s):
    """A folded takeaway carton, noodles over the edge, chopsticks."""
    w = plain("carton", "#F4EEE2", 0.6)
    b0, b1, h = 0.046 * s, 0.066 * s, 0.125 * s
    v = [(-b0, -b0, 0), (b0, -b0, 0), (b0, b0, 0), (-b0, b0, 0), (-b1, -b1, h), (b1, -b1, h), (b1, b1, h), (-b1, b1, h)]
    ob = mesh("carton", v, [(3, 2, 1, 0), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)], w, False)
    ob.location, ob.rotation_euler = (x, y, z), (0, 0, 0.5)
    ob.modifiers.new("s", "SOLIDIFY").thickness = 0.0015
    red = plain("stripe", "#C8281E", 0.5)
    for a in (0.5, 0.5 - math.pi / 2):
        n = (math.sin(a), -math.cos(a))
        for q, hh in ((0.026, 0.030), (0.019, 0.052), (0.012, 0.074)):
            r = b0 + (b1 - b0) * hh * s / h + 0.0025
            m = box((q * 2 * s, 0.001, 0.012 * s), (x + n[0] * r, y + n[1] * r, z + hh * s), red, 0)
            m.rotation_euler = (-math.atan((b1 - b0) / h), 0, a)
    rnd = random.Random(3)
    nm = plain("noodle", "#EFC060", 0.35, coat=0.4, sss=0.2)
    for _ in range(34):
        a0 = rnd.uniform(0, 6.28)
        pts = []
        for k in range(9):
            t = k / 8
            q, r = a0 + t * rnd.uniform(2.5, 4.5), b1 * rnd.uniform(0.25, 0.95)
            pts.append((x + r * math.cos(q), y + r * math.sin(q), z + h - 0.006 + 0.026 * s * math.sin(math.pi * t) * rnd.uniform(0.6, 1.2)))
        tube([along(pts, k / 40) for k in range(41)], 0.0030 * s, nm)
    gr = plain("onion", "#5CA83C", 0.5)
    for _ in range(12):
        q, r = rnd.uniform(0, 6.28), b1 * 0.8 * math.sqrt(rnd.random())
        lathe([(0.004, 0), (0.005, 0.003), (0.004, 0.006)], (x + r * math.cos(q), y + r * math.sin(q), z + h + 0.018), gr, 14, rot=(rnd.uniform(-1, 1), rnd.uniform(-1, 1), 0))
    st = wood("stick", "#8A3A1E", "#C0582C", 3, 0.4)
    for d in (0, 0.018):
        rod((x - 0.01 + d, y, z + h - 0.02), (x + 0.095 + d, y - 0.03, z + h + 0.14), 0.0026 * s, st, 0.0042 * s)


def cookies(x, y, z):
    dough = plain("dough", "#C8843E", 0.8, bump=0.6, bump_scale=160)
    chip = plain("chip", "#2E140A", 0.4)
    rnd = random.Random(6)
    for i, (dx, dy, lift, tilt) in enumerate(((-0.030, 0.012, 0, 0), (0.034, 0.016, 0, 0), (0.002, -0.034, 0, 0), (0.0, 0.004, 0.017, 0.10), (-0.028, -0.02, 0.030, -0.15))):
        lathe([(0, 0), (0.031, 0.001), (0.037, 0.007), (0.034, 0.013), (0, 0.017)], (x + dx, y + dy, z + lift), dough, 40, rot=(tilt, tilt * 0.5, i))
        for _ in range(8):
            q, r = rnd.uniform(0, 6.28), 0.028 * math.sqrt(rnd.random())
            ball((x + dx + r * math.cos(q), y + dy + r * math.sin(q), z + lift + 0.0155 - r * 0.08), 0.0042, chip, (1, 1, 0.8), 2)


def milkshake(x, y, z, s):
    gl = glass("shakeglass")
    prof = [(0.034, 0), (0.036, 0.006), (0.012, 0.018), (0.012, 0.028), (0.026, 0.046), (0.040, 0.15), (0.043, 0.165)]
    lathe([(r * s, h * s) for r, h in prof] + [((r - 0.002) * s, h * s) for r, h in reversed(prof[4:])], (x, y, z), gl, 60)
    lathe([(0, 0.040 * s), (0.022 * s, 0.047 * s), (0.0375 * s, 0.15 * s), (0.0395 * s, 0.160 * s), (0, 0.160 * s)], (x, y, z), plain("shake", "#F59AB0", 0.4, sss=0.4), 60)
    cream = plain("cream", "#FFF8EE", 0.5, sss=0.5)
    pts = []
    for k in range(140):
        t = k / 139
        q, r = t * 6.28 * 3.6, 0.028 * (1 - t) ** 0.8 * s
        pts.append((x + r * math.cos(q), y + r * math.sin(q), z + (0.163 + 0.055 * t) * s))
    cu = tube(pts, 0.012 * s, cream, res=6)
    for i, p in enumerate(cu.data.splines[0].points):
        p.radius = 1.0 - 0.65 * i / 139
    ball((x + 0.002, y, z + 0.229 * s), 0.0125 * s, plain("cherry", "#C80A1E", 0.12, coat=1.0), sub=4)
    tube([(x, y, z + 0.238 * s), (x + 0.010 * s, y, z + 0.258 * s), (x + 0.024 * s, y, z + 0.268 * s)], 0.0012 * s, plain("stem", "#5A3A1E", 0.6))
    rod((x - 0.020 * s, y - 0.006, z + 0.10 * s), (x - 0.044 * s, y - 0.012, z + 0.27 * s), 0.0042 * s, plain("straw", "#E8573A", 0.4))


def burger_basket(x, y, z, s):
    """A red plastic basket, paper in it, a burger and fries."""
    ob = lathe([(0.070 * s, 0), (0.095 * s, 0.045 * s), (0.099 * s, 0.047 * s), (0.092 * s, 0.045 * s), (0.068 * s, 0.004 * s), (0, 0.004 * s)], (x, y, z), plain("basket", "#C8281E", 0.35, coat=0.3), 80)
    ob.scale = (1.35, 0.9, 1)
    pap = lathe([(0.04 * s, 0.006 * s), (0.088 * s, 0.047 * s), (0.104 * s, 0.062 * s)], (x, y, z), plain("paper", "#F6EEDC", 0.8), 80)
    pap.scale = (1.3, 0.86, 1)
    for v in pap.data.vertices:
        if v.co.z > 0.05 * s:
            v.co.z += 0.010 * s * math.sin(11 * math.atan2(v.co.y, v.co.x))
    bx, bz = x - 0.045 * s, z + 0.026 * s
    bun = plain("bun", "#C87A2E", 0.42, coat=0.25, bump=0.15, bump_scale=60)
    lathe([(0, 0), (0.044 * s, 0.001), (0.050 * s, 0.010 * s), (0.048 * s, 0.020 * s), (0, 0.020 * s)], (bx, y, bz), bun)
    lathe([(0, 0), (0.050 * s, 0.001), (0.053 * s, 0.009 * s), (0.050 * s, 0.018 * s), (0, 0.018 * s)], (bx, y, bz + 0.020 * s), plain("patty", "#4A2210", 0.7, bump=1.0, bump_scale=220))
    ch = box((0.090 * s, 0.090 * s, 0.003 * s), (bx, y, bz + 0.038 * s), plain("cheese", "#FFB01E", 0.35, sss=0.3), 0, (0, 0, 0.6))
    for v in ch.data.vertices:
        v.co.z -= 0.010 * s
    lettuce = plain("lettuce", "#6AB03A", 0.5, sss=0.2)
    vs = [(bx, y, bz + 0.046 * s)]
    for k in range(90):
        q = 2 * math.pi * k / 90
        r = (0.055 + 0.004 * math.sin(q * 13)) * s
        vs.append((bx + r * math.cos(q), y + r * math.sin(q), bz + (0.043 + 0.005 * math.sin(q * 17)) * s))
    mesh("lettuce", vs, [(0, 1 + k, 1 + (k + 1) % 90) for k in range(90)], lettuce)
    lathe([(0.047 * s, 0), (0.048 * s, 0.006 * s), (0, 0.006 * s)], (bx, y, bz + 0.046 * s), plain("tomato", "#D8301E", 0.2, coat=0.4))
    dome = [(0.052 * s * math.cos(q) ** 0.7, 0.004 * s + 0.034 * s * math.sin(q)) for q in [math.pi / 2 * k / 12 for k in range(12)]]
    lathe([(0.048 * s, 0)] + dome + [(0, 0.038 * s)], (bx, y, bz + 0.052 * s), bun)
    seed_ = plain("sesame", "#F6E2B0", 0.5)
    rnd = random.Random(2)
    for _ in range(46):
        q, r = rnd.uniform(0, 6.28), 0.042 * math.sqrt(rnd.random()) * s
        zz = 0.004 * s + 0.034 * s * math.sin(math.acos(min(1, (r / (0.052 * s)) ** (1 / 0.7))))
        ball((bx + r * math.cos(q), y + r * math.sin(q), bz + 0.0525 * s + zz), 0.0019 * s, seed_, (1.5, 0.9, 0.6), 2).rotation_euler = (0, 0, rnd.uniform(0, 3))
    fry = [plain(f"fry{i}", c, 0.6, bump=0.3, bump_scale=120) for i, c in enumerate(("#F2BE4A", "#E8A82E", "#FFD470"))]
    for _ in range(40):
        fx, fy = x + rnd.uniform(0.030, 0.100) * s, y + rnd.uniform(-0.05, 0.05) * s
        d = box((0.0078 * s, 0.0078 * s, rnd.uniform(0.055, 0.085) * s), (fx, fy, z + (0.022 + rnd.uniform(0, 0.022)) * s), rnd.choice(fry), 0.0012)
        d.rotation_euler = (rnd.uniform(-0.9, 0.9), rnd.uniform(-0.6, 0.9), rnd.uniform(0, 3))


def die(x, y, z, a, color, faces, turn, pip="#1A1410"):
    """faces: the numbers on top, towards you, and to the right."""
    m, p = plain("die", color, 0.22, coat=0.6, sss=0.1), plain("pip", pip, 0.35)
    ob = box((a, a, a), (x, y, z), m, a * 0.13, (0, 0, turn), 6)
    at = {1: [(0, 0)], 2: [(-1, 1), (1, -1)], 3: [(-1, 1), (0, 0), (1, -1)], 4: [(-1, -1), (-1, 1), (1, -1), (1, 1)],
          5: [(-1, -1), (-1, 1), (0, 0), (1, -1), (1, 1)], 6: [(-1, -1), (-1, 0), (-1, 1), (1, -1), (1, 0), (1, 1)]}  # fmt: skip
    h = a / 2
    for n, (u, v, w) in zip(faces, (((1, 0, 0), (0, 1, 0), (0, 0, 1)), ((1, 0, 0), (0, 0, 1), (0, -1, 0)), ((0, 1, 0), (0, 0, 1), (1, 0, 0)))):
        for i, j in at[n]:
            b = ball((0, 0, 0), a * 0.085, p, tuple(0.18 if w[k] else 1 for k in range(3)), 3)
            b.parent = ob
            b.location = [h * 0.50 * (i * u[k] + j * v[k]) + (h + 0.0002) * w[k] for k in range(3)]


def house(x, y, z, s, color, turn=0.35):
    m = plain("house", color, 0.3, coat=0.4)
    w, d, h, r = s * 0.5, s * 0.5, s * 0.55, s * 0.95
    v = [(-w, -d, 0), (w, -d, 0), (w, d, 0), (-w, d, 0), (-w, -d, h), (w, -d, h), (w, d, h), (-w, d, h), (0, -d, r), (0, d, r)]
    ob = mesh("house", v, [(3, 2, 1, 0), (0, 1, 5, 8, 4), (2, 3, 7, 9, 6), (1, 2, 6, 5), (3, 0, 4, 7), (5, 6, 9, 8), (7, 4, 8, 9)], m)
    ob.location, ob.rotation_euler = (x, y, z), (0, 0, turn)
    b = ob.modifiers.new("b", "BEVEL")
    b.width, b.segments, b.limit_method = s * 0.05, 3, "ANGLE"
    ob.modifiers.new("wn", "WEIGHTED_NORMAL")


def pawn(x, y, z, h, color):
    m = plain("pawn", color, 0.25, coat=0.5)
    lathe([(0, 0), (0.30 * h, 0), (0.31 * h, 0.06 * h), (0.24 * h, 0.12 * h), (0.15 * h, 0.22 * h), (0.10 * h, 0.5 * h), (0.10 * h, 0.60 * h), (0.16 * h, 0.64 * h), (0.10 * h, 0.67 * h)], (x, y, z), m)
    ball((x, y, z + 0.82 * h), 0.185 * h, m)


def tape(x, y, z, turn, label):
    box((0.188, 0.104, 0.025), (x, y, z), plain("tape", "#141418", 0.4), 0.002, (0, 0, turn))
    c, s = math.cos(turn), math.sin(turn)
    box((0.150, 0.001, 0.017), (x + s * 0.0525, y - c * 0.0525, z + 0.004), plain("label", "#F6EEDC", 0.8), 0, (0, 0, turn))
    box((0.150, 0.0012, 0.005), (x + s * 0.0527, y - c * 0.0527, z + 0.016), plain("label2", label, 0.8), 0, (0, 0, turn))


def coconut(x, y, z, s):
    husk = plain("husk", "#5A381E", 0.9, bump=1.4, bump_scale=90)
    prof = [(0.072 * s * math.cos(q), 0.066 * s + 0.070 * s * math.sin(q)) for q in [-1.25 + 1.95 * k / 20 for k in range(21)]]
    lathe([(0, prof[0][1])] + prof, (x, y, z), husk, 60)
    r, t = prof[-1]
    lathe([(r, t), (r - 0.003 * s, t + 0.002 * s), (r - 0.013 * s, t), (r - 0.013 * s, t - 0.01 * s), (0, t - 0.008 * s)], (x, y, z), plain("flesh", "#FFF8EE", 0.5, sss=0.4), 60)
    rod((x + 0.01 * s, y, z + t - 0.02 * s), (x - 0.040 * s, y - 0.01, z + t + 0.100 * s), 0.0042 * s, plain("straw", "#E8573A", 0.4))
    px, pz = x + 0.044 * s, z + t + 0.070 * s  # a paper umbrella
    rod((x + 0.018 * s, y, z + t - 0.02 * s), (px, y, pz + 0.004), 0.0014 * s, plain("pick", "#E8D0A0", 0.7))
    u = lathe([(0, 0.022 * s), (0.030 * s, 0.011 * s), (0.056 * s, 0)], (px, y, pz - 0.018 * s), None, 24, [plain("um1", "#E83A7A", 0.7), plain("um2", "#FFD23A", 0.7)], lambda i: (i // 3) % 2)
    u.rotation_euler = (0.25, 0.45, 0)


def cereal(x, y, z):
    bowl = plain("bowl", "#3E7F8A", 0.2, coat=0.6)
    lathe([(0, 0.004), (0.045, 0), (0.05, 0.010), (0.088, 0.045), (0.112, 0.092), (0.108, 0.093), (0.084, 0.05), (0, 0.03)], (x, y, z), bowl, 96)
    lathe([(0.102, 0.080), (0, 0.082)], (x, y, z), plain("milk", "#FFF8EA", 0.3, sss=0.3))
    rnd = random.Random(4)
    tones = [plain(f"ring{i}", c, 0.7) for i, c in enumerate(("#E0A040", "#D8872E", "#E8573A", "#7FB04A", "#E8B85A"))]
    for _ in range(80):
        q, r = rnd.uniform(0, 6.28), 0.096 * math.sqrt(rnd.random())
        bpy.ops.mesh.primitive_torus_add(major_radius=0.0105, minor_radius=0.0048, major_segments=20, minor_segments=8,
                                         location=(x + r * math.cos(q), y + r * math.sin(q), z + 0.086 + 0.026 * rnd.random() * (1 - r / 0.1)),
                                         rotation=(rnd.uniform(-0.7, 0.7), rnd.uniform(-0.7, 0.7), 0))  # fmt: skip
        add(bpy.context.active_object, rnd.choice(tones))
    rod((x + 0.05, y - 0.02, z + 0.095), (x + 0.135, y - 0.06, z + 0.185), 0.0045, plain("steel", "#D8D4CC", 0.2, metal=1.0), 0.006)


def seat_light(y, right=44, left=26, color="#FFB874", left_color=None, z=0.745):
    """The light by your own seat falls on what's before you."""
    spot((0.95, y - 1.26, z + 1.25), (0.42, y, z + 0.1), right, color, 34, 1.0, 0.12)
    spot((-0.6, y - 1.36, z + 1.25), (-0.46, y, z + 0.08), left, left_color or color, 34, 1.0, 0.12)


def my_table(mat, bevel=0.02):
    """The table before you. Its height goes by the screen's, so it's always the same part of the picture."""
    z = bpy.context.scene["screen"][2] - 0.275
    table(-1.3, 1.3, -3.35, -2.36, z, mat, 0.05, bevel)
    return -2.64, z


# ---- lights -------------------------------------------------------------------------------------------


def string_lights(points, n, color="#FFC070", strength=26, r=0.011, energy=0.35):
    tube([along(points, k / 80) for k in range(81)], r * 0.2, plain("wire", "#1A140E", 0.7))
    m = light_mat("bulbs", color, strength)
    for i in range(n):
        p = along(points, (i + 0.5) / n)
        ball((p[0], p[1] - r * 0.4, p[2] - r * 1.6), r, m, (1, 1, 1.3), 3)
        if i % 2 == 0:
            bulb((p[0], p[1] - r * 3, p[2] - r * 1.6), energy, color, r * 2)


def neon(points, color, r=0.010, strength=20, closed=False, energy=3.0):
    tube(points, r, light_mat("neon", color, strength), closed)
    c = [sum(p[k] for p in points) / len(points) for k in range(3)]
    bulb((c[0], c[1] - 0.12, c[2]), energy, color, 0.12)


def fire(x, y, z, w, h):
    """Flames behind glass."""
    m = bpy.data.materials.new("fire")
    m.use_nodes = True
    nt = m.node_tree
    nt.nodes.clear()
    N, L = nt.nodes.new, nt.links.new
    co, mp, n, sep = N("ShaderNodeUVMap"), N("ShaderNodeMapping"), N("ShaderNodeTexNoise"), N("ShaderNodeSeparateXYZ")
    mp.inputs["Scale"].default_value = (5, 2.0, 1)
    n.inputs["Scale"].default_value, n.inputs["Detail"].default_value, n.inputs["Distortion"].default_value = 1.5, 5, 1.6
    fall, total = N("ShaderNodeMath"), N("ShaderNodeMath")
    fall.operation, total.operation = "MULTIPLY_ADD", "ADD"
    fall.inputs[1].default_value, fall.inputs[2].default_value = -0.62, 0.42
    r = N("ShaderNodeValToRGB")
    e = r.color_ramp.elements
    e[0].position, e[0].color = 0.42, srgb("#2A0803")
    e[1].position, e[1].color = 0.84, srgb("#FFE9A0")
    for p, c in ((0.52, "#C8320A"), (0.64, "#FF8A1E")):
        e.new(p).color = srgb(c)
    em, out = N("ShaderNodeEmission"), N("ShaderNodeOutputMaterial")
    em.inputs["Strength"].default_value = 1.9
    L(co.outputs["UV"], mp.inputs["Vector"])
    L(mp.outputs["Vector"], n.inputs["Vector"])
    L(co.outputs["UV"], sep.inputs[0])
    L(sep.outputs["Y"], fall.inputs[0])
    L(n.outputs["Fac"], total.inputs[0])
    L(fall.outputs[0], total.inputs[1])
    L(total.outputs[0], r.inputs["Fac"])
    L(r.outputs["Color"], em.inputs["Color"])
    L(em.outputs[0], out.inputs["Surface"])
    glows(m, em.inputs["Strength"], 1.9)
    wall_picture(x, z, w, h, y, m)


def lava_lamp(x, y, z):
    metal = plain("lavametal", "#C9B48A", 0.25, metal=1.0)
    lathe([(0, 0), (0.075, 0), (0.045, 0.10), (0.058, 0.16)], (x, y, z), metal)
    lathe([(0.030, 0.46), (0.018, 0.52), (0, 0.525)], (x, y, z), metal)
    lathe([(0.058, 0.16), (0.066, 0.22), (0.058, 0.32), (0.042, 0.42), (0.030, 0.46)], (x, y, z), shade_mat("lavafluid", "#FF4A8A", 1.5), 60)
    blob = light_mat("lava", "#FFB03A", 4)
    for dx, zz, r, q in ((0.004, 0.20, 0.044, 0.8), (-0.012, 0.275, 0.026, 1.3), (0.012, 0.345, 0.020, 1.1), (-0.002, 0.405, 0.014, 1.0)):
        ball((x + dx, y - 0.040, z + zz), r, blob, (1, 0.7, q), 4)
    bulb((x, y - 0.13, z + 0.28), 7, "#FF5A7A", 0.06)


def window_light(direction, energy, color, at, w=1.5, h=1.5, cols=2, rows=3):
    """Sun through a window that's out of sight: its panes fall on the wall."""
    sun(direction, energy, color, 1.4)
    dark = plain("gobo", "#000000", 1)
    x, y, z = at
    big = 9
    for s in (-1, 1):
        box((0.02, big, big), (x, y + s * (big / 2 + w / 2), z - big / 2), dark, 0)
    box((0.02, w + 0.02, big), (x, y, z + h / 2), dark, 0)
    box((0.02, w + 0.02, big), (x, y, z - h / 2 - big), dark, 0)
    for i in range(1, cols):
        box((0.03, 0.05, h), (x, y - w / 2 + w * i / cols, z - h / 2), dark, 0)
    for j in range(1, rows):
        box((0.03, w, 0.04), (x, y, z - h / 2 + h * j / rows), dark, 0)


# ---- the rooms ----------------------------------------------------------------------------------------


def movie_night(view):
    """The living room, late."""
    wall = pbr("wall", "white_plaster_02", 1.6, "#2C5A5C", 1.0, rough=0.85, bump=0.5)
    floor = pbr("floor", "wood_table_001", 1.3, "#6A3F22", 0.6, gain=0.7)
    walnut = wood("walnut", "#341A0D", "#8A5028", 1.1, 0.35)
    brass = plain("brass", "#C9964A", 0.28, metal=1.0)
    shell(wall, floor, 6.4, 6.0, 2.8, plain("skirting", "#1A2E30", 0.5))
    world("#4A6EA8", 0.085)
    slat = wood("slat", "#3A1E0E", "#8A5228", 1.0, 0.45, "z")
    for i in range(32):  # a slatted panel behind the set
        box((0.030, 0.030, 2.1), (-0.806 + i * 0.052, -0.016, 0.62), slat, 0.004, seg=2)
    console(0, 2.5, 0.52, 0.42, walnut, 4, 0.14, brass, handle=brass)
    flat_tv(0, 1.02, 1.22, -0.14, 10.0, stand=0.52)
    box((0.86, 0.085, 0.062), (0, -0.335, 0.52), cloth("soundbar", "#1C1F23", 0.6), 0.02)
    floor_lamp(-1.17, -0.46, 1.10, "#F0CFA0", brass, 22, "#FFAE66", 0.19, 0.27, shade_glow=0.25)
    plant(1.30, -0.60, 0.25, 1.75, plain("pot", "#C9BCA6", 0.7), 5, 30, "#3C8A4A", 0.075, 0.36, 1.35)
    pendant(1.16, -0.62, 1.64, 0.075, 9, "#FFB872")
    books(0.70, 0.95, -0.26, 0.52, 4, (0.13, 0.19))
    ball((-0.72, -0.27, 0.57), 0.05, plain("ball", "#C0582C", 0.25, coat=0.5))
    box((0.20, 0.15, 0.028), (-0.92, -0.26, 0.52), plain("bk1", "#27454A", 0.6), 0.003, (0, 0, 0.1))
    box((0.18, 0.14, 0.024), (-0.92, -0.26, 0.548), plain("bk2", "#B88A3C", 0.6), 0.003, (0, 0, -0.06))
    framed(-1.18, 1.72, 0.30, 0.42, ART / "poster_train.png", walnut)
    framed(0.97, 1.50, 0.22, 0.31, ART / "poster_moon.png", brass)
    if view == "title":
        y, z = my_table(wood("table", "#2C150A", "#7A4522", 1.1, 0.68, coat=0.0))
        popcorn(0.455, y, z, 1.10, 3, spill=6)
        soda(-0.50, y, z, 1.12)
        seat_light(y, 60, 26)


def sunday(view):
    """Sunday morning: sun through the window."""
    wall = pbr("wall", "white_plaster_02", 1.6, "#C9A67C", 1.0, rough=0.9, bump=0.5)
    oak = wood("oak", "#8A6038", "#C89A62", 1.0, 0.5)
    white = plain("white", "#E9E0CF", 0.5, coat=0.1)
    shell(wall, pbr("floor", "plywood", 1.2, "#B08858", 0.5), 6.4, 6.0, 2.8, plain("skirting", "#E6DCC8", 0.6), sunny=True)
    world("#B8CCE8", 0.34)
    window_light((1.0, 0.95, -0.46), 9.0, "#FFD29A", (-2.25, -2.35, 2.12), 1.7, 1.45)
    console(0, 2.4, 0.50, 0.42, oak, 4, 0.14, oak)
    flat_tv(0, 1.0, 1.22, -0.12, 10.0, stand=0.50, halo=3, body="#1B1A18")
    plant(-1.12, -0.30, 0.50, 1.35, plain("pot", "#D8724A", 0.7), 8, 34, "#4C9A4A", 0.055, 0.26, 1.35)
    plant(1.22, -0.50, 0.20, 2.0, white, 4, 34, "#3E8A48", 0.080, 0.34, 1.38)
    books(0.70, 0.96, -0.25, 0.50, 11, (0.13, 0.19), ("#D8724A", "#E9D8B0", "#5C8F8C", "#C9A23C", "#8AA87A"))
    framed(-1.12, 1.62, 0.28, 0.40, ART / "poster_robot.png", oak)
    framed(1.06, 1.62, 0.24, 0.34, ART / "poster_train.png", white)
    lathe([(0, 0), (0.05, 0), (0.075, 0.06), (0.06, 0.13), (0.03, 0.17), (0.036, 0.19)], (-0.76, -0.24, 0.50), plain("vase", "#5C8F8C", 0.25, coat=0.5))
    if view == "title":
        y, z = my_table(wood("table", "#7A5430", "#B98A56", 1.0, 0.7, coat=0.0))
        cereal(0.43, y, z)
        lathe([(0.030, 0.0), (0.033, 0.004), (0.037, 0.125), (0.0355, 0.125), (0.0315, 0.006), (0, 0.006)], (-0.40, y, z), glass("glass"), 64)
        lathe([(0, 0.008), (0.0312, 0.008), (0.0345, 0.098), (0, 0.098)], (-0.40, y, z), plain("juice", "#F59A1E", 0.2, sss=0.3), 64)
        mug(-0.54, y + 0.04, z, 1.25, plain("mug", "#F3E7D0", 0.25, coat=0.5), turn=2.6)
        panel((0.2, -4.4, 2.4), (0.1, -2.6, 0.8), 10, 1.4, "#FFE9CC")


def loft(view):
    """High over the city's lights."""
    concrete = pbr("concrete", "brushed_concrete", 1.5, "#54565E", 0.8)
    steel = plain("steel", "#17181C", 0.4, metal=0.6)
    x = 3.6
    quad((-x, -6, 0), (x, -6, 0), (x, 0.1, 0), (-x, 0.1, 0), pbr("floor", "brushed_concrete", 1.8, "#3A3A44", 1.0, rough=0.22))
    quad((-x, -6, 0), (-x, 0.1, 0), (-x, 0.1, 3), (-x, -6, 3), concrete)
    quad((x, 0.1, 0), (x, -6, 0), (x, -6, 3), (x, 0.1, 3), concrete)
    quad((-x, 0.1, 3), (x, 0.1, 3), (x, -6, 3), (-x, -6, 3), plain("ceiling", "#26262C", 0.9))
    world("#4A4AA0", 0.05)
    wall_picture(0, 1.28, 7.6, 4.43, 3.0, picture_mat("city", ART / "city.png", 1.25, base=0))
    for mx in (-2.1, -1.22, 1.22, 2.1):  # the window's frame
        box((0.05, 0.07, 3), (mx, 0.06, 0), steel, 0.004)
    for mz in (0.0, 1.86, 2.6):
        box((7, 0.07, 0.05), (0, 0.06, mz), steel, 0.004)
    box((2.3, 0.42, 0.26), (0, -0.30, 0.22), plain("low", "#141318", 0.3, coat=0.5), 0.008)
    box((2.1, 0.30, 0.2), (0, -0.28, 0.02), plain("plinth", "#050506", 0.9), 0)
    box((2.2, 0.010, 0.010), (0, -0.47, 0.208), light_mat("strip", "#FF3A9A", 14), 0)
    panel((0, -0.40, 0.2), (0, -0.9, 0), 16, 2.1, "#FF3A9A", 0.06)
    flat_tv(0, 1.02, 1.22, -0.20, 10.0, stand=0.48, halo=0)
    plant(1.34, -0.36, 0.10, 1.9, plain("pot", "#3A3A44", 0.4, coat=0.3), 6, 22, "#3E9A6A", 0.05, 0.48, 1.5)
    ball((-0.82, -0.28, 0.555), 0.078, shade_mat("moonlamp", "#C9A8FF", 1.4), sub=5)  # a round lamp on the sideboard
    bulb((-0.82, -0.28, 0.555), 2.2, "#B890FF", 0.05)
    floor_lamp(-1.30, -0.55, 1.16, "#FFD0B0", steel, 14, "#FFA070", 0.16, 0.22, shade_glow=0.2)
    box((0.22, 0.16, 0.03), (0.86, -0.28, 0.48), plain("bk", "#E8573A", 0.6), 0.003, (0, 0, 0.1))
    ball((0.86, -0.28, 0.545), 0.035, plain("chrome", "#DDDDE4", 0.1, metal=1.0))
    if view == "title":
        y, z = my_table(pbr("marble", "marble_01", 0.8, "#2A2A34", 1.0, rough=0.62), 0.012)
        noodle_box(0.43, y, z, 1.25)
        can(-0.50, y + 0.02, z, "#2FB5AC", "#FFF3D8", 1.15)
        can(-0.405, y - 0.02, z, "#E83A7A", "#FFF3D8", 1.15)
        seat_light(y, 46, 30, "#FFC9A0", "#FF9AC8")


def snowed_in(view):
    """A cabin in the snow, the stove going."""
    log = wood("log", "#5A3216", "#A8692F", 0.9, 0.6, coat=0.05)
    for i in range(15):  # round logs, one on another
        lathe([(0.098, -3.4), (0.102, -1.0), (0.099, 1.2), (0.101, 3.4)], (0, 0.045, 0.095 + i * 0.188), log, 28, rot=(0, math.pi / 2, 0))
    quad((-3.4, 0.03, 0), (3.4, 0.03, 0), (3.4, 0.03, 2.9), (-3.4, 0.03, 2.9), plain("chink", "#B9A588", 0.95))
    quad((-3.4, -6, 0), (3.4, -6, 0), (3.4, 0, 0), (-3.4, 0, 0), pbr("floor", "wood_table_001", 1.1, "#6A4020", 0.5))
    for s in (-1, 1):
        quad((s * 3.4, -6, 0), (s * 3.4, 0, 0), (s * 3.4, 0, 2.9), (s * 3.4, -6, 2.9), log)
    quad((-3.4, 0, 2.9), (3.4, 0, 2.9), (3.4, -6, 2.9), (-3.4, -6, 2.9), log)
    world("#5A78B8", 0.05)
    trim = wood("frame", "#3E2210", "#7A4822", 1.2, 0.5)
    wx, wz, ww, wh = -1.18, 1.36, 0.56, 0.78  # the window, the snow behind it
    wall_picture(wx, wz, ww, wh, -0.075, picture_mat("snow", ART / "snow.png", 0.75, base=0))
    box((ww + 0.14, 0.07, 0.07), (wx, -0.09, wz + wh / 2), trim, 0.006)
    box((ww + 0.18, 0.09, 0.07), (wx, -0.10, wz - wh / 2 - 0.07), trim, 0.006)
    for s in (-1, 1):
        box((0.07, 0.07, wh), (wx + s * (ww / 2 + 0.035), -0.09, wz - wh / 2), trim, 0.006)
    box((0.028, 0.04, wh), (wx, -0.085, wz - wh / 2), trim, 0.004)
    box((ww, 0.04, 0.028), (wx, -0.085, wz), trim, 0.004)
    panel((wx, -0.14, wz), (wx + 0.3, -2.0, 0.6), 7, ww, "#7FA8F0", wh)
    console(0.02, 1.55, 0.50, 0.42, trim, 3, 0.0, None)
    flat_tv(0, 1.02, 1.22, -0.17, 10.0, stand=0.50, halo=5)
    iron = plain("iron", "#1E1E24", 0.5, metal=0.4)  # an iron stove, its window full of fire
    sx, sy = 1.16, -0.52
    box((0.46, 0.40, 0.56), (sx, sy, 0.58), iron, 0.02)
    box((0.52, 0.46, 0.035), (sx, sy, 1.14), iron, 0.01)
    box((0.40, 0.34, 0.58), (sx, sy, 0.0), plain("brick", "#7A4A3A", 0.9, bump=0.8, bump_scale=40), 0.01)
    rod((sx, sy + 0.06, 1.17), (sx, sy + 0.06, 2.9), 0.068, iron)
    for zz in (1.45, 1.95):
        lathe([(0.070, -0.012), (0.076, 0), (0.070, 0.012)], (sx, sy + 0.06, zz), iron)
    box((0.38, 0.02, 0.38), (sx, sy - 0.205, 0.68), iron, 0.012)
    fire(sx, sy - 0.2165, 0.87, 0.29, 0.28)
    panel((sx, sy - 0.25, 0.88), (sx - 0.4, sy - 1.5, 0.5), 42, 0.26, "#FF7A28", 0.24)
    bulb((sx - 0.02, sy - 0.42, 0.86), 5, "#FF8A38", 0.08)
    kettle = plain("kettle", "#B3301E", 0.22, coat=0.6)
    lathe([(0, 0), (0.075, 0), (0.088, 0.03), (0.085, 0.085), (0.05, 0.115), (0.02, 0.12), (0.014, 0.135), (0, 0.14)], (sx - 0.12, sy - 0.04, 1.175), kettle)
    string_lights([(-0.84, -0.16, 1.86), (-0.4, -0.16, 1.74), (0.0, -0.16, 1.70), (0.42, -0.16, 1.74), (0.95, -0.16, 1.88)], 13)
    if view == "set":
        spot((-0.3, -2.3, 2.4), (0, -0.1, 0.9), 70, "#FFB070", 60, 1.0, 0.2)
    if view == "title":
        y, z = my_table(wood("table", "#4A2812", "#96602E", 0.9, 0.6, coat=0.03), 0.016)
        mug(0.40, y, z, 1.75, plain("mug", "#2E5A78", 0.3, coat=0.5), "#3A1A0C", 7, turn=-0.5)
        lathe([(0, 0.004), (0.06, 0.003), (0.10, 0.014), (0.102, 0.017), (0.06, 0.008), (0, 0.008)], (-0.46, y, z), plain("plate", "#EFE6D4", 0.25, coat=0.4), 96)
        cookies(-0.46, y, z + 0.009)
        seat_light(y, 60, 40, "#FFC08A", "#FFC890")


def palace(view):
    """The movie palace, just before the film."""
    velvet = cloth("velvet", "#7A0F16", 0.2)
    gold = plain("gold", "#C8923A", 0.3, metal=1.0)
    quad((-5, 0.4, -1), (5, 0.4, -1), (5, 0.4, 6), (-5, 0.4, 6), plain("deep", "#2A0A10", 0.8))
    world("#4A1E2A", 0.05)
    sw, z = 4.0, 2.2
    h = sw * 9 / 16
    screen(0, z, sw, 0.0, glow=3.2, color="#E8EEFF")
    black = plain("masking", "#050405", 0.9)
    box((sw + 0.3, 0.04, 0.12), (0, -0.01, z + h / 2), black, 0)
    box((sw + 0.3, 0.04, 0.12), (0, -0.01, z - h / 2 - 0.12), black, 0)
    for s in (-1, 1):
        box((0.12, 0.04, h + 0.2), (s * (sw / 2 + 0.06), -0.01, z - h / 2 - 0.1), black, 0)
        drape(s * (sw / 2 + 0.02), s * (sw / 2 + 1.1), z - h / 2 - 0.75, z + h / 2 + 0.75, -0.22, velvet, 6, 0.10, 3 + s)
        lathe([(0.20, 0), (0.20, 0.1), (0.15, 0.16), (0.13, 0.3), (0.13, 3.6), (0.17, 3.7), (0.22, 3.8), (0.22, 3.95)], (s * 3.36, -0.45, 0.2), gold, 40)  # a gilded column
        lathe([(0.03, 0), (0.12, 0.12), (0.16, 0.30), (0.155, 0.30), (0.11, 0.13), (0.02, 0.02)], (s * 2.82, -0.62, 1.95), shade_mat("sconce", "#FFD9A0", 1.6), 40)
        bulb((s * 2.82, -0.62, 2.15), 46, "#FFB060", 0.06)
        bulb((s * 2.82, -0.66, 1.80), 10, "#FFB060", 0.05)
    for i in range(9):  # the valance, in swags, a gold cord under it
        w = (sw + 1.1) / 9
        x0 = -sw / 2 - 0.55 + i * w
        verts, faces = [], []
        N, M = 20, 10
        for j in range(M + 1):
            for k in range(N + 1):
                u, v = k / N, j / M
                sag = 0.20 * math.sin(math.pi * u)
                verts.append((x0 + w * u, -0.34 - 0.10 * math.sin(math.pi * u) * math.sin(math.pi * v * 0.9) - 0.014 * math.sin(v * 22 - sag * 20), z + h / 2 + 0.75 - v * (0.40 + sag)))
        for j in range(M):
            for k in range(N):
                a = j * (N + 1) + k
                faces.append((a + N + 1, a + N + 2, a + 1, a))
        mesh("swag", verts, faces, velvet)
        tube([(x0 + w * k / N, -0.36 - 0.03 * math.sin(math.pi * k / N), z + h / 2 + 0.35 - 0.20 * math.sin(math.pi * k / N)) for k in range(N + 1)], 0.018, gold)
    box((7.5, 1.2, 0.42), (0, -0.8, z - h / 2 - 1.10), wood("stage", "#2A140A", "#5A3218", 0.5, 0.5), 0.02)
    foot = light_mat("foot", "#FFC070", 9)
    for i in range(15):  # footlights
        ball((-2.45 + i * 0.35, -1.40, z - h / 2 - 0.66), 0.035, foot, sub=3)
    panel((0, -1.5, z - h / 2 - 0.66), (0, 0, z), 26, 4.6, "#FF9A50", 0.1)
    if view == "title":
        seat_ = cloth("seat", "#A01C24", 0.3)
        px = 208
        cam_y = -sw * 400 / px * 50 / 36
        for d, zz, off in ((4.6, 1.49, 0.0), (3.2, 1.53, 0.31)):  # the rows before you
            for i in range(-5, 6):
                cushion((0.56, 0.20, 0.62), (i * 0.62 + off, cam_y + d, zz), seat_, (0.12, 0, 0), 0.4, 26, i)
        q = cam_y + 1.74
        top = 2.2 - 0.275
        table(-1.3, 1.3, q - 0.5, q + 0.30, top, wood("rail", "#3A1C0E", "#7A4522", 1.4, 0.4, coat=0.1), 0.05, 0.022)
        popcorn(0.455, q, top, 1.10, 3, spill=3)
        soda(-0.47, q, top, 1.10)
        seat_light(q, 50, 28, z=top)
        panel((0, cam_y + 1.9, 4.2), (0, cam_y + 3.9, 1.6), 130, 2.5, "#FF9A60")
        face_on((0, 0, z), sw, px, (200, 120.5), 50, None)


def diner(view):
    """The corner diner: neon, chrome and a set over the counter."""
    tile = pbr("tile", "long_white_tiles", 1.1, "#5CB8AE", 0.9, rough=0.18, coat=0.3)
    chrome = plain("chrome", "#E4E6EA", 0.12, metal=1.0)
    shell(tile, pbr("floor", "terrazzo_tiles", 1.2), 6.4, 6.0, 2.8)
    world("#5A4A8A", 0.06)
    for z in (0.60, 1.92):
        box((6.4, 0.03, 0.05), (0, -0.015, z), chrome, 0.01)
    box((6.0, 0.50, 0.56), (0, -0.26, 0), plain("under", "#E9DFCC", 0.4, coat=0.2), 0.01)
    box((6.0, 0.54, 0.035), (0, -0.27, 0.56), chrome, 0.012)
    flat_tv(0, 1.10, 1.22, -0.16, 10.0, halo=4)
    framed(1.08, 1.30, 0.34, 0.44, ART / "menu_board.png", chrome)
    nx, nz, ny = -1.04, 1.36, -0.07  # neon: a burger in a ring
    half = [(nx + 0.17 * math.cos(q), ny, nz + 0.02 + 0.115 * math.sin(q)) for q in [math.pi * k / 24 for k in range(25)]]
    neon(half, "#FF9A2A", strength=6, closed=True)
    neon([(nx - 0.18 + 0.36 * k / 24, ny, nz - 0.020 + 0.014 * math.sin(k * 1.55)) for k in range(25)], "#3CFF6A", strength=5, energy=1.2)
    neon([(nx - 0.17, ny, nz - 0.056), (nx + 0.17, ny, nz - 0.056)], "#FF1E44", 0.013, 7, energy=4)
    neon([(nx - 0.17, ny, nz - 0.092), (nx - 0.155, ny, nz - 0.135), (nx + 0.155, ny, nz - 0.135), (nx + 0.17, ny, nz - 0.092)], "#FF9A2A", strength=6, closed=True, energy=1.5)
    neon([(nx + 0.27 * math.cos(q), ny, nz - 0.005 + 0.25 * math.sin(q)) for q in [2 * math.pi * k / 48 for k in range(48)]], "#1EC8FF", 0.009, 6, True, 9)
    for i, c in enumerate(("#C8281E", "#E8B02E")):
        lathe([(0, 0), (0.028, 0), (0.030, 0.10), (0.018, 0.125), (0.010, 0.165), (0.004, 0.175), (0, 0.175)], (-0.80 + i * 0.085, -0.36, 0.595), plain(f"bottle{i}", c, 0.3, coat=0.4))
    box((0.13, 0.10, 0.12), (0.80, -0.34, 0.595), chrome, 0.012)
    lathe([(0, 0.004), (0.065, 0), (0.078, 0.03), (0.07, 0.10), (0.05, 0.14), (0.055, 0.16), (0.052, 0.16), (0.045, 0.14), (0, 0.14)], (1.02, -0.34, 0.595), glass("jar"))
    lathe([(0, 0.006), (0.062, 0.004), (0.074, 0.03), (0.070, 0.085), (0, 0.085)], (1.02, -0.34, 0.595), plain("coffee", "#1E0C05", 0.1))
    red, hot = plain("red", "#B8242A", 0.3, coat=0.5), light_mat("pb", "#FFE0B0", 12)
    for x in (-1.12, 1.12):
        lathe([(0.17, 0), (0.155, 0.05), (0.09, 0.12), (0.03, 0.16), (0.022, 0.2)], (x, -0.80, 1.77), red, 60)
        bulb((x, -0.80, 1.79), 22, "#FFC890", 0.04)
        bulb((x * 0.95, -0.45, 1.72), 8, "#FFC890", 0.08)
        ball((x, -0.80, 1.80), 0.035, hot, sub=3)
        rod((x, -0.80, 1.95), (x, -0.80, 2.8), 0.006, chrome)
    if view == "title":
        y, z = my_table(plain("counter", "#B52A2C", 0.6, coat=0.05), 0.006)
        box((2.6, 0.02, 0.05), (0, -2.352, z - 0.045), chrome, 0.008)
        milkshake(-0.46, y, z, 1.2)
        burger_basket(0.42, y, z, 1.18)
        seat_light(y, 46, 34, "#FFD0A0", "#FFC8D8", z)


def game_night(view):
    """Game night: shelves of games, the pieces out on the table."""
    wall = pbr("wall", "white_plaster_02", 1.6, "#3E5A3C", 1.0, rough=0.85, bump=0.5)
    walnut = wood("walnut", "#341A0D", "#8A5028", 1.1, 0.35)
    brass = plain("brass", "#C9964A", 0.28, metal=1.0)
    shell(wall, pbr("floor", "wood_table_001", 1.3, "#6A3F22", 0.6, gain=0.7), 6.4, 6.0, 2.8)
    world("#4A6A9A", 0.06)
    console(0, 2.9, 0.52, 0.42, walnut, 4, 0.0, None, handle=brass)
    flat_tv(0, 1.02, 1.22, -0.14, 10.0, stand=0.52, halo=6)
    tones = ("#2E7A6A", "#D8902E", "#2E3E7A", "#C83A34", "#B8242A", "#6A4A9A")
    for s in (-1, 1):  # shelves of games on both sides
        xc = s * 1.10
        for sx in (-1, 1):
            box((0.030, 0.30, 1.75), (xc + sx * 0.36, -0.15, 0.52), walnut, 0.004)
        for z in (0.98, 1.42, 1.86):
            box((0.74, 0.30, 0.028), (xc, -0.15, z), walnut, 0.004)
        quad((xc - 0.36, -0.012, 0.52), (xc + 0.36, -0.012, 0.52), (xc + 0.36, -0.012, 2.2), (xc - 0.36, -0.012, 2.2), plain("back", "#2A1710", 0.8))
        rnd = random.Random(5 + s)
        for zi, z in enumerate((0.522, 1.010, 1.450)):
            zz, order = z, list(range(6))
            rnd.shuffle(order)
            for k in order[: 4 if zi else 5]:
                w, h = rnd.uniform(0.46, 0.62), rnd.uniform(0.062, 0.088)
                bx = xc + rnd.uniform(-0.03, 0.03)
                box((w, 0.24, h), (bx, -0.14, zz), plain("gb", tones[k], 0.55), 0.003)
                wall_picture(bx, zz + h / 2, w * 0.96, h * 0.86, -0.2612, picture_mat("gbl", ART / f"box{k}.png"))
                zz += h + 0.002
        spot((xc, -0.95, 2.45), (xc, -0.1, 1.2), 60, "#FFC58A", 70, 1.0, 0.05)
        bulb((s * 0.80, -0.5, 1.9), 4, "#FFC58A", 0.08)
    if view == "title":
        y, z = my_table(walnut)
        box((2.3, 0.74, 0.004), (0, -2.83, z), cloth("felt", "#2A7A50", 0.5), 0.001)
        z += 0.005
        die(0.37, y + 0.02, z, 0.092, "#F4ECD8", (5, 3, 6), 0.35)
        die(0.49, y - 0.04, z, 0.092, "#B8242A", (6, 2, 4), -0.28, "#F8F0E0")
        rnd = random.Random(3)
        gold = plain("coin", "#E8B23E", 0.25, metal=1.0)
        for cx, cy, n in ((-0.40, y + 0.05, 10), (-0.325, y + 0.02, 6), (-0.43, y - 0.035, 3)):
            for i in range(n):
                lathe([(0, 0), (0.0285, 0), (0.030, 0.0015), (0.030, 0.0055), (0.0285, 0.007), (0.0235, 0.007), (0.0225, 0.006), (0, 0.006)], (cx + rnd.uniform(-0.0015, 0.0015), cy + rnd.uniform(-0.0015, 0.0015), z + i * 0.0072), gold, 48)
        house(-0.54, y + 0.03, z, 0.085, "#C83A34")
        house(-0.20, y + 0.09, z, 0.055, "#2E8A4A")
        house(0.235, y + 0.09, z, 0.055, "#2E8A4A", -0.3)
        pawn(-0.06, y + 0.05, z, 0.105, "#E8B23E")
        pawn(0.10, y + 0.02, z, 0.105, "#2E6EA8")
        spot((0.0, -2.85, 2.5), (0.0, y, 0.75), 90, "#FFC688", 62, 1.0, 0.12)
        seat_light(y, 24, 18, "#FFD8B0")


def car_back(x, y, color):
    """A car from the fifties, seen from behind."""
    paint = plain("paint", color, 0.22, metal=0.25, coat=1.0)
    chrome = plain("chrome", "#E4E6EA", 0.12, metal=1.0)
    box((1.86, 4.2, 0.62), (x, y, 0.38), paint, 0.24, seg=8)
    box((1.46, 1.9, 0.62), (x, y + 0.3, 0.94), paint, 0.26, seg=8)
    box((1.22, 1.7, 0.36), (x, y + 0.14, 1.06), plain("rear", "#0A0E14", 0.06, coat=1.0), 0.14, seg=6)
    box((1.92, 0.12, 0.13), (x, y - 2.12, 0.42), chrome, 0.05, seg=5)
    tail = light_mat("tail", "#FF1E14", 7)
    for s in (-1, 1):
        box((0.10, 1.7, 0.20), (x + s * 0.84, y - 1.25, 0.92), paint, 0.045, (0.07, 0, 0), 4)  # fins
        lathe([(0, 0), (0.075, 0), (0.06, 0.03), (0, 0.04)], (x + s * 0.80, y - 2.10, 0.78), tail, 24, rot=(math.pi / 2, 0, 0))
        lathe([(0.078, 0), (0.092, 0.02), (0.078, 0.03)], (x + s * 0.80, y - 2.09, 0.78), chrome, 24, rot=(math.pi / 2, 0, 0))
        bulb((x + s * 0.80, y - 2.3, 0.78), 5, "#FF2A1E", 0.06)
        lathe([(0, -0.12), (0.32, -0.12), (0.34, 0), (0.32, 0.12), (0, 0.12)], (x + s * 0.80, y - 1.3, 0.33), plain("tyre", "#0A0A0C", 0.9), 30, rot=(0, math.pi / 2, 0))


def drive_in(view):
    """The drive-in, under the stars, from your own front seat."""
    world("#22306A", 0.10)
    wall_picture(0, 18, 90, 50, 60, picture_mat("sky", ART / "night_sky.png", 1.1, base=0))
    quad((-60, -40, 0), (60, -40, 0), (60, 60, 0), (-60, 60, 0), pbr("ground", "old_linoleum_flooring_01", 6, "#2A2630", 1.0, rough=0.9))
    rnd = random.Random(4)
    dark = plain("trees", "#04060C", 1)
    for _ in range(130):  # the woods behind the field
        h = rnd.uniform(2.6, 6.0)
        lathe([(h * 0.26, 0), (h * 0.18, h * 0.35), (h * 0.08, h * 0.75), (0, h)], (rnd.uniform(-42, 42), rnd.uniform(34, 50), 0), dark, 7)
    sw, z = 12.0, 4.1
    h = sw * 9 / 16
    box((sw + 0.7, 0.4, h + 0.7), (0, 0.24, z - h / 2 - 0.35), plain("board", "#C9CCD6", 0.8), 0.04)
    screen(0, z, sw, 0.0, glow=2.4, color="#E8EEFF")
    post = plain("post", "#2A2C38", 0.6)
    for x in (-4.4, -1.5, 1.5, 4.4):
        rod((x, 0.5, 0), (x, 0.5, z - h / 2), 0.16, post)
        rod((x, 2.6, 0), (x, 0.5, z), 0.10, post)
    edge = light_mat("edge", "#FFC070", 16)
    for i in range(27):  # bulbs along the top of the screen
        ball((-sw / 2 - 0.2 + i * (sw + 0.4) / 26, -0.02, z + h / 2 + 0.22), 0.075, edge, sub=2)
    panel((0, -0.6, z + h / 2 + 0.3), (0, 0.3, z), 130, sw, "#FFB870", 0.2)
    string_lights([(-13, -2, 5.6), (-9.5, -2, 4.3), (-6.8, -2, 5.0)], 9, strength=16, r=0.09, energy=14)
    string_lights([(6.8, -2, 5.0), (9.5, -2, 4.3), (13, -2, 5.6)], 9, strength=16, r=0.09, energy=14)
    cols = ("#B8242A", "#2E6E78", "#E8C890", "#3A4A8A", "#D8872E", "#8AA87A", "#5A2A4A")
    k = 0
    for y, n in ((-7.5, 8), (-12.2, 7)):
        for i in range(n):
            car_back((i - (n - 1) / 2) * 3.1 + rnd.uniform(-0.15, 0.15), y + rnd.uniform(-0.3, 0.3), cols[k % 7])
            k += 1
    panel((0, -16, 9), (0, -10, 0), 900, 14, "#6A8AE0", 6)  # the moon on their roofs
    if view == "title":
        px = 192
        cy = -sw * 400 / px * 50 / 36
        zb = z - 0.275
        box((3.2, 0.9, 0.2), (0, cy + 1.60, zb - 0.2), plain("dash", "#6A2226", 0.45, coat=0.25, bump=0.3, bump_scale=300), 0.07, seg=8)
        popcorn(0.455, cy + 1.74, zb, 1.06, 3, spill=3)
        soda(-0.47, cy + 1.74, zb, 1.06, "#2E6E78")
        seat_light(cy + 1.74, 46, 28, "#FFC890", z=zb)
        face_on((0, 0, z), sw, px, (200, 118), 50, None)


def basement(view):
    """The basement, 1986."""
    boards = wood("panelling", "#5A3014", "#A86A30", 0.8, 0.42, "z")
    quad((-3.2, 0.03, 0), (3.2, 0.03, 0), (3.2, 0.03, 2.8), (-3.2, 0.03, 2.8), plain("gap", "#1E0E06", 0.9))
    panelling(-3.2, 3.2, 0, 2.8, boards, 0.15)
    quad((-3.2, -6, 0), (3.2, -6, 0), (3.2, 0, 0), (-3.2, 0, 0), cloth("shag", "#A8501E", 1.0))
    for s in (-1, 1):
        quad((s * 3.2, -6, 0), (s * 3.2, 0, 0), (s * 3.2, 0, 2.8), (s * 3.2, -6, 2.8), boards)
    world("#6A3A7A", 0.07)
    cab = wood("cabinet", "#3E1E0C", "#8A4E22", 1.0, 0.3)  # the big wooden set
    black, alu = plain("bezel", "#121212", 0.35, coat=0.3), plain("alu", "#C9C2B4", 0.3, metal=0.9)
    w, z = 1.12, 1.02
    h = w * 9 / 16
    box((1.74, 0.52, 0.88), (0.12, -0.33, 0.54), cab, 0.03, seg=5)
    box((w + 0.10, 0.03, h + 0.10), (0, -0.60, z - h / 2 - 0.05), black, 0.012)
    screen(0, z, w, -0.617, glow=10)
    box((0.22, 0.02, h + 0.10), (0.77, -0.598, z - h / 2 - 0.05), alu, 0.008)
    for zz in (z + 0.22, z + 0.05):
        lathe([(0, 0.05), (0.048, 0.05), (0.058, 0.03), (0.060, 0)], (0.77, -0.607, zz), black, 40, rot=(math.pi / 2, 0, 0))
        box((0.008, 0.01, 0.045), (0.77, -0.660, zz), alu, 0.002)
    for i in range(9):
        box((0.17, 0.01, 0.007), (0.77, -0.607, z - 0.10 - i * 0.019), black, 0.002)
    panel((0.1, -0.10, z), (0.1, 1, z), 5, 1.5, "#DCE8FF", 0.8, owner=SCREEN)
    console(0.05, 2.9, 0.54, 0.62, cab, 4, 0.0, None)
    ball((-0.42, -0.33, 1.44), 0.055, black, (1.2, 1, 0.5))  # rabbit ears
    rod((-0.44, -0.33, 1.46), (-0.70, -0.33, 1.90), 0.005, alu, 0.003)
    rod((-0.40, -0.33, 1.46), (-0.20, -0.33, 1.94), 0.005, alu, 0.003)
    lava_lamp(-1.02, -0.40, 0.54)
    spot((0.2, -1.6, 2.5), (0.2, -0.4, 1.0), 60 if view == "title" else 130, "#FFB070", 60, 1.0, 0.1)
    ax = 1.24  # an arcade machine at the side
    side = plain("arcade", "#2A2448", 0.4, coat=0.3)
    box((0.60, 0.5, 1.95), (ax + 0.04, -0.42, 0), side, 0.02)
    wall_picture(ax + 0.04, 1.72, 0.52, 0.17, -0.675, picture_mat("marquee", ART / "marquee.png", 2.6, base=0))
    panel((ax, -0.70, 1.72), (ax, -2, 1.5), 9, 0.5, "#FF5A9A", 0.18)
    wall_picture(ax + 0.04, 1.32, 0.44, 0.40, -0.672, light_mat("arcscreen", "#2A4AB8", 1.4))
    framed(-1.06, 1.60, 0.30, 0.42, ART / "poster_robot.png", black)
    string_lights([(-1.7, -0.06, 1.98), (-0.9, -0.06, 1.88), (0, -0.06, 1.94), (0.9, -0.06, 1.88), (1.7, -0.06, 1.98)], 15, "#FF9A4A", 18)
    if view == "title":
        y, zt = my_table(wood("table", "#3E1E0C", "#8A4E22", 1.0, 0.5, coat=0.0))
        lathe([(0, 0.004), (0.055, 0), (0.10, 0.05), (0.118, 0.098), (0.114, 0.099), (0.095, 0.052), (0, 0.02)], (0.43, y, zt), plain("bowl", "#E8B02E", 0.35, coat=0.3), 90)
        puff = plain("puff", "#F58A1E", 0.75, sss=0.2, bump=0.8, bump_scale=240)
        rnd = random.Random(2)
        for _ in range(130):  # cheese puffs
            q, r = rnd.uniform(0, 6.28), 0.102 * math.sqrt(rnd.random())
            zz, a0 = zt + 0.082 + 0.060 * (1 - (r / 0.11) ** 2) * rnd.uniform(0.55, 1), rnd.uniform(0, 6.28)
            pts = [(0.43 + r * math.cos(q) + 0.017 * math.cos(a0 + t * 1.9), y + r * math.sin(q) + 0.017 * math.sin(a0 + t * 1.9), zz + 0.004 * math.sin(t * 3)) for t in (0, 0.33, 0.66, 1)]
            tube([along(pts, k / 8) for k in range(9)], 0.0085, puff)
        can(-0.54, y, zt, "#C8281E", "#F8F0E0", 1.25)
        tape(-0.36, y, zt, 0.25, "#E8573A")
        tape(-0.365, y, zt + 0.026, 0.12, "#3E7F8A")
        seat_light(y, 44, 30, "#FFB874", "#FFC890")


def beach(view):
    """A house on the beach, the sun going down."""
    white = wood("whitewash", "#B8A488", "#E4D6BC", 0.9, 0.6, "z", 0.02)
    deck = wood("deck", "#7A5634", "#B88A5A", 0.8, 0.6, "x", 0.05)
    for i in range(26):
        box((7, 0.145, 0.04), (0, -i * 0.15, -0.04), deck, 0.004)
    quad((-3.4, -6, 2.75), (-3.4, 0.2, 2.75), (3.4, 0.2, 2.75), (3.4, -6, 2.75), white)
    for s in (-1, 1):
        quad((s * 3.4, -6, 0), (s * 3.4, 0.2, 0), (s * 3.4, 0.2, 2.8), (s * 3.4, -6, 2.8), white)
    wall_picture(0, 1.32, 9.6, 5.6, 4.6, picture_mat("sea", ART / "sunset.png", 1.35, base=0))
    world("#FFB090", 0.16)
    panel((0, 1.6, 1.4), (0, -3, 1.0), 120, 3.5, "#FF9A5A", 1.6)
    for x in (-1.58, 1.58):
        box((0.11, 0.11, 2.8), (x, 0.05, 0), white, 0.01)
    box((7, 0.11, 0.16), (0, 0.05, 2.22), white, 0.01)
    sheer = bpy.data.materials.new("sheer")
    sheer.use_nodes = True
    nt = sheer.node_tree
    nt.nodes.clear()
    N, L = nt.nodes.new, nt.links.new
    tr, tl, df = N("ShaderNodeBsdfTransparent"), N("ShaderNodeBsdfTranslucent"), N("ShaderNodeBsdfDiffuse")
    tl.inputs["Color"].default_value = df.inputs["Color"].default_value = srgb("#FFE8CC")
    m1, m2, out = N("ShaderNodeMixShader"), N("ShaderNodeMixShader"), N("ShaderNodeOutputMaterial")
    m1.inputs[0].default_value, m2.inputs[0].default_value = 0.35, 0.62
    L(tl.outputs[0], m1.inputs[1])
    L(df.outputs[0], m1.inputs[2])
    L(tr.outputs[0], m2.inputs[1])
    L(m1.outputs[0], m2.inputs[2])
    L(m2.outputs[0], out.inputs["Surface"])
    drape(-1.54, -0.92, 0.02, 2.22, -0.10, sheer, 6, 0.05, 4, 0.5)
    drape(1.54, 0.92, 0.02, 2.22, -0.10, sheer, 6, 0.05, 5, 0.5)
    drift = wood("driftwood", "#6A543C", "#B09A7A", 1.2, 0.7, "x", 0.0)
    box((1.9, 0.40, 0.07), (0, -0.40, 0.45), drift, 0.02)
    for x in (-0.75, 0.75):
        box((0.10, 0.34, 0.45), (x, -0.40, 0), drift, 0.02)
    flat_tv(0, 1.02, 1.22, -0.30, 10.0, stand=0.52, halo=0, body="#1B1A18")
    ob = ball((1.26, -0.40, 1.10), 1.0, plain("surf", "#F4E4C4", 0.25, coat=0.7), (0.20, 0.035, 0.80), 6)  # a surfboard
    ob.rotation_euler = (-0.10, 0.09, 0.18)
    for dx, c in ((-0.045, "#E8573A"), (0.045, "#2E8A8A")):
        st = ball((1.26 + dx, -0.413, 1.10), 1.0, plain("stripe", c, 0.25, coat=0.7), (0.022, 0.034, 0.76), 5)
        st.rotation_euler = (-0.10, 0.09, 0.18)
    plant(-1.28, -0.46, 0.15, 2.0, plain("pot", "#E4D6BC", 0.7), 9, 26, "#4A9A62", 0.07, 0.42, 1.45)
    ball((0.76, -0.40, 0.555), 0.045, plain("shell_", "#F0C0A0", 0.4, coat=0.3), (1.3, 1, 0.8))
    if view == "title":
        y, z = my_table(drift)
        coconut(0.42, y, z, 1.35)
        popcorn(-0.46, y, z, 0.86, 5, "#2E8A8A", spill=3)
        seat_light(y, 46, 36, "#FFD0A8")


def orbit(view):
    """The lounge of a ship, a planet going by."""
    hull, dark = plain("hull", "#B9C0CC", 0.4, coat=0.25), plain("dark", "#2A303E", 0.45, coat=0.2)
    world("#3A5AA0", 0.07)
    wall_picture(0, 1.1, 7.2, 7.2, 3.2, picture_mat("planet", ART / "planet.png", 0.62, base=0))
    R, cz, N = 1.42, 1.16, 96  # the great round window, and the wall it's in
    vs, fs = [], []
    for k in range(N):
        q = 2 * math.pi * k / N
        vs += [(R * math.cos(q), 0.0, cz + R * 0.94 * math.sin(q)), (6 * math.cos(q), -0.6, cz + 5 * math.sin(q))]
    for k in range(N):
        a, b = 2 * k, 2 * ((k + 1) % N)
        fs.append((a, a + 1, b + 1, b))
    mesh("bulkhead", vs, fs, hull)

    def hoop(r, y, t, m):
        tube([(r * math.cos(2 * math.pi * k / N), y, cz + r * 0.94 * math.sin(2 * math.pi * k / N)) for k in range(N)], t, m, True, 8)

    hoop(R, -0.02, 0.060, dark)
    hoop(R + 0.11, -0.03, 0.024, hull)
    hoop(R - 0.070, -0.05, 0.010, light_mat("ringlight", "#6AC8FF", 9))
    for k in range(16):
        q = 2 * math.pi * (k + 0.5) / 16
        ball(((R + 0.055) * math.cos(q), -0.08, cz + (R + 0.055) * 0.94 * math.sin(q)), 0.016, plain("bolt", "#8A92A0", 0.3, metal=1.0), (1, 0.5, 1), 2)
    panel((0, 1.2, 0.4), (0, -2, 1.4), 60, 3, "#7FB8FF", 1.4)
    flat_tv(0, 1.06, 1.22, -0.42, 10.0, halo=0, body="#2A2E3A", rim=0.02)
    for s in (-1, 1):  # the arms that hold the screen
        tube([(s * 0.63, -0.40, 1.06), (s * 0.90, -0.34, 1.02), (s * 1.20, -0.14, 0.92), (s * 1.42, -0.05, 0.88)], 0.020, dark)
        ball((s * 0.90, -0.34, 1.02), 0.036, hull, sub=4)
    box((5, 0.6, 0.14), (0, -0.45, 0.34), dark, 0.03)
    for i in range(19):
        c = ("#FFB03A", "#5CFF8A", "#6AC8FF", "#FF5A5A", "#FFE08A")[(i * 7) % 5]
        box((0.050, 0.02, 0.014), (-1.26 + i * 0.14, -0.755, 0.415), light_mat("led", c, 4), 0.003)
    if view == "title":
        y, z = my_table(plain("console", "#3A4252", 0.65))
        box((2.6, 0.012, 0.010), (0, -2.352, z - 0.023), light_mat("edge", "#6AC8FF", 7), 0)
        popcorn(0.455, y, z, 1.06, 3, "#2E5AA8", "#E8EEF6", spill=0)
        rnd = random.Random(11)
        for i in range(15):  # no gravity: some of it is leaving
            t = i / 14
            kernel((0.44 - 0.24 * t ** 1.3 + rnd.uniform(-0.05, 0.05), y + rnd.uniform(-0.04, 0.05), z + 0.255 + 0.19 * t + rnd.uniform(-0.03, 0.03)), 0.0145, rnd)
        soda(-0.47, y, z, 1.06, "#2E5AA8", "#E8EEF6", "#FFB03A")
        seat_light(y, 46, 26, "#FFD8B0", "#CFE0FF", z)


def tabletop(name):
    """What the bottom screen lies on in each room, seen from above: 96 x 72 cm of it."""
    m = {
        "movie_night": lambda: wood("t", "#341A0D", "#8A5028", 1.5, 0.45, coat=0.1),
        "sunday": lambda: wood("t", "#7A5430", "#B98A56", 1.5, 0.55),
        "loft": lambda: pbr("t", "brushed_concrete", 1.1, "#5A4C9A", 1.0, rough=0.4),
        "snowed_in": lambda: wood("t", "#5A3216", "#B0743A", 1.2, 0.6),
        "palace": lambda: cloth("t", "#8A141C", 0.5),
        "diner": lambda: pbr("t", "brushed_concrete", 2.4, "#1E9A90", 1.0, rough=0.3, bump=0.1),
        "game_night": lambda: cloth("t", "#2A7A50", 0.9),
        "drive_in": lambda: pbr("t", "leather_red_02", 0.45, "#5A3A66", 1.0, rough=0.5),
        "basement": lambda: wood("t", "#4A2410", "#A86228", 1.3, 0.45, coat=0.1),
        "beach": lambda: wood("t", "#7A6248", "#C0A884", 1.6, 0.7),
        "orbit": lambda: plain("t", "#3A5A9A", 0.42, metal=0.6, bump=0.25, bump_scale=700),
    }[name]()
    quad((-0.6, -0.45, 0), (0.6, -0.45, 0), (0.6, 0.45, 0), (-0.6, 0.45, 0), m)
    if name == "orbit":  # plates, bolted down
        gap, bolt = plain("gap", "#04060A", 0.9), plain("bolt", "#7A8AA8", 0.3, metal=1.0)
        for x in (-0.16, 0.16):
            box((0.003, 0.9, 0.0006), (x, 0, 0), gap, 0)
        box((1.2, 0.003, 0.0006), (0, 0.02, 0), gap, 0)
        for x in (-0.46, -0.18, -0.14, 0.14, 0.18, 0.46):
            for y in (-0.34, 0.0, 0.04, 0.34):
                lathe([(0.0055, 0), (0.0045, 0.0018), (0, 0.002)], (x, y, 0), bolt, 20)
    if name in ("sunday", "snowed_in", "beach", "movie_night", "basement"):  # boards
        gap = plain("gap", "#0A0503", 0.9)
        for y in (-0.24, 0.0, 0.24):
            box((1.2, 0.0035, 0.0006), (0, y, 0), gap, 0)
    world("#8090B0", 0.12)
    panel((-0.25, 0.75, 0.7), (0.0, 0.05, 0), 9, 0.5, "#FFD0A0")
    cam = camera((0, 0, 2), (0, 0, 0), 50)
    cam.rotation_euler = (0, 0, 0)
    cam.data.type, cam.data.ortho_scale = "ORTHO", 0.96


PLACES = {
    "movie_night": movie_night, "sunday": sunday, "loft": loft, "snowed_in": snowed_in, "palace": palace, "diner": diner,
    "game_night": game_night, "drive_in": drive_in, "basement": basement, "beach": beach, "orbit": orbit,
}  # fmt: skip
