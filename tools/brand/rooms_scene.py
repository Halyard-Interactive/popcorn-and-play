"""The rooms behind Popcorn & Play, as 3D scenes. Everything is our own: modelled here and in rooms_kit.py.

    blender -b --factory-startup --python rooms_scene.py -- <out folder> [rooms...] [--views title,set] [--scale 3] [--samples 200]

Each room has two views: "title", the whole place from your seat, and "set", straight before the screen, for the video
you are on. Each view is rendered twice, once with the room's own lights and once with only the screen's, and kept as
plain numbers (.npy); tools/brand/make_rooms.py turns them into the app's pictures.
"""
from __future__ import annotations

import json
import random
import sys
from pathlib import Path

import bpy
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from rooms_kit import *  # noqa: E402,F403
from rooms_places import PLACES, tabletop  # noqa: E402

ARGS = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
SET_PX, SET_AT = 256, (200, 84)  # the screen in the "set" view: 256 x 144 at (72, 12) (client/source/ui/rooms.h)


def opt(name, default):
    return ARGS[ARGS.index(name) + 1] if name in ARGS else default


def seat(px=160, at=(200, 129), lens=50, fstop=11):
    """The title view: from the sofa, straight at the screen, the table before you."""
    x, y, zz, w, h = bpy.context.scene["screen"]
    return face_on((x, y, zz), w, px, at, lens, fstop)


def close():
    x, y, z, w, h = bpy.context.scene["screen"]
    return face_on((x, y, z), w, SET_PX, SET_AT, 50)


def keep(out, name, view, kind, scale, samples, size=(W, H)):
    exr = out / f"{name}_{view}_{kind}.exr"
    render(exr, ROOM if kind == "room" else SCREEN, scale, samples, size)
    im = bpy.data.images.load(str(exr))
    im.colorspace_settings.name = "Non-Color"
    w, h = im.size
    a = np.empty(w * h * im.channels, np.float32)
    im.pixels.foreach_get(a)
    np.save(exr.with_suffix(".npy"), a.reshape(h, w, im.channels)[::-1, :, :3].astype(np.float16))
    bpy.data.images.remove(im)
    exr.unlink()


def main():
    out = Path(ARGS[0])
    names = [a for a in ARGS[1:] if a in PLACES] or list(PLACES)
    views = opt("--views", "title,set,table").split(",")
    scale, samples = float(opt("--scale", "3")), int(opt("--samples", "200"))
    for name in names:
        for view in views:
            reset()
            random.seed(7)
            if view == "table":
                tabletop(name)
                keep(out, name, view, "room", scale, samples, (320, 240))
                print("ROOM", name, view, flush=True)
                continue
            size = (W, H)
            PLACES[name]("title" if view == "wide" else view)
            if bpy.context.scene.camera is None:
                seat() if view != "set" else close()
            rect = screen_rect()
            if view == "wide":  # the title view with more of the room at both sides, 640 x 240 (README, the PC)
                size, k = (640, H), W / 640
                cam = bpy.context.scene.camera.data
                cam.lens, cam.shift_y = cam.lens * k, cam.shift_y * k
                rect = [rect[0] + 120, *rect[1:]]
            for kind in ("room", "screen"):
                keep(out, name, view, kind, scale, samples, size)
            (out / f"{name}_{view}.json").write_text(json.dumps({"screen": rect}), encoding="utf-8")
            print("ROOM", name, view, [round(v, 2) for v in rect], flush=True)


main()
