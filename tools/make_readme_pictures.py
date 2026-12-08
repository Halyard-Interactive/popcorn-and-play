"""The README's pictures: the header, the screenshots in rows, and the install code.

    python tools/make_readme_pictures.py <folder with screenshots>

The screenshots are what the app sends for a SHOT (docs/development.md): the top screen over the bottom one,
400x480. They're taken with tools/demo_server.py, so nobody's own videos are in them.
"""

from __future__ import annotations

import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools" / "brand"))
import make_brand as brand  # noqa: E402

DOCS = ROOT / "docs"
APP_CIA = "https://github.com/ShadowsDistant/popcorn-and-play/releases/latest/download/PopcornPlay.cia"
Z = 2  # screens at twice their size


def console(shot: Path) -> Image.Image:
    """Both screens in a plain dark shell with a hinge."""
    im = Image.open(shot).convert("RGB")
    top = im.crop((0, 0, 400, 240)).resize((400 * Z, 240 * Z), Image.Resampling.LANCZOS)
    bottom = im.crop((40, 240, 360, 480)).resize((320 * Z, 240 * Z), Image.Resampling.LANCZOS)
    W, half = 400 * Z + 88, 240 * Z + 60
    out = Image.new("RGBA", (W, 2 * half + 22), (0, 0, 0, 0))
    d = ImageDraw.Draw(out)
    for y in (0, half + 22):
        d.rounded_rectangle((0, y, W - 1, y + half), radius=44, fill=(38, 27, 22, 255))
        d.rounded_rectangle((3, y + 3, W - 4, y + half - 3), radius=41, outline=(92, 70, 56, 255), width=3)
    d.rounded_rectangle((90, half - 10, W - 90, half + 32), radius=12, fill=(26, 18, 14, 255))

    def screen(pic: Image.Image, y: int) -> None:
        m = Image.new("L", pic.size, 0)
        ImageDraw.Draw(m).rounded_rectangle((0, 0, pic.width - 1, pic.height - 1), radius=8, fill=255)
        x = (W - pic.width) // 2
        d.rounded_rectangle((x - 8, y - 8, x + pic.width + 7, y + pic.height + 7), radius=14, fill=(12, 8, 6, 255))
        out.paste(pic, (x, y), m)

    screen(top, 30)
    screen(bottom, half + 22 + 30)
    return out


def row(shots: list[Path], captions: list[str], out: Path) -> None:
    """Three consoles side by side, each with a few words under it."""
    cons = [console(s) for s in shots]
    gap, pad, foot = 70, 70, 104
    W = sum(c.width for c in cons) + gap * (len(cons) - 1) + 2 * pad
    H = cons[0].height + pad + foot
    y, x = np.mgrid[0:H, 0:W].astype(np.float32)
    far = np.clip(np.hypot((x / W - 0.5) * 1.5, (y / H - 0.35) * 1.1) / 0.85, 0, 1)[..., None]
    light, deep = (np.array(brand.hexrgb(c), np.float32) for c in ("#1F8F86", "#0A3F42"))
    wall = Image.fromarray((light + (deep - light) * far + np.random.default_rng(1).uniform(-1, 1, (H, W, 1))).clip(0, 255).astype(np.uint8), "RGB").convert("RGBA")
    shadow = Image.new("L", (W, H), 0)
    x = pad
    for c in cons:
        shadow.paste(c.getchannel("A"), (x + 6, pad + 16))
        x += c.width + gap
    dark = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    dark.putalpha(shadow.filter(ImageFilter.GaussianBlur(18)).point(lambda v: int(v * 0.75)))
    wall.alpha_composite(dark)
    d = ImageDraw.Draw(wall)
    f = brand.font(44, 600)
    x = pad
    for c, words in zip(cons, captions):
        wall.alpha_composite(c, (x, pad))
        cx, cy = x + c.width / 2, pad + c.height + foot / 2
        d.text((cx, cy + 3), words, font=f, fill=(0, 0, 0, 170), anchor="mm")
        d.text((cx, cy), words, font=f, fill=(255, 248, 235, 255), anchor="mm")
        x += c.width + gap
    m = Image.new("L", (W, H), 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, W - 1, H - 1), radius=48, fill=255)
    wall.putalpha(m)
    wall.resize((1800, round(H * 1800 / W)), Image.Resampling.LANCZOS).save(out, quality=90, method=6)
    print(out.name, f"{out.stat().st_size // 1024} KB")


def rooms(shots: list[Path], out: Path) -> None:
    """The top screen in nine of the rooms, three to a row."""
    w, h, gap = 600, 324, 18
    img = Image.new("RGBA", (3 * w + 2 * gap, 3 * h + 2 * gap), (0, 0, 0, 0))
    m = Image.new("L", (w, h), 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, w - 1, h - 1), radius=20, fill=255)
    for k, s in enumerate(shots):
        pic = Image.open(s).convert("RGB").crop((0, 0, 400, 216)).resize((w, h), Image.Resampling.LANCZOS)  # without the buttons' line
        img.paste(pic, (k % 3 * (w + gap), k // 3 * (h + gap)), m)
    img.save(out, quality=88, method=6)
    print(out.name, f"{out.stat().st_size // 1024} KB")


def install_code() -> None:
    import qrcode

    q = qrcode.QRCode(error_correction=qrcode.constants.ERROR_CORRECT_M, box_size=12, border=4)
    q.add_data(APP_CIA)
    q.make(fit=True)
    q.make_image(fill_color="black", back_color="white").save(DOCS / "install-qr.png")


def main() -> None:
    s = Path(sys.argv[1])
    brand.hero().save(DOCS / "hero.jpg", quality=90, optimize=True)
    row([s / "title.png", s / "browse.png", s / "playing.png"], ["The title screen", "New from your channels", "Listening"], DOCS / "screens.webp")
    row([s / "stats.png", s / "awards.png", s / "settings.png"], ["What you've watched", "Achievements", "Settings"], DOCS / "screens2.webp")
    rooms([s / f"room_{n}.png" for n in ("movie_night", "loft", "palace", "snowed_in", "basement", "drive_in", "beach", "diner", "game_night")], DOCS / "rooms.webp")
    c = console(s / "save.png")
    c.resize((c.width * 2 // 3, c.height * 2 // 3), Image.Resampling.LANCZOS).save(DOCS / "save.webp", quality=90, method=6)
    install_code()


if __name__ == "__main__":
    main()
