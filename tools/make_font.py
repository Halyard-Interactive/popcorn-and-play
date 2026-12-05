"""Build the 3DS fonts: Host Grotesk (Refract's face) as .bcfnt, our own way.

devkitPro's mkbcfnt hints glyphs hard onto the pixel grid and stores 16 grey
levels, which looks blocky at 12 px on the 3DS's ~96 ppi screens. Here every
glyph is rendered 4x larger and box-filtered down (unhinted, true shapes,
smooth edges), stored with 256 grey levels (A8), and packed into the smallest
power-of-two sheet that holds it. Text is then drawn 1:1.

Format: CFNT as read by libctru's font.c / citro2d's font.c (fontFixPointers,
fontCalcGlyphPos): pointers are file offsets to a section's data (header + 8);
glyph cells sit at (col*(cellW+1)+1, row*(cellH+1)+1) in the sheet, top-left
origin; sheets use the GPU's 8x8 Morton-tiled layout.

Run: python tools/make_font.py
"""

from __future__ import annotations

import io
import math
import struct
from pathlib import Path

import numpy as np
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "design" / "refract" / "fonts" / "HostGrotesk-Variable.woff2"
OUT = ROOT / "client" / "romfs" / "font"

SS = 4  # supersampling factor
GPU_A8 = 8
GAMMA = 0.85  # < 1 thickens light-on-dark text slightly, as screens perceive it thinner

# name: (weight, size px, line height / size, tracking em). Tracking follows
# Refract's type scale (titles tighter); small sizes are pulled in a little
# more because unhinted advances round up as often as down.
# Keep in sync with text.h (FontId).
STYLES = {
    "large": (700, 18.5, 1.25, -0.022),  # screen titles
    "title": (700, 15.0, 1.25, -0.012),  # hero title on the top screen
    "head": (600, 12.5, 1.32, -0.010),  # card titles
    "body": (400, 12.0, 1.40, -0.008),  # body text
    "meta": (500, 11.0, 1.30, -0.010),  # channel, age, views
    "small": (600, 9.5, 1.30, -0.004),  # tab labels, badges
}


def _morton() -> np.ndarray:
    perm = np.empty(64, dtype=np.int64)
    for y in range(8):
        for x in range(8):
            i = (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3
            perm[i] = y * 8 + x
    return perm


MORTON = _morton()


def tile(pixels: np.ndarray) -> bytes:
    h, w = pixels.shape
    t = pixels.reshape(h // 8, 8, w // 8, 8).transpose(0, 2, 1, 3).reshape(h // 8, w // 8, 64)
    return t[:, :, MORTON].astype(np.uint8).tobytes()


def instance_font(weight: int) -> bytes:
    font = instancer.instantiateVariableFont(TTFont(SRC), {"wght": weight})
    font.flavor = None
    buf = io.BytesIO()
    font.save(buf)
    return buf.getvalue()


def pick_sheet(n: int, cw: int, ch: int) -> tuple[int, int, int, int]:
    """Smallest power-of-two sheet (w, h, cols, rows) holding n cells with 1 px gutters."""
    best = None
    for w in (64, 128, 256, 512, 1024):
        cols = (w - 1) // (cw + 1)
        if cols < 1:
            continue
        rows = math.ceil(n / cols)
        need_h = rows * (ch + 1) + 1
        h = 8
        while h < need_h:
            h *= 2
        if h > 1024:
            continue
        if best is None or w * h < best[0] * best[1]:
            best = (w, h, cols, math.ceil(n / cols))
    if best is None:
        raise ValueError("glyphs don't fit one 1024x1024 sheet")
    return best


def build(name: str, weight: int, px: float, lh: float, track: float) -> bytes:
    ttf = instance_font(weight)
    big = ImageFont.truetype(io.BytesIO(ttf), size=px * SS, layout_engine=ImageFont.Layout.BASIC)
    codes = sorted(cp for cp in TTFont(io.BytesIO(ttf)).getBestCmap() if cp >= 0x20 and cp < 0x10000)

    glyphs = []  # (code or None, left, width, advance, ink bbox in SS px)
    for cp in codes:
        ch = chr(cp)
        adv = big.getlength(ch) / SS + track * px
        x0, y0, x1, y1 = big.getbbox(ch, anchor="ls")
        glyphs.append([cp, x0, y0, x1, y1, adv])

    line = round(px * lh)
    cap = -big.getbbox("H", anchor="ls")[1] / SS
    asc_ink = max(-g[2] for g in glyphs if g[3] > g[1]) / SS
    desc_ink = max(g[4] for g in glyphs if g[3] > g[1]) / SS
    # Centre capitals in the line box (labels centre on line height), never clip accents.
    baseline = max(round((line + cap) / 2), math.ceil(asc_ink))
    cell_h = baseline + math.ceil(desc_ink)

    cells = []
    widths = []
    for cp, x0, y0, x1, y1, adv in glyphs:
        if x1 <= x0:  # no ink (space)
            left, gw = 0, 0
            img = np.zeros((cell_h, 1), dtype=np.uint8)
        else:
            left = math.floor(x0 / SS)
            gw = math.ceil(x1 / SS) - left
            canvas = Image.new("L", (gw * SS, cell_h * SS), 0)
            ImageDraw.Draw(canvas).text((-left * SS, baseline * SS), chr(cp), font=big, fill=255, anchor="ls")
            small = canvas.resize((gw, cell_h), Image.Resampling.BOX)
            a = np.asarray(small, dtype=np.float32) / 255.0
            img = np.clip(np.round(255.0 * a**GAMMA), 0, 255).astype(np.uint8)
        cells.append(img)
        widths.append((max(-128, min(127, left)), gw, max(0, min(255, round(adv)))))

    # Replacement glyph for code points we don't have: a hollow box, mapped to nothing.
    box_w = max(4, round(px * 0.5))
    box = np.zeros((cell_h, box_w), dtype=np.uint8)
    top, bot = baseline - round(cap), baseline - 1
    box[top : bot + 1, 0] = box[top : bot + 1, box_w - 1] = 200
    box[top, :] = box[bot, :] = 200
    cells.append(box)
    widths.append((1, box_w, box_w + 2))
    alt_index = len(cells) - 1

    cell_w = max(1, max(c.shape[1] for c in cells))
    sheet_w, sheet_h, cols, rows = pick_sheet(len(cells), cell_w, cell_h)
    sheet = np.zeros((sheet_h, sheet_w), dtype=np.uint8)
    for i, c in enumerate(cells):
        r, col = divmod(i, cols)
        x, y = col * (cell_w + 1) + 1, r * (cell_h + 1) + 1
        sheet[y : y + cell_h, x : x + c.shape[1]] = c
    sheet_bytes = tile(sheet)

    # ---- assemble the file ----
    def pad4(b: bytes) -> bytes:
        return b + b"\0" * (-len(b) % 4)

    ascii_codes = [cp for cp in range(0x20, 0x7F) if cp in codes]
    contiguous = ascii_codes == list(range(0x20, 0x20 + len(ascii_codes)))
    index_of = {cp: i for i, cp in enumerate(codes)}

    off = 0x14  # CFNT header
    finf_off = off
    off += 0x20
    tglp_off = off
    off += 0x20
    sheet_off = (off + 0x7F) & ~0x7F  # GPU textures want aligned data
    off = sheet_off + len(sheet_bytes)
    cwdh_off = off
    cwdh_body = struct.pack("<HHI", 0, len(cells) - 1, 0) + b"".join(struct.pack("<bBB", *w) for w in widths)
    cwdh = pad4(b"CWDH" + struct.pack("<I", 8 + len(cwdh_body)) + cwdh_body)
    off += len(cwdh)

    cmaps: list[tuple[int, bytes]] = []
    rest = codes
    if contiguous and ascii_codes:
        body = struct.pack("<HHHHI", ascii_codes[0], ascii_codes[-1], 0, 0, 0) + struct.pack("<H", index_of[ascii_codes[0]])
        cmaps.append((0, body))
        rest = [cp for cp in codes if cp not in set(ascii_codes)]
    if rest:
        entries = b"".join(struct.pack("<HH", cp, index_of[cp]) for cp in rest)
        body = struct.pack("<HHHHI", rest[0], rest[-1], 2, 0, 0) + struct.pack("<H", len(rest)) + entries
        cmaps.append((2, body))
    cmap_blobs = []
    cmap_offs = []
    for _, body in cmaps:
        cmap_offs.append(off)
        blob = pad4(b"CMAP" + struct.pack("<I", 8 + len(body)) + body)
        cmap_blobs.append(bytearray(blob))
        off += len(blob)
    for k in range(len(cmap_blobs) - 1):  # link: next -> following section's data
        struct.pack_into("<I", cmap_blobs[k], 8 + 8, cmap_offs[k + 1] + 8)
    file_size = off

    space = widths[index_of[0x20]] if 0x20 in index_of else (0, 0, round(px / 3))
    header = struct.pack("<4sHHIII", b"CFNT", 0xFEFF, 0x14, 0x03000000, file_size, 3 + len(cmaps))
    finf = struct.pack(
        "<4sIBBHbBBBIIIBBBB", b"FINF", 0x20, 1, line, alt_index, *space, 1,
        tglp_off + 8, cwdh_off + 8, cmap_offs[0] + 8, cell_h, cell_w, baseline, 0,
    )  # fmt: skip
    tglp = struct.pack(
        "<4sIBBBBIHHHHHHI", b"TGLP", 0x20, cell_w, cell_h, baseline, cell_w, len(sheet_bytes), 1, GPU_A8,
        cols, rows, sheet_w, sheet_h, sheet_off,
    )  # fmt: skip
    out = bytearray(file_size)
    out[0:0x14] = header
    out[finf_off : finf_off + 0x20] = finf
    out[tglp_off : tglp_off + 0x20] = tglp
    out[sheet_off : sheet_off + len(sheet_bytes)] = sheet_bytes
    out[cwdh_off : cwdh_off + len(cwdh)] = cwdh
    for o, blob in zip(cmap_offs, cmap_blobs):
        out[o : o + len(blob)] = blob
    print(
        f"{name:6s} {weight} {px:>5.1f}px line {line:2d} cell {cell_w}x{cell_h} base {baseline} "
        f"sheet {sheet_w}x{sheet_h} glyphs {len(cells)}  {file_size // 1024} KB"
    )
    return bytes(out)


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    for name, (weight, px, lh, track) in STYLES.items():
        (OUT / f"{name}.bcfnt").write_bytes(build(name, weight, px, lh, track))


if __name__ == "__main__":
    main()
