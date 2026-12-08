"""The rooms: from the 3D scenes (rooms_scene.py) to the pictures the app carries.

  python tools/brand/make_rooms.py --render <blender.exe> [rooms...] [--draft] [--views title,set] [--look <folder>]

  python tools/brand/make_rooms.py --props <blender.exe>    the reels, popcorn and padlock (props_scene.py)

Renders the rooms, grades them like film (soft highlights, a glow round what shines, dark corners) and keeps them in
client/romfs/rooms as JPEG: for each room and view, the room by its own lights, and what the screen's light adds.
The app draws the first and adds the second, as bright and in whatever colour the picture on the screen calls for.
--draft is small and quick; --look also writes every finished view to a folder, for looking at.
"""

from __future__ import annotations

import json
import math
import random
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
OUT = ROOT / "client" / "romfs" / "rooms"
FONT = ROOT / "design" / "fredoka" / "Fredoka-Variable.ttf"
TOP = (400, 240)


# ---- flat art for the walls and windows -------------------------------------------------------------


def hexrgb(h: str) -> tuple[int, int, int]:
    h = h.lstrip("#")
    return int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16)


def vgrad(w: int, h: int, stops: list[tuple[float, str]]) -> Image.Image:
    y = np.linspace(0, 1, h)
    c = np.stack([np.interp(y, [s[0] for s in stops], [hexrgb(s[1])[i] for s in stops]) for i in range(3)], -1)
    return Image.fromarray(np.broadcast_to(c[:, None], (h, w, 3)).astype(np.uint8), "RGB")


def words(d: ImageDraw.ImageDraw, xy, text: str, px: int, fill: str, weight: int = 700) -> None:
    f = ImageFont.truetype(str(FONT), px)
    f.set_variation_by_axes([weight, 100])
    d.text(xy, text, font=f, fill=fill, anchor="mm")


def poster_train() -> Image.Image:
    im = vgrad(600, 850, [(0, "#E9A33E"), (0.55, "#D9572C"), (1, "#7C2318")])
    d = ImageDraw.Draw(im)
    d.ellipse((190, 170, 410, 390), fill="#F8DC9A")
    for k, c in enumerate(("#8A2E22", "#5C1C1C", "#2F1216")):
        y = 470 + k * 70
        d.polygon([(0, 850), (0, y + 60)] + [(x, y + 45 * math.sin(x / 85 + k * 2) + 20 * math.sin(x / 31 + k)) for x in range(0, 601, 10)] + [(600, 850)], fill=c)
    d.rounded_rectangle((120, 640, 480, 690), 16, fill="#F3E4C4")
    for i in range(6):
        d.rounded_rectangle((140 + i * 56, 650, 180 + i * 56, 672), 5, fill="#D9572C")
    words(d, (300, 775), "THE SLOW TRAIN", 58, "#F8DC9A")
    return im


def poster_moon() -> Image.Image:
    im = vgrad(600, 850, [(0, "#10233C"), (0.7, "#23586A"), (1, "#0E2430")])
    d = ImageDraw.Draw(im)
    rnd = random.Random(3)
    for _ in range(70):
        x, y, r = rnd.randrange(600), rnd.randrange(560), rnd.choice((1.5, 2, 3))
        d.ellipse((x - r, y - r, x + r, y + r), fill="#E8E2C8")
    d.ellipse((150, 120, 450, 420), fill="#F1E3B4")
    for x, y, r in ((240, 210, 34), (350, 260, 24), (270, 330, 28), (370, 350, 16)):
        d.ellipse((x - r, y - r, x + r, y + r), fill="#D9C892")
    d.polygon([(0, 850), (0, 640), (150, 560), (300, 650), (430, 570), (600, 660), (600, 850)], fill="#0A1A22")
    words(d, (300, 760), "MOON HOTEL", 70, "#F1E3B4")
    return im


def discs(im: Image.Image, n: int, box_: tuple[int, int, int, int], r: tuple[float, float], tones: list[str], seed: int, a=(50, 190)) -> None:
    """Lights far out of focus."""
    rnd = random.Random(seed)
    for _ in range(n):
        x, y, q = rnd.uniform(box_[0], box_[2]), rnd.uniform(box_[1], box_[3]), rnd.uniform(*r)
        k = int(q * 2 + 4)
        dot = Image.new("L", (k * 4, k * 4), 0)
        d = ImageDraw.Draw(dot)
        d.ellipse((8, 8, k * 4 - 8, k * 4 - 8), fill=rnd.randint(*a), outline=min(255, rnd.randint(*a) + 40), width=4)
        dot = dot.resize((k, k), Image.Resampling.LANCZOS)
        im.paste(Image.new("RGB", (k, k), hexrgb(rnd.choice(tones))), (int(x - k / 2), int(y - k / 2)), dot)


def city() -> Image.Image:
    """A city at night from high up: towers full of lit windows, softened by the distance."""
    W, H = 2400, 1400
    im = vgrad(W, H, [(0, "#0A0F2A"), (0.45, "#2A2358"), (0.72, "#7A3A6A"), (0.85, "#C0607A"), (1, "#3A2348")])
    rnd = random.Random(12)
    for layer, (base, tone, n, lit) in enumerate(((760, "#3A2E60", 30, 0.28), (900, "#221D44", 24, 0.36), (1060, "#0F0F28", 18, 0.42))):
        d = ImageDraw.Draw(im)
        x = -60.0
        while x < W:
            w = rnd.uniform(60, 150) * (1 + layer * 0.3)
            top = base - rnd.uniform(40, 460) * (1 - layer * 0.16)
            d.rectangle((x, top, x + w, H), fill=tone)
            if rnd.random() < 0.3:
                d.rectangle((x + w * 0.45, top - 70, x + w * 0.48, top), fill=tone)
                d.ellipse((x + w * 0.465 - 6, top - 78, x + w * 0.465 + 6, top - 66), fill="#FF4A4A")
            s = 13 + layer * 4
            for yy in np.arange(top + 14, H, s * 1.5):
                for xx in np.arange(x + 8, x + w - s, s * 1.25):
                    if rnd.random() < lit:
                        d.rectangle((xx, yy, xx + s * 0.7, yy + s * 0.85), fill=rnd.choice(("#FFD890", "#FFC268", "#FFE9C0", "#9ED8FF", "#FFB050")))
            x += w + rnd.uniform(0, 26)
        im = im.filter(ImageFilter.GaussianBlur(5 - layer))
    discs(im, 90, (0, 800, W, 1380), (10, 26), ["#FFB25A", "#FF7A4A", "#FFE0A0", "#6AC8FF", "#FF5A9A"], 4, (60, 150))
    return im


def sunset() -> Image.Image:
    """The sea with the sun going down."""
    W, H = 2400, 1400
    im = vgrad(W, H, [(0, "#3A4A8A"), (0.22, "#9A5A8E"), (0.42, "#F08A5A"), (0.535, "#FFD27A"), (0.54, "#D8784A"), (0.62, "#8A4A62"), (1, "#22304E")])
    d = ImageDraw.Draw(im)
    hy = int(H * 0.538)
    rnd = random.Random(5)
    for i in range(16):  # clouds, lit from below
        x, y, w = rnd.uniform(0, W), rnd.uniform(H * 0.16, H * 0.46), rnd.uniform(240, 760)
        for k in range(8):
            q = rnd.uniform(-0.5, 0.5)
            d.ellipse((x + q * w - w * 0.16, y - 13 + k * 2, x + q * w + w * 0.16, y + 12 + k * 2), fill=rnd.choice(("#FFB27A", "#F7936A", "#C86A7A", "#FFC890")))
    im = im.filter(ImageFilter.GaussianBlur(7))
    d = ImageDraw.Draw(im)
    sx = W * 0.5
    d.pieslice((sx - 105, hy - 112, sx + 105, hy + 98), 180, 360, fill="#FFF3C8")
    for k in range(420):  # the glitter on the water
        t = rnd.random() ** 0.7
        y = hy + 4 + t * (H - hy)
        w = 14 + 120 * t * rnd.random()
        x = sx + rnd.gauss(0, 1) * (60 + 420 * t)
        d.rounded_rectangle((x - w, y, x + w, y + 2 + 5 * t), 3, fill=rnd.choice(("#FFE0A0", "#FFC070", "#F59A60", "#E8806A")))
    return im.filter(ImageFilter.GaussianBlur(1.6))


def snow() -> Image.Image:
    """Out of the cabin's window: firs in the snow, the blue hour."""
    W, H = 1400, 1400
    im = vgrad(W, H, [(0, "#1B2E58"), (0.5, "#4468A0"), (0.75, "#9DB6D8"), (1, "#C8D8EE")])
    d = ImageDraw.Draw(im)
    rnd = random.Random(8)
    for layer, (tone, tip, base, h) in enumerate((("#5A7CAE", "#A8C0E0", 980, 420), ("#2E4C78", "#C4D6EE", 1080, 620), ("#142A4A", "#E2ECF8", 1240, 860))):
        for i in range(9 - layer * 2):
            x, hh = rnd.uniform(-60, W + 60), h * rnd.uniform(0.7, 1.15)
            for k in range(7):
                y = base - hh + hh * k / 7
                w = hh * 0.09 * (1 + k)
                d.polygon([(x, y - hh * 0.10), (x - w, y + hh * 0.14), (x + w, y + hh * 0.14)], fill=tone)
                d.polygon([(x, y - hh * 0.10), (x - w * 0.8, y + hh * 0.08), (x - w * 0.2, y + hh * 0.05), (x + w * 0.3, y + hh * 0.09), (x + w * 0.5, y + hh * 0.04)], fill=tip)
        d.polygon([(0, H), (0, base)] + [(q, base + 24 * math.sin(q / 170 + layer)) for q in range(0, W + 1, 20)] + [(W, H)], fill=tip)
        im = im.filter(ImageFilter.GaussianBlur(4 - layer))
        d = ImageDraw.Draw(im)
    for _ in range(420):
        x, y, r = rnd.uniform(0, W), rnd.uniform(0, H), rnd.uniform(2, 7)
        d.ellipse((x - r, y - r, x + r, y + r), fill="#F4F8FF")
    return im.filter(ImageFilter.GaussianBlur(7))


def night_sky() -> Image.Image:
    """Stars over a field, with the last light along the ground."""
    W, H = 3200, 1800
    a = np.asarray(vgrad(W, H, [(0, "#050A1E"), (0.45, "#12204A"), (0.74, "#2E3F78"), (0.90, "#7A5A82"), (1, "#D8826A")])).astype(np.float32)
    g = np.random.default_rng(3)
    n = np.zeros((H, W), np.float32)
    for k in (8, 16, 32, 64):
        n += np.asarray(Image.fromarray(g.random((H // (1600 // k) + 2, W // (1600 // k) + 2)).astype(np.float32)).resize((W, H), Image.Resampling.BICUBIC)) / k
    n = (n - n.min()) / (n.max() - n.min())
    y, x = np.mgrid[0:H, 0:W].astype(np.float32)
    band = np.exp(-(((y - (H * 0.62 - x * 0.28)) / 260) ** 2))  # the Milky Way
    a += (band * n ** 1.6)[..., None] * np.array([70, 78, 120], np.float32)
    im = Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGB")
    d = ImageDraw.Draw(im)
    rnd = random.Random(9)
    for _ in range(1500):
        sx, sy = rnd.uniform(0, W), rnd.uniform(0, H * 0.86)
        r = rnd.choice((1.2, 1.2, 1.2, 1.6, 1.6, 2.2, 3.4))
        d.ellipse((sx - r, sy - r, sx + r, sy + r), fill=rnd.choice(("#FFFFFF", "#CFE0FF", "#FFE8C8", "#9AB4E8")))
    return im


def planet() -> Image.Image:
    """A blue planet's edge from close by, its air glowing against the stars."""
    W, H = 2000, 2000
    y, x = np.mgrid[0:H, 0:W].astype(np.float32)
    cx, cy, R = W * 0.40, H * 1.28, H * 0.98
    r = np.hypot(x - cx, y - cy) / R
    g = np.random.default_rng(5)

    def noise(*ks: int) -> np.ndarray:
        n = np.zeros((H, W), np.float32)
        for k in ks:
            n += np.asarray(Image.fromarray(g.random((k + 3, k + 3)).astype(np.float32)).resize((W, H), Image.Resampling.BICUBIC)) / k
        return (n - n.min()) / (n.max() - n.min())

    land, cloud = noise(5, 11, 23, 47), noise(7, 15, 31, 63, 127)
    sea, earth = np.array([14, 62, 128], np.float32), np.array([86, 116, 66], np.float32)
    k = np.clip((land - 0.56) / 0.05, 0, 1)[..., None]
    c = sea + (earth - sea) * k
    w = np.clip((cloud - 0.52) / 0.22, 0, 1)[..., None]
    c = c + (np.array([240, 246, 252], np.float32) - c) * w * 0.9
    shade = np.clip(1.15 - 1.0 * ((x - cx) / R * -0.75 + 0.45), 0.10, 1.2)[..., None]
    inside = np.clip((1 - r) * R / 2, 0, 1)[..., None]
    limb = np.exp(-np.maximum(0, 1 - r) / 0.05)[..., None] * inside
    out = np.array([3, 5, 14], np.float32) + np.exp(-np.maximum(0, r - 1) / 0.020)[..., None] * np.array([70, 150, 255], np.float32) * shade
    a = out * (1 - inside) + (c * shade + limb * np.array([80, 150, 235], np.float32) * shade) * inside
    im = Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGB")
    d = ImageDraw.Draw(im)
    rnd = random.Random(2)
    for _ in range(900):
        sx, sy = rnd.uniform(0, W), rnd.uniform(0, H)
        if math.hypot(sx - cx, sy - cy) > R * 1.04:
            q = rnd.choice((1.5, 1.5, 2.2, 3.2))
            d.ellipse((sx - q, sy - q, sx + q, sy + q), fill=rnd.choice(("#FFFFFF", "#CFE0FF", "#FFE8C8")))
    return im


def menu_board() -> Image.Image:
    im = Image.new("RGB", (700, 900), "#16181A")
    d = ImageDraw.Draw(im)
    words(d, (350, 90), "TODAY", 100, "#FFE2A8")
    d.rectangle((90, 160, 610, 166), fill="#E8573A")
    for i, (a, b) in enumerate((("Burger", "4.50"), ("Fries", "2.00"), ("Hot dog", "3.25"), ("Milkshake", "3.00"), ("Pie", "2.75"), ("Coffee", "1.00"))):
        y = 240 + i * 104
        words(d, (230, y), a, 62, "#F4EFE2", 500)
        words(d, (560, y), b, 58, "#7FD8D0", 500)
    return im


def poster_robot() -> Image.Image:
    im = vgrad(600, 850, [(0, "#F2C14E"), (0.6, "#E8573A"), (1, "#7A1F4A")])
    d = ImageDraw.Draw(im)
    for k in range(7):
        d.polygon([(300, 360)] + [(300 + 900 * math.cos(q), 360 + 900 * math.sin(q)) for q in (k * 0.9, k * 0.9 + 0.42)], fill="#F6D06A")
    d.rounded_rectangle((170, 230, 430, 430), 40, fill="#2E6E78")
    d.ellipse((215, 290, 285, 360), fill="#FFF3C8")
    d.ellipse((315, 290, 385, 360), fill="#FFF3C8")
    d.rounded_rectangle((240, 380, 360, 400), 8, fill="#FFF3C8")
    d.rounded_rectangle((140, 450, 460, 660), 36, fill="#1E4A54")
    words(d, (300, 755), "ROBOT SUMMER", 66, "#FFF3C8")
    return im


def game_box(title: str, a: str, b: str, ink: str) -> Image.Image:
    im = vgrad(900, 180, [(0, a), (1, b)])
    words(ImageDraw.Draw(im), (450, 94), title, 92, ink)
    return im


def marquee() -> Image.Image:
    im = vgrad(900, 300, [(0, "#5A1E8A"), (0.5, "#E83A7A"), (1, "#FF9A3A")])
    words(ImageDraw.Draw(im), (450, 156), "STAR HOPPER", 118, "#FFF6C8")
    return im


ART = {"poster_train": poster_train, "poster_moon": poster_moon, "poster_robot": poster_robot, "city": city, "sunset": sunset, "snow": snow,
       "night_sky": night_sky, "planet": planet, "menu_board": menu_board, "marquee": marquee,
       "box0": lambda: game_box("TREASURE ISLE", "#2E7A6A", "#1A4A44", "#FFE2A0"), "box1": lambda: game_box("GOLD RUSH", "#D8902E", "#8A4A16", "#FFF2D0"),
       "box2": lambda: game_box("NIGHT TRAIN", "#2E3E7A", "#161E44", "#FFD27A"), "box3": lambda: game_box("WORD SPREE", "#C83A34", "#7A1A1E", "#FFF2E0"),
       "box4": lambda: game_box("DEEDS & DICE", "#B8242A", "#6A1016", "#FFE6A0"), "box5": lambda: game_box("CASTLE KEEP", "#6A4A9A", "#34225A", "#F4E4FF")}  # fmt: skip


# ---- grading ----------------------------------------------------------------------------------------


def box(a: np.ndarray, r: int, axis: int) -> np.ndarray:
    if r < 1:
        return a
    n = a.shape[axis]
    pad = [(0, 0)] * a.ndim
    pad[axis] = (r + 1, r)
    c = np.cumsum(np.pad(a, pad, mode="edge"), axis=axis, dtype=np.float64)
    hi = np.take(c, np.arange(2 * r + 1, 2 * r + 1 + n), axis=axis)
    lo = np.take(c, np.arange(0, n), axis=axis)
    return ((hi - lo) / (2 * r + 1)).astype(np.float32)


def blur(a: np.ndarray, sigma: float) -> np.ndarray:
    r = max(1, round(sigma * 0.98))
    for _ in range(3):
        a = box(box(a, r, 0), r, 1)
    return a


def film(x: np.ndarray) -> np.ndarray:
    """Light to a picture: a toe, a long soft shoulder, bright colours going towards white."""

    def curve(v: np.ndarray) -> np.ndarray:
        v = np.maximum(v, 0) * 0.62
        return np.clip(v * (2.51 * v + 0.03) / (v * (2.43 * v + 0.59) + 0.14), 0, 1)

    x = np.maximum(x, 0).astype(np.float32)
    top = x.max(-1, keepdims=True) + 1e-6
    t = curve(top)
    keep = x / top * t  # the colour stays what it was...
    white = np.clip((top - 1.2) / 9.0, 0, 1) ** 0.6 * 0.82  # ...until it is so bright that it burns out
    keep = keep + (t - keep) * white
    return np.clip(0.65 * keep + 0.35 * curve(x), 0, 1)


def to_srgb(x: np.ndarray) -> np.ndarray:
    return np.where(x <= 0.0031308, x * 12.92, 1.055 * np.power(np.maximum(x, 1e-8), 1 / 2.4) - 0.055)


# room, screen: how bright each is taken. The 3DS's screens are dim, so nothing that matters is left in the dark.
LOOK = {"room": 1.45, "screen": 1.0, "bloom": 0.10, "vignette": 0.36, "lift": (0.0055, 0.0075, 0.0115), "warm": (1.0, 1.0, 1.0)}
LOOKS: dict[str, dict] = {
    "sunday": {"room": 1.0, "screen": 0.55, "vignette": 0.30, "bloom": 0.12},
    "loft": {"room": 1.35, "bloom": 0.14},
    "beach": {"room": 1.0, "screen": 0.6, "bloom": 0.14, "vignette": 0.30},
    "drive_in": {"room": 1.5, "bloom": 0.13},
    "orbit": {"room": 1.3, "bloom": 0.13},
}


def grade(room: np.ndarray, screen: np.ndarray, look: dict) -> tuple[np.ndarray, np.ndarray]:
    """The room alone, and what the screen's light adds, as pictures from 0 to 1 that add up to the whole."""
    h, w = room.shape[:2]
    s = w / 400
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    r = np.hypot((x / w - 0.5) * 1.0, (y / h - 0.52) * 0.85) / 0.66
    v = (1 - look["vignette"] * np.clip(r, 0, 1.2) ** 2.4)[..., None]

    def lens(a: np.ndarray) -> np.ndarray:
        a = a.astype(np.float32) * np.asarray(look["warm"], np.float32)
        hot = np.minimum(a, 12)
        g = 0.5 * blur(hot, 2.2 * s) + 0.3 * blur(hot, 8 * s) + 0.2 * blur(hot, 24 * s)
        return (a * (1 - look["bloom"]) + g * look["bloom"]) * v

    a, b = lens(room) * look["room"] + np.asarray(look["lift"], np.float32), lens(screen) * look["screen"]
    base, full = to_srgb(film(a)), to_srgb(film(a + b))
    return base, np.clip(full - base, 0, 1)


TABLE_LIGHT = {"sunday": 0.046, "beach": 0.046, "palace": 0.026, "diner": 0.040, "orbit": 0.034, "loft": 0.034, "game_night": 0.034, "drive_in": 0.034}


def tabletop(a: np.ndarray, light: float = 0.036) -> Image.Image:
    """The table under the bottom screen: always about as dark, so light words stand on any of them."""
    h, w = a.shape[:2]
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    v = 1 - 0.45 * np.clip(np.hypot(x / w - 0.5, (y / h - 0.45) * 0.9) / 0.62, 0, 1) ** 2
    a = a.astype(np.float32) * v[..., None]
    lum = float((a * (0.2627, 0.678, 0.0593)).sum(-1).mean())
    return small(to_srgb(film(a * (light / max(lum, 1e-5)))), (320, 240))


def small(a: np.ndarray, size=TOP) -> Image.Image:
    im = Image.fromarray((np.clip(a, 0, 1) * 255 + 0.5).astype(np.uint8), "RGB")
    return im.resize(size, Image.Resampling.LANCZOS) if im.size != size else im


# ---- making them ------------------------------------------------------------------------------------


def render(blender: str, rooms: list[str], views: str, scale: float, samples: int, work: Path) -> None:
    (work / "art2d").mkdir(parents=True, exist_ok=True)
    for n, fn in ART.items():
        if not (work / "art2d" / f"{n}.png").exists() or "--art" in sys.argv:
            fn().save(work / "art2d" / f"{n}.png")
    for f in ("rooms_kit.py", "rooms_places.py", "rooms_scene.py"):
        shutil.copyfile(HERE / f, work / f)
    tex = work / "tex"
    if not tex.exists():
        src = next((p for p in (Path.home() / ".sizzlefizz-tools" / "polyhaven", HERE / "tex") if p.exists()), None)
        if src:
            shutil.copytree(src, tex, ignore=lambda d, names: [n for n in names if n.endswith((".hdr", ".blend", "_nor_gl_1k.jpg", "_arm_1k.jpg", "_AO_1k.jpg"))])
    cmd = [blender, "-b", "--factory-startup", "--python-exit-code", "1", "--python", str(work / "rooms_scene.py"), "--", str(work), *rooms,
           "--views", views, "--scale", str(scale), "--samples", str(samples)]  # fmt: skip
    p = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
    print("\n".join(x for x in p.stdout.splitlines() if x.startswith(("ROOM", "Error", "Traceback", "  File"))))
    if p.returncode:
        print(p.stdout[-3000:], p.stderr[-2000:])
        raise SystemExit(1)


def props(blender: str, work: Path) -> None:
    out = work / "props"
    out.mkdir(parents=True, exist_ok=True)
    for f in ("rooms_kit.py", "props_scene.py"):
        shutil.copyfile(HERE / f, work / f)
    p = subprocess.run([blender, "-b", "--factory-startup", "--python-exit-code", "1", "--python", str(work / "props_scene.py"), "--", str(out)],
                       capture_output=True, text=True, errors="replace")  # fmt: skip
    if p.returncode:
        raise SystemExit(p.stdout[-2500:] + p.stderr[-1500:])
    for f in out.glob("*.png"):
        Image.open(f).save(HERE / "art" / f.name, optimize=True)
        print(f.name)


def main() -> None:
    a = sys.argv[1:]
    if "--props" in a:
        props(a[a.index("--props") + 1], Path(tempfile.gettempdir()) / "pnpprops" if "--work" not in a else Path(a[a.index("--work") + 1]))
        return

    def opt(name: str, default: str = "") -> str:
        return a[a.index(name) + 1] if name in a else default

    blender, views, look_dir = opt("--render"), opt("--views", "title,set,table"), opt("--look")
    skip = {blender, views, look_dir, opt("--work")}
    rooms = [x for x in a if not x.startswith("--") and x not in skip]
    draft = "--draft" in a
    OUT.mkdir(parents=True, exist_ok=True)
    work = Path(opt("--work", str(Path(tempfile.gettempdir()) / "pnprooms")))
    work.mkdir(parents=True, exist_ok=True)
    if blender:
        render(blender, rooms, views, 1.5 if draft else 2, 40 if draft else 170, work)
    names = rooms or [p.stem[:-6] for p in work.glob("*_title.json")]
    for n in names:
        look = {**LOOK, **LOOKS.get(n, {})}
        for view in views.split(","):
            if view == "table":
                im = tabletop(np.load(work / f"{n}_table_room.npy"), TABLE_LIGHT.get(n, 0.036))
                if look_dir:
                    im.save(Path(look_dir) / f"{n}_table.png")
                if not draft:
                    im.save(OUT / f"{n}_table.jpg", quality=95, subsampling=0, optimize=True)
                continue
            base, adds = grade(np.load(work / f"{n}_{view}_room.npy"), np.load(work / f"{n}_{view}_screen.npy"), look)
            rect = json.loads((work / f"{n}_{view}.json").read_text())["screen"]
            if view in ("title", "wide") and n == "movie_night" and not draft:  # for the banner, the README and the PC
                whole = small(np.clip(base + adds * (0.62, 0.92, 1.0), 0, 1), (base.shape[1], base.shape[0]))
                whole.save(HERE / "art" / f"{n}_{view}.png", optimize=True)
                (HERE / "art" / f"{n}_{view}.json").write_text(json.dumps([v * base.shape[0] / TOP[1] for v in rect]))
            if view == "wide":
                continue
            if look_dir:
                Path(look_dir).mkdir(parents=True, exist_ok=True)
                im = small(np.clip(base + adds, 0, 1), (1200, 720))
                d = ImageDraw.Draw(im)
                x, y, w, h = (v * 3 for v in rect)
                pic = vgrad(64, 64, [(0, "#2A6F86"), (0.5, "#E58A4A"), (1, "#3A2A4A")]).resize((round(w), round(h)))
                im.paste(pic, (round(x), round(y)))
                del d
                im.save(Path(look_dir) / f"{n}_{view}.png")
                small(base, TOP).save(Path(look_dir) / f"{n}_{view}_room.png")
                small(adds, TOP).save(Path(look_dir) / f"{n}_{view}_adds.png")
            if view == "title":  # far out of focus and darker: behind the cards
                s = base.shape[1] / 400
                soft = blur(np.clip(base + adds * 0.5, 0, 1).astype(np.float32), 8 * s) * 0.62
                if look_dir:
                    small(soft, (100, 60)).resize(TOP, Image.Resampling.BILINEAR).save(Path(look_dir) / f"{n}_soft.png")
                if not draft:
                    OUT.mkdir(parents=True, exist_ok=True)
                    small(soft, (100, 60)).save(OUT / f"{n}_soft.jpg", quality=95, subsampling=0, optimize=True)
            if not draft:
                OUT.mkdir(parents=True, exist_ok=True)
                small(base).save(OUT / f"{n}_{view}.jpg", quality=95, subsampling=0, optimize=True)
                small(adds).save(OUT / f"{n}_{view}_glow.jpg", quality=94, subsampling=0, optimize=True)


_ = ImageFilter
if __name__ == "__main__":
    main()
