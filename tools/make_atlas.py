"""Draw the UI atlas: alpha masks tinted at draw time on the 3DS.

  dNN_c   quarter disc, radius NN px, corner c (tl/tr/bl/br): rounded corners
  rNN_c   quarter ring, 1 px stroke, outer radius NN: glass rims, outlines
  sh_c    soft shadow corners; sh_t/sh_b/sh_l/sh_r its edge strips

Every orientation is stored: citro2d reads a texture region whose top and
bottom are swapped as a *rotated* sprite, so corners can't be mirrored at
draw time.
  ic_*    20x20 icons in Refract's style (round caps, ~1.75/24 stroke)
  logo_*  the Soft mark (squircle) and its play glyph, 64x64, shared with tools/brand

Everything is drawn 8x oversized and filtered down, so edges are anti-aliased.

Run: python tools/make_atlas.py
"""

from __future__ import annotations

import math
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
GFX = ROOT / "client" / "gfx"
ATLAS_DIR = GFX / "ui"
MAP_H = ROOT / "client" / "source" / "ui" / "atlas_map.h"
SS = 8  # supersampling factor
RADII = range(2, 41)
ICON = 20


def _down(img: Image.Image, size: tuple[int, int]) -> Image.Image:
    return img.resize(size, Image.Resampling.BOX)


def quarter_disc(r: int) -> Image.Image:
    big = Image.new("L", (r * SS, r * SS), 0)
    d = ImageDraw.Draw(big)
    d.ellipse((0, 0, 2 * r * SS - 1, 2 * r * SS - 1), fill=255)
    return _down(big, (r, r))


def quarter_ring(r: int) -> Image.Image:
    big = Image.new("L", (r * SS, r * SS), 0)
    d = ImageDraw.Draw(big)
    d.ellipse((0, 0, 2 * r * SS - 1, 2 * r * SS - 1), fill=255)
    inset = SS  # 1 px stroke
    d.ellipse((inset, inset, 2 * r * SS - 1 - inset, 2 * r * SS - 1 - inset), fill=0)
    return _down(big, (r, r))


def shadow_quarter() -> Image.Image:
    """48x48: 16 px of blur margin, then a radius-12 corner, then flat edge."""
    size = 96
    img = Image.new("L", (size, size), 0)
    ImageDraw.Draw(img).rounded_rectangle((16, 16, 80, 80), radius=12, fill=255)
    img = img.filter(ImageFilter.GaussianBlur(6))
    return img.crop((0, 0, 48, 48))


class Pen:
    """Draw on a 20x20 grid at 8x, with round caps and joins."""

    def __init__(self, stroke: float = 1.7) -> None:
        self.img = Image.new("L", (ICON * SS, ICON * SS), 0)
        self.d = ImageDraw.Draw(self.img)
        self.w = stroke * SS

    def _p(self, x: float, y: float) -> tuple[float, float]:
        return x * SS, y * SS

    def dot(self, x: float, y: float, r: float | None = None) -> None:
        r = (r if r is not None else self.w / SS / 2) * SS
        cx, cy = self._p(x, y)
        self.d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=255)

    def line(self, *pts: tuple[float, float]) -> None:
        scaled = [self._p(*p) for p in pts]
        self.d.line(scaled, fill=255, width=round(self.w), joint="curve")
        for p in pts:
            self.dot(*p)

    def circle(self, cx: float, cy: float, r: float) -> None:
        x, y = self._p(cx, cy)
        R = r * SS
        self.d.ellipse((x - R, y - R, x + R, y + R), outline=255, width=round(self.w))

    def arc(self, cx: float, cy: float, r: float, start: float, end: float) -> None:
        x, y = self._p(cx, cy)
        R = r * SS
        self.d.arc((x - R, y - R, x + R, y + R), start, end, fill=255, width=round(self.w))
        for a in (start, end):
            self.dot(cx + r * math.cos(math.radians(a)), cy + r * math.sin(math.radians(a)))

    def rrect(self, x0: float, y0: float, x1: float, y1: float, r: float, fill: bool = False) -> None:
        box = (*self._p(x0, y0), *self._p(x1, y1))
        if fill:
            self.d.rounded_rectangle(box, radius=r * SS, fill=255)
        else:
            self.d.rounded_rectangle(box, radius=r * SS, outline=255, width=round(self.w))

    def poly(self, pts: list[tuple[float, float]]) -> None:
        self.d.polygon([self._p(*p) for p in pts], fill=255)
        for i in range(len(pts)):
            self.line(pts[i], pts[(i + 1) % len(pts)])

    def done(self) -> Image.Image:
        return _down(self.img, (ICON, ICON))


def icons() -> dict[str, Image.Image]:
    out = {}

    p = Pen()  # subscriptions: a stack with a play glyph
    p.line((5.5, 3.5), (14.5, 3.5))
    p.rrect(2.5, 6.5, 17.5, 17, 2.5)
    p.poly([(8.6, 9.3), (12.6, 11.75), (8.6, 14.2)])
    out["ic_subs"] = p.done()

    p = Pen()  # search
    p.circle(8.6, 8.6, 5.6)
    p.line((12.8, 12.8), (17, 17))
    out["ic_search"] = p.done()

    p = Pen()  # watch later: clock
    p.circle(10, 10, 7.5)
    p.line((10, 5.8), (10, 10), (13, 12))
    out["ic_later"] = p.done()

    p = Pen()  # history: counter-clockwise arrow round a clock
    p.arc(10, 10, 7.2, 200, 520 - 360 + 360)  # most of a circle, open at the left
    p.line((2.2, 4.5), (2.8, 8.6), (6.8, 7.6))
    p.line((10, 6.4), (10, 10), (12.6, 11.6))
    out["ic_history"] = p.done()

    p = Pen()  # settings: three sliders
    for y, kx in ((4.5, 13), (10, 7), (15.5, 11.5)):
        p.line((2.5, y), (17.5, y))
        p.dot(kx, y, 2.6)
    out["ic_settings"] = p.done()

    p = Pen()  # play (solid)
    p.poly([(6, 3.8), (16.4, 10), (6, 16.2)])
    out["ic_play"] = p.done()

    p = Pen()  # pause (solid)
    p.rrect(4.5, 3.5, 8.5, 16.5, 1.4, fill=True)
    p.rrect(11.5, 3.5, 15.5, 16.5, 1.4, fill=True)
    out["ic_pause"] = p.done()

    p = Pen(2.0)  # check
    p.line((4, 10.5), (8.3, 14.8), (16, 5.6))
    out["ic_check"] = p.done()

    p = Pen()  # plus
    p.line((10, 3.5), (10, 16.5))
    p.line((3.5, 10), (16.5, 10))
    out["ic_plus"] = p.done()

    p = Pen()  # alert: triangle with !
    p.line((10, 2.8), (18, 16.8), (2, 16.8), (10, 2.8))
    p.line((10, 7.6), (10, 11.4))
    p.dot(10, 14.2, 1.1)
    out["ic_alert"] = p.done()

    p = Pen()  # server: two stacked units
    p.rrect(2.5, 3, 17.5, 9, 2)
    p.rrect(2.5, 11, 17.5, 17, 2)
    p.dot(6, 6, 1.1)
    p.dot(6, 14, 1.1)
    out["ic_server"] = p.done()

    p = Pen()  # chevron right
    p.line((7.5, 4), (13.5, 10), (7.5, 16))
    out["ic_chevron"] = p.done()

    p = Pen()  # refresh
    p.arc(10, 10, 6.8, 300, 600 - 360 + 360)
    p.line((13.2, 1.8), (16.2, 4.4), (12.6, 6.8))
    out["ic_refresh"] = p.done()

    p = Pen()  # rewind (solid double triangle)
    p.poly([(9.4, 5), (2.6, 10), (9.4, 15)])
    p.poly([(17.2, 5), (10.4, 10), (17.2, 15)])
    out["ic_rewind"] = p.done()

    p = Pen()  # fast forward
    p.poly([(10.6, 5), (17.4, 10), (10.6, 15)])
    p.poly([(2.8, 5), (9.6, 10), (2.8, 15)])
    out["ic_forward"] = p.done()

    p = Pen()  # bookmark (Watch Later in the player): outline
    p.line((5, 3), (15, 3), (15, 17), (10, 13.2), (5, 17), (5, 3))
    out["ic_bookmark"] = p.done()

    p = Pen()  # bookmark, saved: solid
    p.poly([(5, 3), (15, 3), (15, 17), (10, 13.2), (5, 17)])
    out["ic_bookmark_on"] = p.done()

    p = Pen()  # download: an arrow down into a tray
    p.line((10, 2.8), (10, 12.4))
    p.line((5.8, 8.4), (10, 12.6), (14.2, 8.4))
    p.line((3, 12.8), (3, 16.6), (17, 16.6), (17, 12.8))
    out["ic_download"] = p.done()

    p = Pen()  # stats for nerds: bars
    p.line((4, 16), (4, 11))
    p.line((10, 16), (10, 4))
    p.line((16, 16), (16, 8))
    out["ic_stats"] = p.done()

    p = Pen()  # close
    p.line((5, 5), (15, 15))
    p.line((15, 5), (5, 15))
    out["ic_close"] = p.done()

    p = Pen()  # chevron left (back)
    p.line((12.5, 4), (6.5, 10), (12.5, 16))
    out["ic_back"] = p.done()

    p = Pen()  # trash
    p.line((3, 5.5), (17, 5.5))
    p.line((7.5, 5.5), (8.2, 3), (11.8, 3), (12.5, 5.5))
    p.line((5, 5.5), (6, 17), (14, 17), (15, 5.5))
    out["ic_trash"] = p.done()

    p = Pen()  # person (channel)
    p.circle(10, 6.5, 3.4)
    p.arc(10, 18, 6.6, 200, 340)
    out["ic_person"] = p.done()

    p = Pen()  # battery (battery saver)
    p.rrect(2.5, 6, 16, 14, 2)
    p.line((18, 8.8), (18, 11.2))
    p.rrect(4.6, 8.1, 9.4, 11.9, 0.8, fill=True)
    out["ic_battery"] = p.done()

    p = Pen()  # palette (themes)
    p.arc(10, 10, 7.5, 60, 380)
    p.dot(6.6, 7.6, 1.3)
    p.dot(10.4, 5.6, 1.3)
    p.dot(13.8, 8.2, 1.3)
    p.circle(12.6, 13.4, 1.9)
    out["ic_palette"] = p.done()

    hand = [(6.5, 9.2), (9.6, 3.4), (11.1, 3.3), (12, 4.6), (11.2, 8.4), (16.1, 8.4), (17.4, 9.9),
            (16, 16), (14.6, 17), (6.5, 17)]
    p = Pen()  # like: thumb up, outline
    p.rrect(2.5, 9.2, 5.4, 17, 1)
    p.line(*hand, hand[0])
    out["ic_like"] = p.done()

    p = Pen()  # liked: solid
    p.rrect(2.5, 9.2, 5.4, 17, 1, fill=True)
    p.poly(hand)
    out["ic_like_on"] = p.done()

    p = Pen()  # language: a globe
    p.circle(10, 10, 7.5)
    p.line((2.5, 10), (17.5, 10))
    p.line((10, 2.5), (7.4, 6), (7, 10), (7.4, 14), (10, 17.5))
    p.line((10, 2.5), (12.6, 6), (13, 10), (12.6, 14), (10, 17.5))
    out["ic_lang"] = p.done()

    p = Pen()  # skip ahead: triangle to a bar
    p.poly([(4, 4.5), (13, 10), (4, 15.5)])
    p.rrect(14, 4.5, 16.5, 15.5, 0.8, fill=True)
    out["ic_skip"] = p.done()

    p = Pen()  # debug: a terminal prompt in a window
    p.rrect(2.5, 3.5, 17.5, 16.5, 2.5)
    p.line((6, 8), (8.8, 10.2), (6, 12.4))
    p.line((10.4, 12.6), (14, 12.6))
    out["ic_debug"] = p.done()
    return out


def logo_masks(size: int = 64) -> dict[str, Image.Image]:
    """The app's mark, as masks: the squircle and the play glyph (tinted on the 3DS)."""
    import sys

    sys.path.insert(0, str(ROOT / "tools" / "brand"))
    from make_brand import play_points, squircle_points  # noqa: PLC0415 - one geometry for every logo

    out = {}
    for name, pts in (("logo_mark", squircle_points()), ("logo_play", play_points())):
        S = size * SS
        m = Image.new("L", (S, S), 0)
        ImageDraw.Draw(m).polygon([(x * S, y * S) for x, y in pts], fill=255)
        out[name] = _down(m, (size, size))
    return out


def write_atlas() -> list[str]:
    ATLAS_DIR.mkdir(parents=True, exist_ok=True)
    for old in ATLAS_DIR.glob("*.png"):
        old.unlink()
    names: list[str] = []

    def save(name: str, img: Image.Image) -> None:
        # tex3ds reads RGBA; colour is irrelevant (format a8), alpha is the mask.
        rgba = Image.new("RGBA", img.size, (255, 255, 255, 0))
        rgba.putalpha(img)
        rgba.save(ATLAS_DIR / f"{name}.png")
        names.append(name)

    def corners(prefix: str, img: Image.Image) -> None:
        save(f"{prefix}_tl", img)
        save(f"{prefix}_tr", img.transpose(Image.Transpose.FLIP_LEFT_RIGHT))
        save(f"{prefix}_bl", img.transpose(Image.Transpose.FLIP_TOP_BOTTOM))
        save(f"{prefix}_br", img.transpose(Image.Transpose.ROTATE_180))

    for r in RADII:
        corners(f"d{r:02d}", quarter_disc(r))
    for r in RADII:
        corners(f"r{r:02d}", quarter_ring(r))
    sh = shadow_quarter()
    corners("sh", sh)
    # Edge strips: the profile across the edge, 8 px along it (stretched when drawn).
    top = sh.crop((47, 0, 48, 48)).resize((8, 48))
    left = sh.crop((0, 47, 48, 48)).resize((48, 8))
    save("sh_t", top)
    save("sh_b", top.transpose(Image.Transpose.FLIP_TOP_BOTTOM))
    save("sh_l", left)
    save("sh_r", left.transpose(Image.Transpose.FLIP_LEFT_RIGHT))
    solid = Image.new("L", (8, 8), 255)
    save("solid", solid)
    for name, img in icons().items():
        save(name, img)
    for name, img in logo_masks().items():
        save(name, img)

    # 1 px border copied from each image's own edge: scaled-up icons never pick up a neighbour's pixels.
    t3s = ["--atlas -f a8 -z auto --border edge"] + [f"ui/{n}.png" for n in names]
    (GFX / "ui.t3s").write_text("\n".join(t3s) + "\n", encoding="utf-8")
    return names


def write_map(names: list[str]) -> None:
    lines = [
        "// Generated by tools/make_atlas.py. Do not edit.",
        "#pragma once",
        '#include "ui.h"  // tex3ds atlas indices (build/ui.h)',
        "",
        f"#define ATLAS_MIN_RADIUS {min(RADII)}",
        f"#define ATLAS_MAX_RADIUS {max(RADII)}",
        "// [radius - ATLAS_MIN_RADIUS][corner]: 0 top-left, 1 top-right, 2 bottom-left, 3 bottom-right",
        "static const unsigned short ATLAS_DISC[][4] = {",
        *[f"    {{ui_d{r:02d}_tl_idx, ui_d{r:02d}_tr_idx, ui_d{r:02d}_bl_idx, ui_d{r:02d}_br_idx}}," for r in RADII],
        "};",
        "static const unsigned short ATLAS_RING[][4] = {",
        *[f"    {{ui_r{r:02d}_tl_idx, ui_r{r:02d}_tr_idx, ui_r{r:02d}_bl_idx, ui_r{r:02d}_br_idx}}," for r in RADII],
        "};",
        "static const unsigned short ATLAS_SHADOW[4] = {ui_sh_tl_idx, ui_sh_tr_idx, ui_sh_bl_idx, ui_sh_br_idx};",
    ]
    MAP_H.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> None:
    names = write_atlas()
    write_map(names)
    print(f"atlas: {len(names)} sprites -> client/gfx/ui.t3s (icon and banner: tools/brand/make_brand.py)")


if __name__ == "__main__":
    main()
