"""Popcorn & Play's pictures, put together from the 3D renders in tools/brand/art.

  HOME Menu  icon.png (48x48), banner.png (256x128) and banner.wav in client/meta
  PC         icon.png, popcornplay.ico and hero.jpg in server/popcornplay/web, for the tray and dashboard
  the app    client/gfx/pics/*.png and the .t3s lists that turn them into textures: the title screen and
             its opening, the room, the television videos are shown on, the walnut table, the curtain

The renders come from tools/brand/tv_scene.py (Blender), so a normal build only puts them together.
--render makes them again.

Run: python tools/brand/make_brand.py [--preview out.png] [--render <blender.exe> [jobs]]
"""

from __future__ import annotations

import math
import subprocess
import sys
import tempfile
import wave
from pathlib import Path

import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parents[2]
FONT = ROOT / "design" / "fredoka" / "Fredoka-Variable.ttf"
ART = Path(__file__).resolve().parent / "art"
PICS = ROOT / "client" / "gfx" / "pics"
SS = 8  # supersampling
NAME = ("Popcorn", "&", "Play")


def font(px: float, weight: int = 700) -> ImageFont.FreeTypeFont:
    f = ImageFont.truetype(str(FONT), px)
    f.set_variation_by_axes([weight, 100])
    return f


def hexrgb(h: str) -> tuple[int, int, int]:
    h = h.lstrip("#")
    return int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16)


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


# ---- the television (tools/brand/tv_scene.py) ------------------------------------------------------


def tv_picture(size: int = 1024) -> Image.Image:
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
    glyph_play(ImageDraw.Draw(g), s, (w - s) / 2 - s * 0.018, (h - s) / 2)
    for blur, a in ((0.09, 0.55), (0.03, 0.5)):
        glow = Image.new("RGBA", (w, h), hexrgb("#BFFFF4") + (0,))
        glow.putalpha(g.filter(ImageFilter.GaussianBlur(h * blur)).point(lambda k, a=a: int(k * a)))
        img.alpha_composite(glow)
    white = Image.new("RGBA", (w, h), hexrgb("#FFFDF4") + (0,))
    white.putalpha(g.filter(ImageFilter.GaussianBlur(1.2)))
    img.alpha_composite(white)
    return img.convert("RGB")


# ---- 3DS icon and banner ---------------------------------------------------------------------------


def render_art(blender: str, jobs: list[str]) -> None:
    """Make tools/brand/art again. Blender works in a short temporary folder (Windows' path limit)."""
    with tempfile.TemporaryDirectory(prefix="tv") as tmp:
        tv_picture().save(Path(tmp) / "screen.png")
        scene = Path(tmp) / "tv_scene.py"
        scene.write_bytes((Path(__file__).parent / "tv_scene.py").read_bytes())
        subprocess.run([blender, "-b", "--factory-startup", "--python-exit-code", "1", "--python", str(scene), "--",
                        str(Path(tmp) / "screen.png"), tmp, *jobs], check=True, stdout=subprocess.DEVNULL)  # fmt: skip
        ART.mkdir(exist_ok=True)
        for p in Path(tmp).glob("*.png"):
            if p.name != "screen.png":
                keep_art(p)


def keep_art(p: Path) -> None:
    im = Image.open(p)
    if p.name.startswith("title_fill") and p.name != "title_fill0.png":
        im = im.convert("RGB").crop(tuple(3 * v for v in FILL_BOX))  # only the bucket changes
    elif p.name in ("title_dark.png", "title_fill0.png", "title_on.png", "set_room.png", "wood.png", "wide.png"):
        im = im.convert("RGB")
    im.save(ART / p.name, optimize=True)


TEAL_LIGHT, TEAL, TEAL_DEEP = "#2FB5AC", "#17877F", "#0B4F50"


def tile(size: int) -> Image.Image:
    """The television on teal, square, `size` pixels (drawn larger and filtered down)."""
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
    return img.convert("RGB").resize((size, size), Image.Resampling.LANCZOS)


def icon() -> Image.Image:
    """48x48, full bleed (no transparency in the format)."""
    return tile(48).filter(ImageFilter.UnsharpMask(0.6, 55, 0))


def pc_icon(size: int) -> Image.Image:
    """The same on a rounded tile, for Windows."""
    img = tile(384).resize((size * 4, size * 4), Image.Resampling.LANCZOS).convert("RGBA")
    m = Image.new("L", img.size, 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, size * 4 - 1, size * 4 - 1), radius=size * 4 * 0.22, fill=255)
    img.putalpha(m)
    return img.resize((size, size), Image.Resampling.LANCZOS)


def lettering(size: float, scale: float) -> Image.Image:
    """The name: red letters with a cream edge and a gold "&", like the sister apps' names."""
    k = scale
    f, small = font(size * k), font(size * 0.86 * k)
    probe = ImageDraw.Draw(Image.new("L", (8, 8)))
    parts = [(NAME[0], f), (NAME[1], small), (NAME[2], f)]
    gap, pad = size * 0.20 * k, int(size * 0.24 * k)
    ws = [probe.textlength(t, font=ff) for t, ff in parts]
    W, H = int(sum(ws) + 2 * gap) + 2 * pad, int(size * 1.30 * k) + 2 * pad
    base = pad + int(size * 0.84 * k)
    xs = [pad, pad + ws[0] + gap, pad + ws[0] + ws[1] + 2 * gap]

    def letters(i: int, stroke: float = 0) -> Image.Image:
        m = Image.new("L", (W, H), 0)
        y = base - (size * 0.02 * k if i == 1 else 0)
        ImageDraw.Draw(m).text((xs[i], y), parts[i][0], font=parts[i][1], fill=255, anchor="ls", stroke_width=round(stroke * k))
        return m

    def union(stroke: float) -> Image.Image:
        u = Image.new("L", (W, H), 0)
        for i in range(3):
            u = ImageChops.lighter(u, letters(i, stroke))
        return u

    out = Image.new("RGBA", (W, H), (0, 0, 0, 0))

    def flat(m: Image.Image, colour: str, a: int = 255) -> None:
        im = Image.new("RGBA", (W, H), hexrgb(colour) + (0,))
        im.putalpha(m.point(lambda v: v * a // 255))
        out.alpha_composite(im)

    edge = union(size * 0.105)
    deep = edge
    for dy in range(1, int(size * 0.055 * k) + 1):  # the dark edge, drawn downwards: its thickness
        deep = ImageChops.lighter(deep, ImageChops.offset(edge, 0, dy))
    flat(ImageChops.offset(deep, 0, int(size * 0.04 * k)).filter(ImageFilter.GaussianBlur(size * 0.07 * k)), "#04181A", 150)
    flat(deep, "#4A0E10")
    flat(union(size * 0.060), "#FFF8E8")
    ramp = np.clip((np.arange(H, dtype=np.float32) - (base - size * 0.72 * k)) / (size * 0.80 * k), 0, 1)[:, None, None]
    for i in range(3):
        a, b = (np.array(hexrgb(c), np.float32) for c in (("#FFD75A", "#F09A1C") if i == 1 else ("#F2493A", "#B81218")))
        fill = Image.fromarray(np.broadcast_to(a + (b - a) * ramp, (H, W, 3)).astype(np.uint8), "RGB").convert("RGBA")
        m = letters(i)
        fill.putalpha(m)
        out.alpha_composite(fill)
        shine = ImageChops.subtract(m, ImageChops.offset(m, 0, int(size * 0.045 * k)))
        flat(shine.filter(ImageFilter.GaussianBlur(size * 0.010 * k)), "#FFFFFF", 120)
    return out


def hero() -> Image.Image:
    """The wide scene with the name over it, 1920x720 (the README, the PC's dashboard)."""
    img = Image.open(ART / "wide.png").convert("RGBA")
    name = lettering(44, 3.1)
    img.alpha_composite(name, ((img.width - name.width) // 2, 14))
    return img.convert("RGB")


def banner_full(k: int = 4) -> Image.Image:
    """The banner at k times its size (k up to 4 keeps the render's detail)."""
    img = Image.open(ART / "tv_banner.png").convert("RGB").resize((256 * k, 128 * k), Image.Resampling.LANCZOS).convert("RGBA")
    name = lettering(31, k)
    img.alpha_composite(name, ((img.width - name.width) // 2, 0), (0, round(1.5 * k)))
    return img.convert("RGB")


def banner() -> Image.Image:
    """256x128. The console keeps 16 levels a colour: the error is spread so the wall stays smooth."""
    img = banner_full().resize((256, 128), Image.Resampling.LANCZOS).filter(ImageFilter.UnsharpMask(0.6, 35, 0))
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


# ---- the app's pictures ------------------------------------------------------------------------------

TOP, BOTTOM = (400, 240), (320, 240)
FILL_BOX = (280, 96, 380, 240)  # the bucket on the title screen: all that changes as it fills


def fit(name: str, size: tuple[int, int]) -> Image.Image:
    return Image.open(ART / name).resize(size, Image.Resampling.LANCZOS)


def shade(im: Image.Image, top: float, bottom: float, start: float = 0.0) -> Image.Image:
    """Darken towards the bottom (from `start` of the way down): light words stand there."""
    a = np.asarray(im.convert("RGB")).astype(np.float32)
    y = np.clip((np.linspace(0, 1, a.shape[0]) - start) / (1 - start), 0, 1)
    y = y * y * (3 - 2 * y)
    return Image.fromarray(np.clip(a * (top + (bottom - top) * y)[:, None, None], 0, 255).astype(np.uint8), "RGB")


def television() -> Image.Image:
    """The wide set, its screen cut out, with the light of the room on the glass."""
    tv = fit("set_tv.png", TOP).convert("RGBA")
    x, y, w, h = SET_PICTURE
    k = 4
    glass = Image.new("L", (w * k, h * k), 0)
    d = ImageDraw.Draw(glass)
    d.polygon([(0, 0), (w * k * 0.40, 0), (w * k * 0.17, h * k), (0, h * k)], fill=20)  # a window's reflection
    d.polygon([(w * k * 0.46, 0), (w * k * 0.53, 0), (w * k * 0.30, h * k), (w * k * 0.23, h * k)], fill=14)
    fade = Image.linear_gradient("L").resize(glass.size).point(lambda v: 255 - v)
    glass = ImageChops.multiply(glass, fade).filter(ImageFilter.GaussianBlur(3)).resize((w, h), Image.Resampling.LANCZOS)
    under = Image.new("RGBA", TOP, (255, 255, 255, 0))
    sheen = Image.new("RGBA", (w, h), (255, 255, 255, 0))
    sheen.putalpha(glass)
    under.paste(sheen, (x, y))
    edge = Image.new("L", (w * k, h * k), 0)  # the tube is darker towards its edges
    ImageDraw.Draw(edge).rounded_rectangle((0, 0, w * k - 1, h * k - 1), radius=13 * k, outline=150, width=2 * k)
    dark = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    dark.putalpha(edge.filter(ImageFilter.GaussianBlur(2.2 * k)).resize((w, h), Image.Resampling.LANCZOS))
    under.alpha_composite(dark, (x, y))
    under.alpha_composite(tv)
    return under


SET_PICTURE = (54, 13, 256, 144)  # where the video's picture goes (as in tv_scene.py and ui/pics.h)


def sideboard_shadow(im: Image.Image) -> Image.Image:
    """The wide set's shadow on the sideboard."""
    m = Image.new("L", (TOP[0] * 2, TOP[1] * 2), 0)
    ImageDraw.Draw(m).ellipse((90, 372, 720, 424), fill=190)
    m = m.filter(ImageFilter.GaussianBlur(13)).resize(TOP, Image.Resampling.LANCZOS)
    out = im.convert("RGBA")
    d = Image.new("RGBA", TOP, (14, 6, 2, 0))
    d.putalpha(m)
    out.alpha_composite(d)
    return out.convert("RGB")


def app_pictures() -> None:
    PICS.mkdir(parents=True, exist_ok=True)
    for old in PICS.glob("*.png"):
        old.unlink()
    gfx = PICS.parent

    def picture(name: str, im: Image.Image) -> None:
        im.save(PICS / f"{name}.png")
        kind = "rgba8" if im.mode == "RGBA" else "rgb8"
        (gfx / f"pic_{name}.t3s").write_text(f"-f {kind} -z auto\npics/{name}.png\n", encoding="utf-8")

    picture("dark", fit("title_dark.png", TOP).convert("RGB"))
    picture("lamp", fit("title_fill0.png", TOP).convert("RGB"))
    on = fit("title_on.png", TOP).convert("RGB")
    picture("on", on)
    # Behind the cards: the same room, far out of focus and darker.
    picture("room", shade(on.filter(ImageFilter.GaussianBlur(9)), 0.72, 0.36, 0.35))
    picture("set", shade(sideboard_shadow(fit("set_room.png", TOP)), 0.92, 0.42, 0.70))
    picture("tv", television())
    picture("wood", fit("wood.png", BOTTOM).convert("RGB"))
    cloth = Image.open(ART / "curtain.png").convert("RGBA")
    cloth = cloth.crop(cloth.getchannel("A").point(lambda v: 255 if v > 250 else 0).getbbox())
    cut = round(cloth.height * 0.012)
    picture("curtain", cloth.crop((2, cut, cloth.width - 2, cloth.height - cut)).convert("RGB").resize((240, 480), Image.Resampling.LANCZOS))
    # Small things for the opening, in one sheet.
    names = []
    w, h = FILL_BOX[2] - FILL_BOX[0], FILL_BOX[3] - FILL_BOX[1]
    for i in range(1, 5):
        Image.open(ART / f"title_fill{i}.png").convert("RGBA").resize((w, h), Image.Resampling.LANCZOS).save(PICS / f"fill{i}.png")
        names.append(f"fill{i}")
    for i in range(4):
        kern = Image.open(ART / f"kernel_{i}.png").convert("RGBA")
        kern = kern.crop(kern.getchannel("A").point(lambda v: 255 if v > 8 else 0).getbbox())
        s = 15 / max(kern.size)
        small = kern.resize((max(1, round(kern.width * s)), max(1, round(kern.height * s))), Image.Resampling.LANCZOS)
        box = Image.new("RGBA", (18, 18), (255, 240, 200, 0))
        box.alpha_composite(small, ((18 - small.width) // 2, (18 - small.height) // 2))
        box.save(PICS / f"kernel{i}.png")
        names.append(f"kernel{i}")
    logo = lettering(44, 4)
    logo = logo.crop(logo.getbbox())
    logo.resize((round(logo.width / 4), round(logo.height / 4)), Image.Resampling.LANCZOS).save(PICS / "logo.png")
    names.append("logo")
    (gfx / "pic_bits.t3s").write_text("--atlas -f rgba8 -z auto --border transparent\n" + "".join(f"pics/{n}.png\n" for n in names), encoding="utf-8")


# ---- the HOME Menu sound -------------------------------------------------------------------------------


def home_sound(path: Path) -> None:
    """tools/import_sounds.py mixes it from recordings."""
    sys.path.insert(0, str(ROOT / "tools"))
    from import_sounds import RATE, home_menu

    x = home_menu()
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(RATE)
        wf.writeframes(np.round(np.clip(x, -1, 1) * 32767).astype("<i2").tobytes())


# ---- preview --------------------------------------------------------------------------------------


def preview(out: Path) -> None:
    """The icon and the banner as the console gets them, 4x, with the real sizes beside them."""
    Z = 4
    ic, bn = icon(), banner().convert("RGB")
    sheet = Image.new("RGB", (256 * Z + 48 * Z + 60, 128 * Z + 40), (226, 228, 232))
    sheet.paste(bn.resize((256 * Z, 128 * Z), Image.Resampling.BICUBIC), (20, 20))
    sheet.paste(ic.resize((48 * Z, 48 * Z), Image.Resampling.BICUBIC), (256 * Z + 40, 20))
    sheet.paste(ic, (256 * Z + 40, 48 * Z + 40))
    sheet.save(out)


def main() -> None:
    args = sys.argv[1:]
    if "--render" in args:
        i = args.index("--render")
        render_art(args[i + 1], args[i + 2:])
        print("rendered -> tools/brand/art")
        return
    if "--preview" in args:
        preview(Path(args[args.index("--preview") + 1]))
        print("preview written")
        return
    out = ROOT / "client" / "meta"
    out.mkdir(parents=True, exist_ok=True)
    icon().save(out / "icon.png")  # no alpha: the format has none
    banner().save(out / "banner.png")
    home_sound(out / "banner.wav")
    app_pictures()
    web = ROOT / "server" / "popcornplay" / "web"
    pc_icon(256).save(web / "icon.png", optimize=True)
    pc_icon(256).save(web / "popcornplay.ico", sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
    hero().resize((1440, 540), Image.Resampling.LANCZOS).save(web / "hero.jpg", quality=86, optimize=True)
    Image.open(ART / "wood.png").convert("RGB").save(web / "wood.jpg", quality=82, optimize=True)
    print("icon, banner, the app's pictures and the PC's -> client/meta, client/gfx, server/popcornplay/web")


if __name__ == "__main__":
    main()
