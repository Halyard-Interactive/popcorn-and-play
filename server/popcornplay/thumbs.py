"""Thumbnails baked for the 3DS GPU.

The 3DS never decodes a JPEG: the server crops and resizes to the exact size
the UI draws, then writes the texture in the PICA200's native layout.

Wire format (.ctx), little-endian:
    0  4s  magic  b"CTX2"
    4  u16 width   image width in pixels
    6  u16 height  image height in pixels
    8  u16 tex_w   texture width  (power of two, 8..1024)
   10  u16 tex_h   texture height (power of two, 8..1024)
   12  u8  format  1 = RGB565
   13  u8  tiles_w tiles sent per tile row
   14  u8  tiles_h tile rows sent
   15  x   reserved
   16  ...  tiles_h * tiles_w 8x8 tiles, 128 bytes each

Only the tiles covering the image (plus one pixel of edge repeat for linear
filtering) are sent; the client places each tile row at its offset in the
texture. For a 288x162 hero in a 512x256 texture that is 96 KB instead of
256 KB. (CTX1, the old format, sent the whole texture.)

Texture layout (checked against devkitPro tex3ds): the image is placed at the
top-left of the texture, cut into 8x8 tiles stored row by row starting at the
top-left tile, and each tile's 64 pixels are stored in Morton (Z) order. The
client draws it with subtexture {left 0, top 1, right w/tex_w, bottom 1 - h/tex_h}.

Colour goes to RGB565 through a 4x4 ordered dither, which removes the banding
16-bit colour otherwise shows in skies and gradients.
"""

from __future__ import annotations

import io
import re
import struct

import numpy as np
from PIL import Image, ImageEnhance, ImageFilter

MAGIC = b"CTX2"
MAGIC_V1 = b"CTX1"
FMT_RGB565 = 1
HEADER = struct.Struct("<4sHHHHBBBx")
VIDEO_ID = re.compile(r"^[A-Za-z0-9_-]{11}$")


def _morton_table() -> np.ndarray:
    """perm[i] = row-major index (y*8+x) of the pixel stored at tile position i."""
    perm = np.empty(64, dtype=np.int64)
    for y in range(8):
        for x in range(8):
            i = (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3
            perm[i] = y * 8 + x
    return perm


MORTON = _morton_table()


def pow2(n: int) -> int:
    p = 8
    while p < n:
        p *= 2
    return p


# 4x4 Bayer matrix, centred on zero, in units of one quantisation step.
BAYER = (np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]], dtype=np.float32) + 0.5) / 16 - 0.5


def rgb565(img: Image.Image, dither: bool = True) -> np.ndarray:
    a = np.asarray(img.convert("RGB"), dtype=np.float32)
    if dither:
        h, w = a.shape[:2]
        d = np.tile(BAYER, (h // 4 + 1, w // 4 + 1))[:h, :w, None]
        steps = np.array([255 / 31, 255 / 63, 255 / 31], dtype=np.float32)
        a = a + d * steps
    a = np.clip(np.rint(a), 0, 255).astype(np.uint16)
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    return ((r * 31 + 127) // 255 << 11) | ((g * 63 + 127) // 255 << 5) | ((b * 31 + 127) // 255)


def tile(pixels: np.ndarray) -> np.ndarray:
    """(H, W) array with H, W multiples of 8 -> flat array in PICA tile order."""
    h, w = pixels.shape
    t = pixels.reshape(h // 8, 8, w // 8, 8).transpose(0, 2, 1, 3).reshape(h // 8, w // 8, 64)
    return t[:, :, MORTON].reshape(-1)


def untile(data: np.ndarray, tex_w: int, tex_h: int) -> np.ndarray:
    """Inverse of tile(), for tests and debugging."""
    t = data.reshape(tex_h // 8, tex_w // 8, 64)
    out = np.empty_like(t)
    out[:, :, MORTON] = t
    return out.reshape(tex_h // 8, tex_w // 8, 8, 8).transpose(0, 2, 1, 3).reshape(tex_h, tex_w)


def bake(img: Image.Image, dither: bool = True) -> bytes:
    """Encode an RGB image (already at its final size) as a CTX2 texture."""
    w, h = img.size
    tw, th = pow2(w), pow2(h)
    if tw > 1024 or th > 1024:
        raise ValueError("texture too large")
    canvas = np.zeros((th, tw), dtype=np.uint16)
    px = rgb565(img, dither)
    canvas[:h, :w] = px
    # Repeat the last column/row into the padding so linear filtering at the
    # image edge never pulls in black.
    if tw > w:
        canvas[:h, w:] = px[:, -1:]
    if th > h:
        canvas[h:, :] = canvas[h - 1 : h, :]
    tiles_w = min(tw // 8, (w + 1 + 7) // 8)
    tiles_h = min(th // 8, (h + 1 + 7) // 8)
    tiles = tile(canvas).reshape(th // 8, tw // 8, 64)[:tiles_h, :tiles_w]
    return HEADER.pack(MAGIC, w, h, tw, th, FMT_RGB565, tiles_w, tiles_h) + tiles.astype("<u2").tobytes()


def unbake(blob: bytes) -> Image.Image:
    """Decode a CTX2 (or CTX1) texture back to an RGB image (tests and /thumb?fmt=png)."""
    magic, w, h, tw, th, fmt, tiles_w, tiles_h = HEADER.unpack_from(blob)
    if magic not in (MAGIC, MAGIC_V1) or fmt != FMT_RGB565:
        raise ValueError("not a CTX RGB565 texture")
    if magic == MAGIC_V1:
        tiles_w, tiles_h = tw // 8, th // 8
    data = np.frombuffer(blob, dtype="<u2", offset=HEADER.size, count=tiles_w * tiles_h * 64)
    full = np.zeros((th // 8, tw // 8, 64), dtype=np.uint16)
    full[:tiles_h, :tiles_w] = data.reshape(tiles_h, tiles_w, 64)
    px = untile(full.reshape(-1), tw, th)[:h, :w].astype(np.uint32)
    r = ((px >> 11) & 31) * 255 // 31
    g = ((px >> 5) & 63) * 255 // 63
    b = (px & 31) * 255 // 31
    return Image.fromarray(np.stack([r, g, b], axis=-1).astype(np.uint8), "RGB")


def cover(img: Image.Image, w: int, h: int) -> Image.Image:
    """Scale and centre-crop to exactly w x h (also removes 4:3 letterbox bars)."""
    src_w, src_h = img.size
    scale = max(w / src_w, h / src_h)
    crop_w, crop_h = w / scale, h / scale
    left, top = (src_w - crop_w) / 2, (src_h - crop_h) / 2
    # reducing_gap: box-reduce first, then Lanczos; less aliasing on big reductions.
    return img.convert("RGB").resize(
        (w, h), Image.Resampling.LANCZOS, box=(left, top, left + crop_w, top + crop_h), reducing_gap=2.0
    )


def _vivid(rgb: np.ndarray) -> np.ndarray:
    """A colour made richer and kept in a middle brightness, so it glows without glaring."""
    mx, mn = rgb.max(), rgb.min()
    v = mx
    s = 0.0 if mx <= 0 else (mx - mn) / mx
    if mx - mn < 1e-6:
        h = 0.0
    elif mx == rgb[0]:
        h = ((rgb[1] - rgb[2]) / (mx - mn)) % 6
    elif mx == rgb[1]:
        h = (rgb[2] - rgb[0]) / (mx - mn) + 2
    else:
        h = (rgb[0] - rgb[1]) / (mx - mn) + 4
    s = min(1.0, s * 1.35 + 0.06)
    v = min(0.78, max(0.30, v))
    c = v * s
    x = c * (1 - abs(h % 2 - 1))
    m = v - c
    r, g, b = [(c, x, 0), (x, c, 0), (0, c, x), (0, x, c), (x, 0, c), (c, 0, x)][int(h) % 6]
    return np.array([r + m, g + m, b + m])


def backdrop(img: Image.Image, w: int, h: int) -> Image.Image:
    """The ambient background behind the top screen: the thumbnail's main colours as soft pools of
    light where they sit in the picture, over a deep base of its main colour (a mesh gradient, not a
    blurry copy, so it stays smooth when the 3DS scales it up). Light adds up (screen blend) instead
    of averaging, so colours stay clean; greys glow less; dark enough for white text on top."""
    small = cover(img, 32, 18).convert("RGB")
    q = small.quantize(colors=6, method=Image.Quantize.MEDIANCUT)
    pal = np.array(q.getpalette()[: 6 * 3], dtype=np.float64).reshape(-1, 3) / 255.0
    idx = np.asarray(q)
    counts = np.bincount(idx.ravel(), minlength=len(pal)).astype(np.float64)
    area = counts / (counts.sum() or 1.0)
    lum = pal @ np.array([0.3, 0.59, 0.11])
    sat = pal.max(1) - pal.min(1)
    score = area + sat * 0.8 + lum * 0.2  # colours worth glowing: vivid ones first, then by area
    order = [int(k) for k in np.argsort(-score) if counts[k] > 0][:4]
    yy, xx = np.mgrid[0:h, 0:w]
    u, v = xx / max(1, w - 1), yy / max(1, h - 1)
    out = np.ones((h, w, 3)) * _vivid(pal[int(np.argmax(counts))]) * 0.26
    for k in order:
        ys, xs = np.nonzero(idx == k)
        cx, cy = xs.mean() / 31.0, ys.mean() / 17.0
        strength = min(1.0, (0.58 + 0.4 * min(1.0, area[k] * 3)) * (0.4 + 0.9 * sat[k]))
        g = np.exp(-(((u - cx) * 1.3) ** 2 + (v - cy) ** 2) / (2 * 0.36**2)) * strength
        out = 1 - (1 - out) * (1 - g[..., None] * _vivid(pal[k]))
    out *= (0.94 - 0.24 * v)[..., None]  # darker towards the bottom, where the caption sits
    out = np.clip(out * 255.0, 0, 255).astype(np.uint8)
    return Image.fromarray(out, "RGB").filter(ImageFilter.GaussianBlur(radius=max(1.0, w / 40)))


def test_pattern(w: int, h: int) -> Image.Image:
    """Orientation check: red top-left, green top-right, blue bottom-left, white bottom-right."""
    img = Image.new("RGB", (w, h), (40, 40, 48))
    qw, qh = max(1, w // 4), max(1, h // 4)
    for color, (x, y) in (
        ((255, 0, 0), (0, 0)),
        ((0, 255, 0), (w - qw, 0)),
        ((0, 0, 255), (0, h - qh)),
        ((255, 255, 255), (w - qw, h - qh)),
    ):
        img.paste(color, (x, y, x + qw, y + qh))
    # A diagonal ramp so tiling mistakes show up as broken lines.
    a = np.asarray(img).copy()
    for i in range(min(w, h)):
        a[i, i] = (255, 200, 0)
    return Image.fromarray(a, "RGB")


def source_urls(video_id: str, w: int, h: int) -> list[str]:
    base = f"https://i.ytimg.com/vi/{video_id}"
    if w <= 320 and h <= 180:
        return [f"{base}/mqdefault.jpg", f"{base}/hqdefault.jpg"]
    return [f"{base}/hq720.jpg", f"{base}/sddefault.jpg", f"{base}/hqdefault.jpg", f"{base}/mqdefault.jpg"]


def open_image(data: bytes) -> Image.Image:
    img = Image.open(io.BytesIO(data))
    img.load()
    return img
