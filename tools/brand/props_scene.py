"""Small things for Popcorn & Play, each by itself on nothing: the film reels you earn, popcorn, a padlock.

    blender -b --factory-startup --python props_scene.py -- <out folder>
tools/brand/make_rooms.py --props runs it and keeps the pictures in tools/brand/art.
"""
from __future__ import annotations

import math
import random
import sys
from pathlib import Path

import bpy

sys.path.insert(0, str(Path(__file__).resolve().parent))
from rooms_kit import *  # noqa: E402,F403

OUT = Path(sys.argv[sys.argv.index("--") + 1])


def shoot(name, px, size, tilt=0.0):
    sc = bpy.context.scene
    sc.render.film_transparent = True
    sc.render.image_settings.file_format, sc.render.image_settings.color_mode, sc.render.image_settings.color_depth = "PNG", "RGBA", "8"
    sc.view_settings.view_transform, sc.view_settings.look = "Filmic", "High Contrast"
    sc.view_settings.exposure = 0.4
    cam = camera((0, -3, 3 * math.tan(tilt)), (0, 0, 0), 50)
    cam.data.type, cam.data.ortho_scale = "ORTHO", size
    sc.render.resolution_x = sc.render.resolution_y = px
    sc.cycles.samples = 128
    sc.render.filepath = str(OUT / f"{name}.png")
    bpy.ops.render.render(write_still=True)
    print("PROP", name, flush=True)


def studio():
    reset()
    world("#C8D4E8", 0.5)
    panel((-1.4, -2.0, 2.2), (0, 0, 0), 60, 1.2, "#FFF2E0")
    panel((2.0, -1.2, 0.4), (0, 0, 0), 22, 1.0, "#CFE0FF")
    panel((0, -2.4, -1.6), (0, 0, 0), 10, 1.2, "#FFD8B0")


def reel(name, colour, dark, ribbon):
    studio()
    m = plain("metal", colour, 0.28, metal=1.0, coat=0.3)
    face = (math.pi / 2, 0, 0)
    disc = lathe([(0, 0.030), (0.40, 0.030), (0.44, 0.045), (0.47, 0.045), (0.485, 0.030), (0.485, -0.030), (0.47, -0.045), (0, -0.045)], (0, 0, 0), m, 160, rot=face)
    cut = disc.modifiers.new("holes", "BOOLEAN")
    cut.operation, cut.solver = "DIFFERENCE", "EXACT"
    holes = []
    for k in range(5):
        a = math.pi / 2 + 2 * math.pi * k / 5
        h = lathe([(0, -0.2), (0.118, -0.2), (0.118, 0.2), (0, 0.2)], (0.265 * math.cos(a), 0, 0.265 * math.sin(a)), m, 64, rot=face)
        holes.append(h)
    h = lathe([(0, -0.2), (0.045, -0.2), (0.045, 0.2), (0, 0.2)], (0, 0, 0), m, 48, rot=face)
    holes.append(h)
    bpy.ops.object.select_all(action="DESELECT")
    for o in holes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = holes[0]
    bpy.ops.object.join()
    one = bpy.context.active_object
    one.hide_render = True
    cut.object = one
    bv = disc.modifiers.new("edge", "BEVEL")
    bv.width, bv.segments, bv.limit_method, bv.angle_limit = 0.010, 3, "ANGLE", math.radians(40)
    film = plain("film", dark, 0.45, coat=0.3)
    lathe([(0.05, 0.0), (0.46, 0.0)], (0, 0.012, 0), film, 120, rot=face)  # the film on it, seen through the holes
    for r in (0.12, 0.20, 0.28, 0.36, 0.43):
        lathe([(r, 0.0), (r + 0.004, -0.004), (r + 0.008, 0.0)], (0, 0.010, 0), plain("turn", ribbon, 0.5), 120, rot=face)
    lathe([(0.045, 0.06), (0.085, 0.06), (0.095, 0.045), (0.095, 0.03)], (0, 0, 0), m, 64, rot=face)
    shoot(name, 288, 1.02)


def padlock():
    studio()
    brass, steel = plain("brass", "#D8A040", 0.3, metal=1.0, coat=0.3), plain("steel", "#C8CCD4", 0.22, metal=1.0)
    box((0.62, 0.22, 0.50), (0, 0, -0.42), brass, 0.07, seg=6)
    tube([(0.19 * math.cos(a), 0, 0.17 + 0.19 * math.sin(a)) if 0 <= a <= math.pi else (0, 0, 0) for a in [math.pi * k / 24 for k in range(25)]], 0.05, steel, res=8)
    for s in (-1, 1):
        rod((s * 0.19, 0, 0.0), (s * 0.19, 0, 0.18), 0.05, steel, k=32)
    dark = plain("hole", "#2A1C08", 0.6)
    lathe([(0, 0.0), (0.06, 0.0)], (0, -0.1115, -0.14), dark, 32, rot=(math.pi / 2, 0, 0))
    box((0.045, 0.002, 0.14), (0, -0.1115, -0.28), dark, 0)
    shoot("lock", 192, 1.0)


def kernels():
    for k in range(5):
        studio()
        rnd = random.Random(60 + k)
        kernel((0, 0, 0), 0.40, rnd)
        shoot(f"kernel_{k}", 128, 1.1)


reel("reel_bronze", "#C87A44", "#3A1E10", "#6A3A20")
reel("reel_silver", "#D4DAE2", "#22262E", "#4A525E")
reel("reel_gold", "#F2B83A", "#3A2608", "#7A5414")
padlock()
kernels()
