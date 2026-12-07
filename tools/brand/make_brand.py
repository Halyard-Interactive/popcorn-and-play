"""Popcorn & Play's identity kit: HOME Menu icon, banner and banner sound, and the PC-side icons.

  icon    48x48, full bleed: a soft little television with the play glyph on its screen, on teal.
          Like the other 3DS apps here: one rendered object on one strong colour.
  banner  256x128, full bleed: the same television on a sideboard in the evening, with popcorn and a
          lamp, under the Popcorn & Play lettering.
  sound   the banner chime: two soft sine partials.
  PC      icon.png and popcornplay.ico (a flat squircle with the play glyph, transparent corners) and
          logo.svg (the same mark as a vector) for the dashboard and the tray.

The two pictures are 3D renders kept in tools/brand/art (tools/brand/tv_scene.py models them, Blender),
so a normal build only puts them together. --render makes them again.

Run: python tools/brand/make_brand.py softtube [--preview out.png] [--render <blender.exe>]
"""

from __future__ import annotations

import io
import math
import struct
import subprocess
import sys
import tempfile
import wave
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parents[2]
FONT = ROOT / "design" / "refract" / "fonts" / "HostGrotesk-Variable.woff2"
ART = Path(__file__).resolve().parent / "art"
SS = 8  # supersampling
SQUIRCLE_N = 4.6  # superellipse exponent: 2 is a circle, higher is squarer


def font(weight: int, size: float) -> ImageFont.FreeTypeFont:
    from fontTools.ttLib import TTFont
    from fontTools.varLib import instancer

    f = instancer.instantiateVariableFont(TTFont(FONT), {"wght": weight})
    f.flavor = None
    buf = io.BytesIO()
    f.save(buf)
    buf.seek(0)
    return ImageFont.truetype(buf, size=size, layout_engine=ImageFont.Layout.BASIC)


def hexrgb(h: str) -> tuple[int, int, int]:
    h = h.lstrip("#")
    return int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16)


# ---- shapes (unit square, 0..1) -----------------------------------------------------------------


def squircle_points(n: int = 256, exp: float = SQUIRCLE_N) -> list[tuple[float, float]]:
    pts = []
    for i in range(n):
        t = 2 * math.pi * i / n
        c, s = math.cos(t), math.sin(t)
        x = 0.5 + 0.5 * math.copysign(abs(c) ** (2 / exp), c)
        y = 0.5 + 0.5 * math.copysign(abs(s) ** (2 / exp), s)
        pts.append((x, y))
    return pts


def play_points(n_arc: int = 12) -> list[tuple[float, float]]:
    """A play triangle with soft corners, optically centred (shifted right a little)."""
    tri = [(0.36, 0.245), (0.785, 0.5), (0.36, 0.755)]
    r = 0.085
    out = []
    for i, (px, py) in enumerate(tri):
        ax, ay = tri[i - 1]
        bx, by = tri[(i + 1) % 3]
        # unit vectors to the neighbours
        ux, uy = ax - px, ay - py
        vx, vy = bx - px, by - py
        lu, lv = math.hypot(ux, uy), math.hypot(vx, vy)
        ux, uy, vx, vy = ux / lu, uy / lu, vx / lv, vy / lv
        half = math.acos(max(-1, min(1, ux * vx + uy * vy))) / 2
        d = r / math.tan(half)  # from the corner to where the arc meets each side
        bx_, by_ = ux + vx, uy + vy
        lb = math.hypot(bx_, by_)
        cx, cy = px + bx_ / lb * (r / math.sin(half)), py + by_ / lb * (r / math.sin(half))
        p1 = (px + ux * d, py + uy * d)
        p2 = (px + vx * d, py + vy * d)
        a1 = math.atan2(p1[1] - cy, p1[0] - cx)
        a2 = math.atan2(p2[1] - cy, p2[0] - cx)
        while a2 - a1 > math.pi:
            a2 -= 2 * math.pi
        while a1 - a2 > math.pi:
            a2 += 2 * math.pi
        for k in range(n_arc + 1):
            a = a1 + (a2 - a1) * k / n_arc
            out.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return out


def glyph_play(d: ImageDraw.ImageDraw, s: float, ox: float = 0, oy: float = 0) -> None:
    d.polygon([(ox + x * s, oy + y * s) for x, y in play_points()], fill=255)


@dataclass
class App:
    word: str  # the app's word after "Soft"
    top: str  # gradient, top-left
    bottom: str  # gradient, bottom-right
    glyph: Callable[..., None]
    note: float  # chime root, Hz

    @property
    def name(self) -> str:
        return "Soft" + self.word


APPS = {
    "softtube": App("Tube", "#7A7F8B", "#3B3E46", glyph_play, 880.0),
}


# ---- the mark -----------------------------------------------------------------------------------


def gradient(size: int, top: str, bottom: str) -> Image.Image:
    """Diagonal gradient, top-left to bottom-right, with a soft light from the top."""
    a, b = np.array(hexrgb(top), np.float32), np.array(hexrgb(bottom), np.float32)
    y, x = np.mgrid[0:size, 0:size].astype(np.float32) / max(1, size - 1)
    t = np.clip(x * 0.35 + y * 0.65, 0, 1)[..., None]
    rgb = a + (b - a) * t
    light = np.clip(1 - y * 1.6, 0, 1)[..., None] * 18  # a little lift at the top, no gloss
    rgb = np.clip(rgb + light, 0, 255)
    alpha = np.full((size, size, 1), 255, np.float32)
    return Image.fromarray(np.concatenate([rgb, alpha], axis=2).astype(np.uint8), "RGBA")


def mask(points: list[tuple[float, float]], size: int) -> Image.Image:
    S = size * SS
    m = Image.new("L", (S, S), 0)
    ImageDraw.Draw(m).polygon([(x * S, y * S) for x, y in points], fill=255)
    return m.resize((size, size), Image.Resampling.LANCZOS)


def glyph_mask(app: App, size: int, scale: float = 1.0) -> Image.Image:
    S = size * SS
    g = Image.new("L", (S, S), 0)
    off = S * (1 - scale) / 2
    app.glyph(ImageDraw.Draw(g), S * scale, off, off)
    return g.resize((size, size), Image.Resampling.LANCZOS)


def mark(app: App, size: int, shadow: bool = True) -> Image.Image:
    """The squircle in the app's gradient, with the white glyph (transparent outside)."""
    img = gradient(size, app.top, app.bottom)
    img.putalpha(mask(squircle_points(), size))
    if shadow:  # the glyph sits a hair above the colour
        g = glyph_mask(app, size)
        sh = Image.new("RGBA", (size, size), (0, 0, 0, 0))
        sh.putalpha(g.filter(ImageFilter.GaussianBlur(size * 0.025)).point(lambda v: int(v * 0.22)))
        img.alpha_composite(sh, (0, max(1, int(size * 0.012))))
    white = Image.new("RGBA", (size, size), (255, 255, 255, 0))
    white.putalpha(glyph_mask(app, size))
    img.alpha_composite(white)
    return img


def svg(app: App) -> str:
    sq = " ".join(f"{x * 100:.2f},{y * 100:.2f}" for x, y in squircle_points(128))
    pl = " ".join(f"{x * 100:.2f},{y * 100:.2f}" for x, y in play_points(8))
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100">'
            f'<defs><linearGradient id="g" x1="0" y1="0" x2="0.55" y2="1">'
            f'<stop offset="0" stop-color="{app.top}"/><stop offset="1" stop-color="{app.bottom}"/>'
            f'</linearGradient></defs><polygon points="{sq}" fill="url(#g)"/>'
            f'<polygon points="{pl}" fill="#fff"/></svg>\n')  # fmt: skip


# ---- the television (tools/brand/tv_scene.py) ------------------------------------------------------


def tv_picture(app: App, size: int = 1024) -> Image.Image:
    """What's on the television: the play glyph glowing on a deep blue-green picture with faint lines."""
    w, h = size, int(size * 0.82)
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    u, v = x / w - 0.5, y / h - 0.5
    d = np.sqrt((u * 1.05) ** 2 + (v * 1.15) ** 2)
    mid, edge = np.array(hexrgb("#1FA7A6"), np.float32), np.array(hexrgb("#07303F"), np.float32)
    rgb = mid + (edge - mid) * np.clip(d / 0.62, 0, 1)[..., None] ** 1.1
    rgb *= (0.955 + 0.045 * np.cos(y / h * math.pi * 2 * 60))[..., None]
    img = Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8), "RGB").convert("RGBA")
    s = h * 1.12
    g = Image.new("L", (w, h), 0)
    app.glyph(ImageDraw.Draw(g), s, (w - s) / 2 - s * 0.018, (h - s) / 2)
    for blur, a in ((0.09, 0.55), (0.03, 0.5)):
        glow = Image.new("RGBA", (w, h), hexrgb("#BFFFF4") + (0,))
        glow.putalpha(g.filter(ImageFilter.GaussianBlur(h * blur)).point(lambda k, a=a: int(k * a)))
        img.alpha_composite(glow)
    white = Image.new("RGBA", (w, h), hexrgb("#FFFDF4") + (0,))
    white.putalpha(g.filter(ImageFilter.GaussianBlur(1.2)))
    img.alpha_composite(white)
    return img.convert("RGB")


# ---- 3DS icon and banner ---------------------------------------------------------------------------


def render_art(app: App, blender: str) -> None:
    """Make tools/brand/art again. Blender works in a short temporary folder (Windows' path limit)."""
    with tempfile.TemporaryDirectory(prefix="tv") as tmp:
        tv_picture(app).save(Path(tmp) / "screen.png")
        scene = Path(tmp) / "tv_scene.py"
        scene.write_bytes((Path(__file__).parent / "tv_scene.py").read_bytes())
        subprocess.run([blender, "-b", "--factory-startup", "--python-exit-code", "1", "--python", str(scene), "--",
                        str(Path(tmp) / "screen.png"), tmp], check=True, stdout=subprocess.DEVNULL)  # fmt: skip
        ART.mkdir(exist_ok=True)
        for name in ("tv_banner.png", "tv_icon.png"):
            Image.open(Path(tmp) / name).save(ART / name, optimize=True)


TEAL_LIGHT, TEAL, TEAL_DEEP = "#2FB5AC", "#17877F", "#0B4F50"


def icon(app: App) -> Image.Image:
    """48x48, full bleed (no transparency in the format)."""
    S = 48 * SS
    y, x = np.mgrid[0:S, 0:S].astype(np.float32) / S
    d = np.clip(np.hypot(x - 0.42, y - 0.36) / 0.85, 0, 1)[..., None]
    a, b, c = (np.array(hexrgb(h), np.float32) for h in (TEAL_LIGHT, TEAL, TEAL_DEEP))
    rgb = np.where(d < 0.55, a + (b - a) * (d / 0.55), b + (c - b) * ((d - 0.55) / 0.45))
    img = Image.fromarray(rgb.astype(np.uint8), "RGB").convert("RGBA")
    tv = Image.open(ART / "tv_icon.png").convert("RGBA")
    tv = tv.crop(tv.getchannel("A").point(lambda v: 255 if v > 8 else 0).getbbox())
    k = min(43.5 * SS / tv.width, 43.5 * SS / tv.height)
    tv = tv.resize((round(tv.width * k), round(tv.height * k)), Image.Resampling.LANCZOS)
    px, py = (S - tv.width) // 2, (S - tv.height) // 2
    sh = Image.new("L", (S, S), 0)
    sh.paste(tv.getchannel("A"), (px + int(0.6 * SS), py + int(1.4 * SS)))
    shadow = Image.new("RGBA", (S, S), hexrgb("#04282B") + (0,))
    shadow.putalpha(sh.filter(ImageFilter.GaussianBlur(1.5 * SS)).point(lambda v: int(v * 0.6)))
    img.alpha_composite(shadow)
    img.alpha_composite(tv, (px, py))
    small = img.convert("RGB").resize((48, 48), Image.Resampling.LANCZOS)
    return small.filter(ImageFilter.UnsharpMask(0.6, 55, 0))


def lettering(app: App, size: float, scale: int) -> Image.Image:
    """The name for the banner: cream "Soft", orange "Tube", one dark outline with a little depth."""
    f = font(800, size * scale)
    probe = ImageDraw.Draw(Image.new("L", (8, 8)))
    w1, w2 = probe.textlength("Soft", font=f) + 0.03 * size * scale, probe.textlength(app.word, font=f)
    pad = int(8 * scale)
    W, H = int(w1 + w2) + 2 * pad, int(size * 1.05 * scale) + 2 * pad
    base = pad + int(size * 0.80 * scale)
    parts = [("Soft", pad, "#FFFDF6", "#FFE6BE"), (app.word, pad + w1, "#FFB347", "#F0641E")]

    def text_mask(text: str, x: float, stroke: float = 0) -> Image.Image:
        m = Image.new("L", (W, H), 0)
        ImageDraw.Draw(m).text((x, base), text, font=f, fill=255, anchor="ls", stroke_width=round(stroke * scale))
        return m

    out = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    line = Image.new("L", (W, H), 0)
    for text, x, *_ in parts:
        line = ImageChops.lighter(line, text_mask(text, x, 2.3))
    deep = line
    for dy in range(1, int(2.0 * scale) + 1):  # the outline, drawn downwards: its thickness
        deep = ImageChops.lighter(deep, ImageChops.offset(line, 0, dy))
    soft = Image.new("RGBA", (W, H), hexrgb("#02191C") + (0,))
    soft.putalpha(ImageChops.offset(deep, 0, int(1.2 * scale)).filter(ImageFilter.GaussianBlur(2.4 * scale)).point(lambda v: int(v * 0.6)))
    out.alpha_composite(soft)
    ink = Image.new("RGBA", (W, H), hexrgb("#06282C") + (0,))
    ink.putalpha(deep)
    out.alpha_composite(ink)
    ramp = np.clip((np.arange(H, dtype=np.float32) - (base - size * 0.72 * scale)) / (size * 0.74 * scale), 0, 1)[:, None, None]
    for text, x, top, bottom in parts:
        a, b = np.array(hexrgb(top), np.float32), np.array(hexrgb(bottom), np.float32)
        fill = Image.fromarray(np.broadcast_to(a + (b - a) * ramp, (H, W, 3)).astype(np.uint8), "RGB").convert("RGBA")
        fill.putalpha(text_mask(text, x))
        out.alpha_composite(fill)
    return out


def banner_full(app: App, k: int = 4) -> Image.Image:
    """The banner at k times its size (k up to 4 keeps the render's detail)."""
    img = Image.open(ART / "tv_banner.png").convert("RGB").resize((256 * k, 128 * k), Image.Resampling.LANCZOS).convert("RGBA")
    name = lettering(app, 41, k)
    img.alpha_composite(name, ((img.width - name.width) // 2, round(-3.5 * k)))
    return img.convert("RGB")


def banner(app: App) -> Image.Image:
    """256x128. The console keeps 16 levels a colour: the error is spread so the wall stays smooth."""
    img = banner_full(app).resize((256, 128), Image.Resampling.LANCZOS).filter(ImageFilter.UnsharpMask(0.6, 35, 0))
    return diffuse4(img).convert("RGBA")


def diffuse4(img: Image.Image) -> Image.Image:
    """Onto 16 levels a channel with Floyd-Steinberg, alternate rows in opposite directions."""
    a = np.asarray(img).astype(np.float32) / 17
    h, w = a.shape[:2]
    for y in range(h):
        step = 1 if y % 2 == 0 else -1
        for x in range(w)[::step]:
            old = a[y, x].copy()
            new = np.clip(np.floor(old + 0.5), 0, 15)
            a[y, x] = new
            e = old - new
            for dx, dy, f in ((step, 0, 7 / 16), (-step, 1, 3 / 16), (0, 1, 5 / 16), (step, 1, 1 / 16)):
                if 0 <= x + dx < w and y + dy < h:
                    a[y + dy, x + dx] += e * f
    return Image.fromarray((a * 17).astype(np.uint8), "RGB")


# ---- chime ----------------------------------------------------------------------------------------


def chime(app: App, path: Path) -> None:
    rate, secs = 32000, 1.1
    f1, f2 = app.note, app.note * 1.5
    frames = bytearray()
    for i in range(int(rate * secs)):
        t = i / rate
        attack = min(1.0, t / 0.004)
        e1 = attack * math.exp(-4.5 * t)
        e2 = (min(1.0, max(0.0, (t - 0.07) / 0.004))) * math.exp(-5.5 * max(0.0, t - 0.07))
        v = 0.16 * e1 * math.sin(2 * math.pi * f1 * t) + 0.11 * e2 * math.sin(2 * math.pi * f2 * t)
        v += 0.03 * e1 * math.sin(2 * math.pi * f1 * 2.01 * t)
        frames += struct.pack("<h", int(max(-1.0, min(1.0, v)) * 32767))
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(rate)
        wf.writeframes(bytes(frames))


# ---- preview --------------------------------------------------------------------------------------


def preview(app: App, out: Path) -> None:
    """The icon and the banner as the console gets them, 4x, with the real sizes beside them."""
    Z = 4
    ic, bn = icon(app), banner(app).convert("RGB")
    sheet = Image.new("RGB", (256 * Z + 48 * Z + 60, 128 * Z + 40), (226, 228, 232))
    sheet.paste(bn.resize((256 * Z, 128 * Z), Image.Resampling.BICUBIC), (20, 20))
    sheet.paste(ic.resize((48 * Z, 48 * Z), Image.Resampling.BICUBIC), (256 * Z + 40, 20))
    sheet.paste(ic, (256 * Z + 40, 48 * Z + 40))
    sheet.save(out)


def main() -> None:
    args = sys.argv[1:]
    name = args[0] if args and not args[0].startswith("--") else "softtube"
    app = APPS[name]
    if "--render" in args:
        render_art(app, args[args.index("--render") + 1])
        print("rendered -> tools/brand/art")
    if "--preview" in args:
        preview(app, Path(args[args.index("--preview") + 1]))
        print("preview written")
        return
    out = ROOT / "client" / "meta"
    out.mkdir(parents=True, exist_ok=True)
    icon(app).convert("RGB").save(out / "icon.png")  # no alpha: the format has none
    banner(app).save(out / "banner.png")
    chime(app, out / "banner.wav")
    print(f"{app.name}: icon, banner and chime -> {out.relative_to(ROOT)}")
    web = ROOT / "server" / "popcornplay" / "web"
    if web.parent.exists():
        web.mkdir(exist_ok=True)
        big = mark(app, 256)
        big.resize((128, 128), Image.Resampling.LANCZOS).save(web / "icon.png")
        big.save(web / "popcornplay.ico", sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
        (web / "logo.svg").write_text(svg(app), encoding="utf-8")
        print(f"{app.name}: PC icons and logo.svg -> {web.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
