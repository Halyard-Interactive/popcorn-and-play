import numpy as np
from PIL import Image

from popcornplay import thumbs


def tex3ds_swizzle_tile(tile64: list) -> list:
    """Direct port of devkitPro tex3ds swizzle.cpp (forward), the reference we must match."""
    p = list(tile64)
    table = [
        (2, 8, 16, 4), (3, 9, 17, 5), (6, 10, 24, 20), (7, 11, 25, 21),
        (14, 26, 28, 22), (15, 27, 29, 23), (34, 40, 48, 36), (35, 41, 49, 37),
        (38, 42, 56, 52), (39, 43, 57, 53), (46, 58, 60, 54), (47, 59, 61, 55),
    ]  # fmt: skip
    for a, b, c, d in table:
        p[a], p[b], p[c], p[d] = p[b], p[c], p[d], p[a]
    for a, b in ((12, 18), (13, 19), (44, 50), (45, 51)):
        p[a], p[b] = p[b], p[a]
    return p


def test_morton_matches_tex3ds():
    rowmajor = list(range(64))  # pixel ids in row-major order inside one 8x8 tile
    expected = tex3ds_swizzle_tile(rowmajor)
    ours = thumbs.tile(np.arange(64, dtype=np.uint16).reshape(8, 8)).tolist()
    assert ours == expected


def test_tiles_are_stored_top_row_first():
    px = np.zeros((16, 16), dtype=np.uint16)
    px[0:8, 8:16] = 1  # top-right tile
    px[8:16, 0:8] = 2  # bottom-left tile
    out = thumbs.tile(px)
    assert set(out[0:64]) == {0}  # tile (0,0) top-left
    assert set(out[64:128]) == {1}  # tile (0,1) top-right
    assert set(out[128:192]) == {2}  # tile (1,0) bottom-left


def test_tile_untile_roundtrip():
    rng = np.random.default_rng(1)
    px = rng.integers(0, 65535, size=(64, 128), dtype=np.uint16)
    assert np.array_equal(thumbs.untile(thumbs.tile(px), 128, 64), px)


def test_bake_header_and_sizes():
    blob = thumbs.bake(Image.new("RGB", (96, 54), (10, 20, 30)))
    magic, w, h, tw, th, fmt, tiles_w, tiles_h = thumbs.HEADER.unpack_from(blob)
    assert (magic, w, h, tw, th, fmt) == (b"CTX2", 96, 54, 128, 64, 1)
    # Only tiles covering the image plus one pixel of edge repeat are sent.
    assert (tiles_w, tiles_h) == (13, 7)
    assert len(blob) == 16 + 13 * 7 * 128


def test_hero_payload_is_trimmed():
    blob = thumbs.bake(Image.new("RGB", (288, 162), (10, 20, 30)))
    assert len(blob) < 100 * 1024  # was 256 KB as a full 512x256 texture


def test_roundtrip_through_unbake():
    rng = np.random.default_rng(3)
    src = Image.fromarray(rng.integers(0, 255, size=(54, 96, 3), dtype=np.uint8), "RGB")
    out = thumbs.unbake(thumbs.bake(src, dither=False))
    diff = np.abs(np.asarray(out, dtype=int) - np.asarray(src, dtype=int))
    assert diff.max() <= 8  # RGB565 quantisation only


def test_dither_breaks_up_banding():
    ramp = np.tile(np.linspace(40, 60, 96, dtype=np.float32), (54, 1))
    img = Image.fromarray(np.stack([ramp] * 3, -1).astype(np.uint8), "RGB")
    plain = thumbs.rgb565(img, dither=False)
    dithered = thumbs.rgb565(img, dither=True)
    # Without dither a 20-level ramp collapses into a few wide bands; with it,
    # neighbouring rows differ inside a band.
    assert (np.diff(plain, axis=0) != 0).sum() == 0
    assert (np.diff(dithered, axis=0) != 0).sum() > 0


def test_rgb565_packing():
    img = Image.new("RGB", (8, 8), (255, 0, 0))
    assert int(thumbs.rgb565(img)[0, 0]) == 0xF800
    img = Image.new("RGB", (8, 8), (0, 255, 0))
    assert int(thumbs.rgb565(img)[0, 0]) == 0x07E0


def test_padding_repeats_edges():
    img = Image.new("RGB", (10, 10), (255, 255, 255))
    blob = thumbs.bake(img)
    _, _, _, tw, th, _, tiles_w, tiles_h = thumbs.HEADER.unpack_from(blob)
    data = np.frombuffer(blob, dtype="<u2", offset=16)
    assert (data == 0xFFFF).all()  # the extra edge pixels are repeats, not black
    assert (tiles_w, tiles_h) == (2, 2)


def test_cover_crops_letterbox():
    # 4:3 source with black bars top and bottom around a 16:9 red picture
    src = Image.new("RGB", (480, 360), (0, 0, 0))
    src.paste((255, 0, 0), (0, 45, 480, 315))
    out = thumbs.cover(src, 96, 54)
    assert out.size == (96, 54)
    assert out.getpixel((48, 1))[0] > 200  # no black bar left at the top
