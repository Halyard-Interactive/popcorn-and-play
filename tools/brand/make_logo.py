"""Start logo: the splash the HOME Menu plays while an app starts, in Refract's style.

NOT USED. On a New 3DS XL the HOME Menu crashed launching a .cia carrying this
logo (ARM11 prefetch abort, process "menu"), although the archive unpacked to
the same layout as the Homebrew logo and every texture decoded. Builds use the
built-in Homebrew logo and tools/check_cia.py refuses any other. Kept for its
preview renderer and as a starting point if this is ever investigated again.

It starts from makerom's "Homebrew" logo (logo_base.bin: an LZ11-compressed
DARC) and repaints its four textures. Layouts and animations stay byte for
byte, so the HOME Menu gets the same structure it already plays for every
homebrew app. What plays:

  top screen     fades in from black; the liquid rises to mid-screen; a short
                 flash reveals the app's mark and name; glass beads rise
                 through the liquid while the app loads; fades to black.
  bottom screen  the liquid, with beads rising.

How the layouts draw each texture (all four are ETC1: colour, no alpha):
  logo.bclim     white, using its brightness as opacity: paint white on black.
                 225x40 of the 256x64 texture is used.
  bubbles.bclim  its brightness as opacity (half strength). Repeats both ways,
                 so it must tile. On the top screen mask.bclim fades the beads
                 out towards the liquid's surface.
  waves.bclim    as is, times a faint vertex tint. Repeats across (must tile);
                 clamps vertically: the first row fills the screen above, the
                 last row below. It scrolls, so the liquid's surface moves.
  mask.bclim     a solid overlay: its first row is the fade colour, its last
                 row the reveal flash. The bead fade reads its brightness, so
                 the flash colour must stay light.

Run: python tools/brand/make_logo.py popcornplay [--preview out.gif]
Writes client/meta/logo.bin; the .cia build passes it to makerom (-logo).
"""

from __future__ import annotations

import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

sys.path.insert(0, str(Path(__file__).resolve().parent))
import logo_kit as lk  # noqa: E402
from make_brand import APPS, App, font, rgb, tokens  # noqa: E402

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
BASE = HERE / "logo_base.bin"
OUT = ROOT / "client" / "meta" / "logo.bin"
LOGO_SIZE = 0x2000  # every logo the HOME Menu ships is this size; stay within it
SS = 4  # supersampling for the textures


def mix(a: tuple, b: tuple, k: float) -> tuple:
    return tuple(int(round(a[i] + (b[i] - a[i]) * k)) for i in range(3))


def palette(c: dict[str, str]) -> dict[str, tuple]:
    bg, accent_fill, accent = rgb(c["bg"])[:3], rgb(c["accent-fill"])[:3], rgb(c["accent"])[:3]
    return {
        "sky": bg,  # above the liquid
        "deep": mix(bg, accent_fill, 0.22),  # the liquid, and the whole bottom screen
        "surface": mix(bg, accent_fill, 0.42),  # glow just under the surface
        "crest": accent,  # the surface line: a glass rim
        "fade": (0, 0, 0),  # in and out of the HOME Menu
        "flash": mix((255, 255, 255), accent, 0.30),  # the reveal; must stay light (see above)
    }


# ---- textures -----------------------------------------------------------------------------------


def to_rgba(rgb_arr: np.ndarray) -> np.ndarray:
    out = np.full(rgb_arr.shape[:2] + (4,), 255, np.uint8)
    out[..., :3] = np.clip(np.rint(rgb_arr), 0, 255)
    return out


def paint_logo(app: App) -> np.ndarray:
    """The mark (a disc with the app's glyph cut out) and the name, white on black, in 225x40."""
    w, h = 225, 40
    S = SS * 2
    img = Image.new("L", (256 * S, 64 * S), 0)
    d = ImageDraw.Draw(img)
    f = font(640, 30 * S)
    l, t, r, b = f.getbbox(app.name, anchor="ls")
    cap = -f.getbbox("CTRH", anchor="ls")[1]
    disc = 34 * S
    gap = 10 * S
    total = disc + gap + (r - l)
    x0 = (w * S - total) // 2
    cy = h * S // 2
    # Disc with the glyph cut out
    dm = Image.new("L", (disc, disc), 0)
    ImageDraw.Draw(dm).ellipse((0, 0, disc - 1, disc - 1), fill=255)
    gm = Image.new("L", (disc, disc), 0)
    app.glyph(ImageDraw.Draw(gm), disc)
    dm = Image.fromarray(np.clip(np.asarray(dm, np.int32) - np.asarray(gm, np.int32), 0, 255).astype(np.uint8))
    img.paste(dm, (x0, cy - disc // 2))
    d.text((x0 + disc + gap - l, cy + cap // 2), app.name, font=f, fill=255, anchor="ls")
    small = np.asarray(img.resize((256, 64), Image.Resampling.BOX), np.float32)
    small[h:, :] = 0
    small[:, w:] = 0
    return to_rgba(np.repeat(small[..., None], 3, -1))


def paint_waves(p: dict) -> np.ndarray:
    """256x64. Sky above a gently curved surface, a glass-rim line, glow fading into the liquid."""
    W, H = 256 * SS, 64 * SS
    x = (np.arange(W) + 0.5) / SS
    y = (np.arange(H)[:, None] + 0.5) / SS
    crest = 30 + 8 * np.sin(2 * math.pi * x / 256)[None, :]  # one period: tiles across
    dy = y - crest
    sky, deep, surf, rim = (np.array(p[k], np.float32) for k in ("sky", "deep", "surface", "crest"))
    glow = np.clip(1 - dy / 20, 0, 1) ** 2  # reaches the deep colour 20 px down: the last rows are uniform
    liquid = deep + (surf - deep) * glow[..., None]
    col = np.where((dy < 0)[..., None], sky, liquid)
    line = np.clip(1.1 - np.abs(dy) / 0.9, 0, 1)[..., None] * 0.85
    col = col * (1 - line) + rim * line
    small = col.reshape(64, SS, 256, SS, 3).mean((1, 3))
    return to_rgba(small)


BEADS = [(133, 27, 12), (222, 70, 9), (29, 93, 11), (129, 106, 7), (200, 138, 13),
         (93, 164, 8), (163, 201, 10), (36, 221, 7), (224, 231, 6), (70, 40, 6)]  # fmt: skip


def paint_bubbles() -> np.ndarray:
    """256x256 of glass beads, tiling both ways: faint body, rim lit from above, a specular glint."""
    S = SS * 2
    img = Image.new("L", (256 * S, 256 * S), 0)
    for bx, by, r in BEADS:
        R = r * S
        size = 2 * R + 4 * S
        bead = Image.new("L", (size, size), 0)
        bd = ImageDraw.Draw(bead)
        c0 = 2 * S
        bd.ellipse((c0, c0, c0 + 2 * R, c0 + 2 * R), fill=40)
        rim = Image.new("L", (size, size), 0)
        ImageDraw.Draw(rim).ellipse((c0, c0, c0 + 2 * R, c0 + 2 * R), outline=255, width=max(S, int(R * 0.14)))
        lit = np.linspace(185, 75, size)[:, None] * np.ones((1, size))
        rim_a = np.asarray(rim, np.float32) / 255 * lit
        spec = Image.new("L", (size, size), 0)
        sx, sy = c0 + R * 0.55, c0 + R * 0.42
        ImageDraw.Draw(spec).ellipse((sx - R * 0.26, sy - R * 0.15, sx + R * 0.26, sy + R * 0.15), fill=230)
        spec = spec.filter(ImageFilter.GaussianBlur(R * 0.06))
        arr = np.maximum(np.maximum(np.asarray(bead, np.float32), rim_a), np.asarray(spec, np.float32))
        piece = Image.fromarray(arr.astype(np.uint8))
        for ox in (-256, 0, 256):  # tile: draw the copies that wrap around the edges
            for oy in (-256, 0, 256):
                at = ((bx + ox) * S - R - c0, (by + oy) * S - R - c0)
                img.paste(Image.fromarray(np.maximum(np.asarray(img.crop((at[0], at[1], at[0] + size, at[1] + size))),
                                                     np.asarray(piece))), at)  # fmt: skip
    small = np.asarray(img.resize((256, 256), Image.Resampling.BOX), np.float32)
    return to_rgba(np.repeat(small[..., None], 3, -1))


def paint_mask(base: np.ndarray, p: dict) -> np.ndarray:
    """Keep the original's black-to-white profile; recolour its ends to fade and flash."""
    k = base[..., :3].astype(np.float32).mean(-1, keepdims=True) / 255
    fade, flash = np.array(p["fade"], np.float32), np.array(p["flash"], np.float32)
    return to_rgba(fade + (flash - fade) * k)


# ---- build --------------------------------------------------------------------------------------


def build(app: App) -> tuple[bytes, dict[str, np.ndarray], bytes]:
    p = palette(tokens())
    darc = lk.lz11_decompress(BASE.read_bytes())
    old = {n: lk.darc_file(darc, n) for n in ("logo.bclim", "waves.bclim", "bubbles.bclim", "mask.bclim")}
    art = {
        "logo.bclim": paint_logo(app),
        "waves.bclim": paint_waves(p),
        "bubbles.bclim": paint_bubbles(),
        "mask.bclim": paint_mask(lk.decode_rgba(old["mask.bclim"])[0], p),
    }
    new = {n: lk.encode_rgba(a, old[n]) for n, a in art.items()}
    darc2 = lk.darc_replace(darc, new)
    packed = lk.lz11_compress(darc2)
    if len(packed) > LOGO_SIZE:
        raise SystemExit(f"logo is {len(packed)} bytes compressed; the limit is {LOGO_SIZE}. Simplify the art.")
    # Guard the hand-written codecs: the console must read back exactly this archive,
    # with the same files at the same places as the original.
    if lk.lz11_decompress(packed) != darc2:
        raise SystemExit("LZ11 round trip failed")
    if [(e.name, e.offset, e.size) for e in lk.darc_entries(darc2)] != [
        (e.name, e.offset, e.size) for e in lk.darc_entries(darc)
    ]:
        raise SystemExit("archive layout changed")
    # What the console will actually show: decode the ETC1 we wrote.
    shown = {n: lk.decode_rgba(b)[0] for n, b in new.items()}
    return packed + bytes(LOGO_SIZE - len(packed)), shown, darc2


# ---- preview: an approximation of what the HOME Menu draws -------------------------------------


def sample(tex: np.ndarray, img_w: int, img_h: int, u: np.ndarray, v: np.ndarray, ws: int, wt: int) -> np.ndarray:
    x = u * img_w - 0.5
    y = v * img_h - 0.5
    x0, y0 = np.floor(x).astype(int), np.floor(y).astype(int)
    fx, fy = (x - x0)[..., None], (y - y0)[..., None]

    def idx(a, n, wrap):
        return np.mod(a, n) if wrap == 1 else np.clip(a, 0, n - 1)

    xa, xb = idx(x0, img_w, ws), idx(x0 + 1, img_w, ws)
    ya, yb = idx(y0, img_h, wt), idx(y0 + 1, img_h, wt)
    t = tex.astype(np.float32) / 255
    top = t[ya, xa] * (1 - fx) + t[ya, xb] * fx
    bot = t[yb, xa] * (1 - fx) + t[yb, xb] * fx
    return top * (1 - fy) + bot * fy


def render(lay: lk.Layout, texs: dict, sizes: dict, anim: lk.Anim, frame: float) -> np.ndarray:
    W, H = int(lay.width), int(lay.height)
    out = np.zeros((H, W, 3), np.float32)
    lx = np.arange(W) - W / 2 + 0.5
    ly = H / 2 - np.arange(H)[:, None] - 0.5

    def cur(name, tag, idx, tgt, default):
        c = anim.curves.get((name, tag, idx, tgt))
        return lk.curve_at(c[0], c[1], frame) if c else default

    for pic in lay.pics:
        if cur(pic.name, "CLVI", 0, 0, 1) < 0.5:
            continue
        alpha = cur(pic.name, "CLVC", 0, 16, pic.alpha) / 255
        if alpha <= 0:
            continue
        mat = lay.mats[pic.mat]
        (cx, cy), (pw, ph) = pic.pos, pic.size
        s = np.clip((lx - (cx - pw / 2)) / pw, 0, 1) * np.ones((H, 1))
        t = np.clip(((cy + ph / 2) - ly) / ph, 0, 1) * np.ones((1, W))
        inside = ((lx >= cx - pw / 2) & (lx < cx + pw / 2)) & ((ly <= cy + ph / 2) & (ly > cy - ph / 2))

        def bil(c4):
            tl, tr, bl, br = (np.array(c, np.float32) for c in c4)
            return ((tl * (1 - s[..., None]) + tr * s[..., None]) * (1 - t[..., None])
                    + (bl * (1 - s[..., None]) + br * s[..., None]) * t[..., None])  # fmt: skip

        samples = []
        for k, (ti, ws, wt) in enumerate(mat.tex):
            uv = bil(pic.uvs[min(k, len(pic.uvs) - 1)])
            tu = cur(mat.name, "CLTS", k, 0, mat.trans[k][0])
            tv = cur(mat.name, "CLTS", k, 1, mat.trans[k][1])
            name = lay.textures[ti]
            iw, ih = sizes[name]
            samples.append(sample(texs[name], iw, ih, uv[..., 0] + tu, uv[..., 1] + tv, ws, wt))
        vc = bil(pic.vtx) / 255
        if mat.name.startswith("logo"):
            col = np.ones_like(samples[0][..., :3])
            a = samples[0][..., 0]
        elif mat.name.startswith("bubbles"):
            col = samples[0][..., :3]
            a = samples[0][..., 0] * 0.5 * (samples[1][..., 0] if len(samples) > 1 else 1)
        else:
            col = samples[0][..., :3]
            a = np.ones(col.shape[:2], np.float32)
        col = col * vc[..., :3]
        a = (a * vc[..., 3] * alpha * inside)[..., None]
        out = out * (1 - a) + col * a
    return (np.clip(out, 0, 1) * 255).astype(np.uint8)


def preview(darc: bytes, shown: dict, path: Path) -> None:
    sizes, texs = {}, {}
    for n in ("logo.bclim", "waves.bclim", "bubbles.bclim", "mask.bclim"):
        c = lk.clim_info(lk.darc_file(darc, n))
        sizes[n] = (c.width, c.height)
        texs[n] = shown[n]
    top = lk.read_layout(lk.darc_file(darc, "NintendoLogo_U_00.bclyt"))
    bot = lk.read_layout(lk.darc_file(darc, "NintendoLogo_D_00.bclyt"))
    scenes = [(s, lk.read_anim(lk.darc_file(darc, f"NintendoLogo_U_00_SceneOut{s}.bclan")),
               lk.read_anim(lk.darc_file(darc, f"NintendoLogo_D_00_SceneOut{s}.bclan"))) for s in "ABC"]  # fmt: skip
    frames = []
    for s, ua, da in scenes:
        for f in range(0, ua.frames, 2):
            canvas = Image.new("RGB", (400, 480), (0, 0, 0))
            canvas.paste(Image.fromarray(render(top, texs, sizes, ua, f)), (0, 0))
            canvas.paste(Image.fromarray(render(bot, texs, sizes, da, f)), (40, 240))
            frames.append(canvas)
    frames[0].save(path, save_all=True, append_images=frames[1:], duration=33, loop=0)
    # A still of the loop for quick looks
    frames[40 + 20].save(path.with_suffix(".png"))


def main() -> None:
    args = sys.argv[1:]
    app = APPS[args[0] if args and not args[0].startswith("-") else "popcornplay"]
    blob, shown, darc = build(app)
    OUT.write_bytes(blob)
    used = len(blob.rstrip(b"\0"))
    print(f"{OUT.relative_to(ROOT)}: {used} of {LOGO_SIZE} bytes")
    if "--preview" in args:
        out = Path(args[args.index("--preview") + 1])
        preview(darc, shown, out)
        print(f"preview: {out}")


if __name__ == "__main__":
    main()
