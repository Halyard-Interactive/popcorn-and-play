"""App identity kit for the Soft apps: HOME Menu icon, banner, banner sound,
and the PC-side icons, all from one flat mark.

The Soft family look: a squircle (a superellipse, softer than a rounded
square) in the app's own two-colour gradient, with a white glyph whose corners
are rounded as much as its strokes. No gloss, rims or bevels. The wordmark is
"Soft" in a regular weight and the app's word in bold.

  icon    48x48, full bleed: the gradient fills the square and the HOME Menu
          frames it (the format has no transparency).
  banner  256x128 with transparency (4-bit alpha), floating over the HOME
          Menu: a dark translucent card holding the mark and the wordmark.
  sound   the banner chime: two soft sine partials.
  PC      icon.png and softtube.ico (the mark, transparent corners) and
          logo.svg (the same mark as a vector) for the dashboard and the tray.

Only `word`, `tagline`, the two colours, `glyph` and `note` change between apps.
Add a new app to APPS.

Run: python tools/brand/make_brand.py softtube [--preview out.png]
"""

from __future__ import annotations

import io
import math
import struct
import sys
import wave
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parents[2]
FONT = ROOT / "design" / "refract" / "fonts" / "HostGrotesk-Variable.woff2"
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
    tagline: str
    top: str  # gradient, top-left
    bottom: str  # gradient, bottom-right
    glyph: Callable[..., None]
    note: float  # chime root, Hz

    @property
    def name(self) -> str:
        return "Soft" + self.word


APPS = {
    "softtube": App("Tube", "YouTube for New 3DS", "#7A7F8B", "#3B3E46", glyph_play, 880.0),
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


# ---- 3DS icon and banner ---------------------------------------------------------------------------


def icon(app: App) -> Image.Image:
    """48x48, full bleed (no transparency in the format): the gradient and the glyph."""
    S = 48 * SS
    img = gradient(S, app.top, app.bottom)
    g = Image.new("L", (S, S), 0)
    app.glyph(ImageDraw.Draw(g), S * 0.98, S * 0.01, S * 0.01)
    sh = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    sh.putalpha(g.filter(ImageFilter.GaussianBlur(S * 0.025)).point(lambda v: int(v * 0.25)))
    img.alpha_composite(sh, (0, int(S * 0.014)))
    white = Image.new("RGBA", (S, S), (255, 255, 255, 0))
    white.putalpha(g)
    img.alpha_composite(white)
    return img.resize((48, 48), Image.Resampling.LANCZOS)


def soft_shadow(size: tuple[int, int], box: tuple, radius: float, blur: float, alpha: int) -> Image.Image:
    m = Image.new("L", size, 0)
    ImageDraw.Draw(m).rounded_rectangle(box, radius=radius, fill=alpha)
    out = Image.new("RGBA", size, (0, 0, 0, 0))
    out.putalpha(m.filter(ImageFilter.GaussianBlur(blur)))
    return out


def wordmark(app: App, d: ImageDraw.ImageDraw, x: float, baseline: float, size: float, color) -> float:
    regular, bold = font(450, size), font(760, size)
    d.text((x, baseline), "Soft", font=regular, fill=color, anchor="ls")
    w = d.textlength("Soft", font=regular)
    d.text((x + w, baseline), app.word, font=bold, fill=color, anchor="ls")
    return w + d.textlength(app.word, font=bold)


def banner(app: App) -> Image.Image:
    W, H = 256, 128
    canvas = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    x0, y0, x1, y1 = 14, 24, 242, 104
    canvas.alpha_composite(soft_shadow((W, H), (x0 + 2, y0 + 6, x1 - 2, y1 + 2), 24, 6, 120))
    card = Image.new("L", (W * SS, H * SS), 0)
    ImageDraw.Draw(card).rounded_rectangle((x0 * SS, y0 * SS, x1 * SS, y1 * SS), radius=24 * SS, fill=255)
    card = card.resize((W, H), Image.Resampling.LANCZOS)
    # Stored as RGBA4444: a flat fill on exact 4-bit levels (multiples of 17) avoids banding.
    fill = Image.new("RGBA", (W, H), (34, 34, 34, 221))
    fill.putalpha(Image.fromarray((np.asarray(card).astype(np.float32) * 221 / 255).astype(np.uint8)))
    canvas.alpha_composite(fill)
    d = ImageDraw.Draw(canvas)
    wordmark(app, d, x0 + 80, 63, 27, (240, 240, 240, 255))
    d.text((x0 + 81, 82), app.tagline, font=font(500, 12), fill=(196, 199, 210, 255), anchor="ls")
    canvas = round4(canvas)
    # Only the mark's gradient is dithered (flat areas would just get a dot pattern).
    canvas.alpha_composite(dither4(mark(app, 56)), (x0 + 12, y0 + 12))
    return round4(canvas)


BAYER4 = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]], np.float32) / 16 - 0.5


def dither4(img: Image.Image) -> Image.Image:
    """Onto the 16 levels the banner keeps, with an ordered dither: gradients stay smooth
    instead of stepping into bands."""
    a = np.asarray(img).astype(np.float32)
    h, w = a.shape[:2]
    t = np.tile(BAYER4, (h // 4 + 1, w // 4 + 1))[:h, :w, None]
    q = np.clip(np.floor(a / 17 + 0.5 + t), 0, 15) * 17
    q[..., 3] = np.clip(np.floor(a[..., 3] / 17 + 0.5), 0, 15) * 17  # alpha: plain rounding (edges stay clean)
    return Image.fromarray(q.astype(np.uint8), "RGBA")


def round4(img: Image.Image) -> Image.Image:
    a = np.asarray(img).astype(np.float32)
    return Image.fromarray((np.clip(np.floor(a / 17 + 0.5), 0, 15) * 17).astype(np.uint8), "RGBA")


def quantize_alpha4(img: Image.Image) -> Image.Image:
    """What the console shows: bannertool stores the banner as RGBA4444."""
    a = np.asarray(img).astype(np.int32)
    return Image.fromarray(((a // 17) * 17).astype(np.uint8), "RGBA")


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
    """Icon and banner over a light and a dark HOME Menu at 3x, plus the PC mark."""
    Z = 3
    sheet = Image.new("RGB", (40 + 48 * Z + 40 + 256 * Z + 40 + 256, 2 * (128 * Z + 60) + 20), (18, 18, 22))
    d = ImageDraw.Draw(sheet)
    label = font(600, 16)
    for row, (name, bg) in enumerate([("Light HOME Menu", (232, 234, 238)), ("Dark HOME Menu", (30, 31, 36))]):
        y = 20 + row * (128 * Z + 60)
        d.text((20, y), name, font=label, fill=(200, 200, 210))
        sheet.paste(icon(app).convert("RGB").resize((48 * Z, 48 * Z), Image.Resampling.NEAREST), (20, y + 30))
        bn = quantize_alpha4(banner(app)).resize((256 * Z, 128 * Z), Image.Resampling.NEAREST)
        bgimg = Image.new("RGBA", bn.size, bg + (255,))
        bgimg.alpha_composite(bn)
        sheet.paste(bgimg.convert("RGB"), (20 + 48 * Z + 40, y + 30))
    big = mark(app, 256)
    sheet.paste(big, (sheet.width - 256 - 20, 50), big)
    sheet.save(out)


def main() -> None:
    args = sys.argv[1:]
    name = args[0] if args and not args[0].startswith("--") else "softtube"
    app = APPS[name]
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
    web = ROOT / "server" / "ctrtube" / "web"
    if web.parent.exists():
        web.mkdir(exist_ok=True)
        big = mark(app, 256)
        big.resize((128, 128), Image.Resampling.LANCZOS).save(web / "icon.png")
        big.save(web / "softtube.ico", sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
        (web / "logo.svg").write_text(svg(app), encoding="utf-8")
        print(f"{app.name}: PC icons and logo.svg -> {web.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
