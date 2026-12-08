"""The README's pictures: the banner, the screenshots and the install code, in images/.

    python tools/make_readme_pictures.py <folder with screenshots>

The screenshots are what the app sends for a SHOT (docs/development.md): the top screen over the bottom one,
400x480. They're taken with tools/demo_server.py, so nobody's own videos are in them. The pages of the sister
games use the same dark console around their screenshots.
"""

from __future__ import annotations

import sys
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools" / "brand"))
import make_brand as brand  # noqa: E402

OUT = ROOT / "images"
APP_CIA = "https://github.com/Halyard-Interactive/popcorn-and-play/releases/latest/download/PopcornPlay.cia"
Z = 2  # screens at twice their size
WIDTH = 592  # of a console in the finished picture
SHOTS = ("title", "lists", "listening", "details", "saving", "settings", "stats", "achievements")
ROOMS = ("movie_night", "loft", "palace", "snowed_in", "basement", "drive_in", "beach", "diner", "game_night")


def console(shot: Path) -> Image.Image:
    """Both screens in a plain dark shell with a hinge, see-through around it."""
    im = Image.open(shot).convert("RGB")
    top = im.crop((0, 0, 400, 240)).resize((400 * Z, 240 * Z), Image.Resampling.LANCZOS)
    bottom = im.crop((40, 240, 360, 480)).resize((320 * Z, 240 * Z), Image.Resampling.LANCZOS)
    w, half = 400 * Z + 88, 240 * Z + 60
    out = Image.new("RGBA", (w, 2 * half + 22), (0, 0, 0, 0))
    d = ImageDraw.Draw(out)
    for y in (0, half + 22):
        d.rounded_rectangle((0, y, w - 1, y + half - 1), radius=44, fill=(38, 27, 22, 255))
        d.rounded_rectangle((3, y + 3, w - 4, y + half - 4), radius=41, outline=(92, 70, 56, 255), width=3)
    d.rounded_rectangle((90, half - 10, w - 90, half + 32), radius=12, fill=(26, 18, 14, 255))
    for pic, y in ((top, 30), (bottom, half + 22 + 30)):
        x = (w - pic.width) // 2
        d.rounded_rectangle((x - 8, y - 8, x + pic.width + 7, y + pic.height + 7), radius=14, fill=(12, 8, 6, 255))
        m = Image.new("L", (pic.width * 2, pic.height * 2), 0)
        ImageDraw.Draw(m).rounded_rectangle((0, 0, m.width - 1, m.height - 1), radius=20, fill=255)
        out.paste(pic, (x, y), m.resize(pic.size, Image.Resampling.LANCZOS))
    return out.resize((WIDTH, round(out.height * WIDTH / w)), Image.Resampling.LANCZOS)


def banner() -> Image.Image:
    """The living room with the name over it, 1600x800, the size all the pages use."""
    im = brand.room("wide")
    x = (im.width - 2 * im.height) // 2
    im = im.crop((x, 0, x + 2 * im.height, im.height)).resize((1600, 800), Image.Resampling.LANCZOS)
    name = brand.lettering(41, 3.4)
    im.alpha_composite(name, ((im.width - name.width) // 2, 22))
    return im.convert("RGB")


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


def install_code() -> None:
    import qrcode

    q = qrcode.QRCode(error_correction=qrcode.constants.ERROR_CORRECT_M, box_size=12, border=4)
    q.add_data(APP_CIA)
    q.make(fit=True)
    q.make_image(fill_color="black", back_color="white").save(OUT / "install-qr.png")


def main() -> None:
    s = Path(sys.argv[1])
    OUT.mkdir(exist_ok=True)
    banner().save(OUT / "banner.jpg", quality=90, optimize=True)
    for n in SHOTS:
        console(s / f"{n}.png").save(OUT / f"{n}.webp", quality=88, method=6)
    console(s / "room_snowed_in.png").save(OUT / "cabin.webp", quality=88, method=6)
    rooms([s / f"room_{n}.png" for n in ROOMS], OUT / "rooms.webp")
    install_code()
    for p in sorted(OUT.iterdir()):
        print(p.name, f"{p.stat().st_size // 1024} KB")


if __name__ == "__main__":
    main()
