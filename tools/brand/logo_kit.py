"""Read and write the 3DS start logo (the splash before an app starts).

The logo is an LZ11-compressed DARC archive holding layouts (CLYT),
animations (CLAN) and textures (CLIM), as built into makerom ("Homebrew").
We keep the archive byte-for-byte except for texture pixels, so its
structure stays exactly what the HOME Menu already accepts.

Used by make_logo.py. Pure Python + numpy.
"""

from __future__ import annotations

import struct
from dataclasses import dataclass

import numpy as np

# ---- LZ11 (as used by the HOME Menu for the logo) --------------------------------------------


def lz11_decompress(src: bytes) -> bytes:
    if src[0] != 0x11:
        raise ValueError("not LZ11")
    size = src[1] | src[2] << 8 | src[3] << 16
    out = bytearray()
    i = 4
    while len(out) < size:
        flags = src[i]
        i += 1
        for b in range(8):
            if len(out) >= size:
                break
            if flags & (0x80 >> b):
                b1 = src[i]
                ind = b1 >> 4
                if ind == 0:
                    n = ((b1 & 0xF) << 4 | src[i + 1] >> 4) + 0x11
                    disp = ((src[i + 1] & 0xF) << 8 | src[i + 2]) + 1
                    i += 3
                elif ind == 1:
                    n = ((b1 & 0xF) << 12 | src[i + 1] << 4 | src[i + 2] >> 4) + 0x111
                    disp = ((src[i + 2] & 0xF) << 8 | src[i + 3]) + 1
                    i += 4
                else:
                    n = ind + 1
                    disp = ((b1 & 0xF) << 8 | src[i + 1]) + 1
                    i += 2
                for _ in range(n):
                    out.append(out[-disp])
            else:
                out.append(src[i])
                i += 1
    return bytes(out)


def lz11_compress(src: bytes) -> bytes:
    """Greedy LZ11 with a hash chain; output reads back with lz11_decompress."""
    n = len(src)
    out = bytearray([0x11, n & 0xFF, (n >> 8) & 0xFF, (n >> 16) & 0xFF])
    chains: dict[bytes, list[int]] = {}

    def remember(pos: int) -> None:
        if pos + 3 <= n:
            lst = chains.setdefault(src[pos : pos + 3], [])
            lst.append(pos)
            if len(lst) > 512:
                del lst[:256]

    i = 0
    while i < n:
        flag_at = len(out)
        out.append(0)
        flags = 0
        for b in range(8):
            if i >= n:
                break
            best_len, best_disp = 0, 0
            if i + 3 <= n:
                maxl = min(0x10110, n - i)
                for p in reversed(chains.get(src[i : i + 3], ())[-96:]):
                    d = i - p
                    if d > 0x1000:
                        break
                    ln = 3
                    while ln < maxl and src[p + ln] == src[i + ln]:
                        ln += 1
                    if ln > best_len:
                        best_len, best_disp = ln, d
                        if ln == maxl:
                            break
            if best_len >= 3:
                flags |= 0x80 >> b
                d = best_disp - 1
                if best_len <= 0x10:
                    out += bytes([((best_len - 1) << 4) | (d >> 8), d & 0xFF])
                elif best_len <= 0x110:
                    m = best_len - 0x11
                    out += bytes([m >> 4, ((m & 0xF) << 4) | (d >> 8), d & 0xFF])
                else:
                    m = best_len - 0x111
                    out += bytes([0x10 | (m >> 12), (m >> 4) & 0xFF, ((m & 0xF) << 4) | (d >> 8), d & 0xFF])
                for k in range(best_len):
                    remember(i + k)
                i += best_len
            else:
                out.append(src[i])
                remember(i)
                i += 1
        out[flag_at] = flags
    while len(out) % 4:
        out.append(0)
    return bytes(out)


# ---- DARC --------------------------------------------------------------------------------------


@dataclass
class Entry:
    name: str
    offset: int  # file data offset in the archive
    size: int
    is_dir: bool


def darc_entries(darc: bytes) -> list[Entry]:
    if darc[:4] != b"darc":
        raise ValueError("not a DARC")
    tab_off = struct.unpack_from("<I", darc, 0x10)[0]
    count = struct.unpack_from("<I", darc, tab_off + 8)[0]
    names = tab_off + count * 12
    out = []
    for k in range(count):
        noff, foff, fsz = struct.unpack_from("<III", darc, tab_off + k * 12)
        is_dir = bool(noff & 0x01000000)
        raw = darc[names + (noff & 0xFFFFFF) :]
        end = 0
        while raw[end : end + 2] != b"\0\0":
            end += 2
        out.append(Entry(raw[:end].decode("utf-16le"), foff, fsz, is_dir))
    return out


def darc_replace(darc: bytes, files: dict[str, bytes]) -> bytes:
    """Swap file contents in place. Sizes must match, so offsets and tables stay untouched."""
    out = bytearray(darc)
    by_name = {e.name: e for e in darc_entries(darc) if not e.is_dir}
    for name, blob in files.items():
        e = by_name[name]
        if len(blob) != e.size:
            raise ValueError(f"{name}: {len(blob)} bytes, the archive holds {e.size}")
        out[e.offset : e.offset + e.size] = blob
    return bytes(out)


def darc_file(darc: bytes, name: str) -> bytes:
    for e in darc_entries(darc):
        if e.name == name and not e.is_dir:
            return darc[e.offset : e.offset + e.size]
    raise KeyError(name)


# ---- CLYT layouts and CLAN animations (read only: enough to preview) -------------------------


@dataclass
class Pic:
    name: str
    alpha: int
    pos: tuple[float, float]  # centre, y up
    size: tuple[float, float]  # scaled
    vtx: list[tuple[int, int, int, int]]  # TL TR BL BR
    mat: int
    uvs: list[list[tuple[float, float]]]  # per coordinate set: TL TR BL BR


@dataclass
class Mat:
    name: str
    tex: list[tuple[int, int, int]]  # (texture index, wrap S, wrap T); wrap 0 clamp, 1 repeat
    trans: list[tuple[float, float]]  # texture matrix translation


@dataclass
class Layout:
    width: float
    height: float
    textures: list[str]
    mats: list[Mat]
    pics: list[Pic]


def read_layout(b: bytes) -> Layout:
    _magic, _bom, hl, _ver, _size, nsec = struct.unpack_from("<4sHHIII", b, 0)
    p = hl
    lay = Layout(0, 0, [], [], [])
    for _ in range(nsec):
        m, sz = struct.unpack_from("<4sI", b, p)
        body = p + 8
        if m == b"lyt1":
            lay.width, lay.height = struct.unpack_from("<ff", b, body + 4)
        elif m == b"txl1":
            n = struct.unpack_from("<I", b, body)[0]
            for o in struct.unpack_from(f"<{n}I", b, body + 4):
                lay.textures.append(b[body + 4 + o :].split(b"\0")[0].decode())
        elif m == b"mat1":
            n = struct.unpack_from("<I", b, body)[0]
            for o in struct.unpack_from(f"<{n}I", b, body + 4):
                q = p + o
                name = b[q : q + 0x14].split(b"\0")[0].decode()
                flags = struct.unpack_from("<I", b, q + 0x30)[0]
                ntex, nmtx = flags & 3, (flags >> 2) & 3
                r = q + 0x34
                tex = []
                for _k in range(ntex):
                    idx, ws, wt = struct.unpack_from("<HBB", b, r)
                    tex.append((idx, ws & 3, wt & 3))
                    r += 4
                trans = []
                for _k in range(nmtx):
                    trans.append(struct.unpack_from("<ff", b, r))
                    r += 20
                lay.mats.append(Mat(name, tex, trans))
        elif m == b"pic1":
            alpha = b[body + 2]
            name = b[body + 4 : body + 0x14].split(b"\0")[0].decode()
            tx, ty = struct.unpack_from("<ff", b, body + 0x1C)
            sx, sy, w, h = struct.unpack_from("<4f", b, body + 0x34)
            vtx = [tuple(b[body + 0x44 + 4 * i : body + 0x48 + 4 * i]) for i in range(4)]
            mat, ntc = struct.unpack_from("<HH", b, body + 0x54)
            uvs = []
            for k in range(ntc):
                f = struct.unpack_from("<8f", b, body + 0x58 + 32 * k)
                uvs.append([(f[0], f[1]), (f[2], f[3]), (f[4], f[5]), (f[6], f[7])])
            lay.pics.append(Pic(name, alpha, (tx, ty), (w * sx, h * sy), vtx, mat, uvs))
        p += sz
    return lay


@dataclass
class Anim:
    frames: int
    loop: bool
    curves: dict  # (target name, tag, index, target) -> (curve type, keys)


def read_anim(b: bytes) -> Anim:
    _magic, _bom, hl, _ver, _size, nsec = struct.unpack_from("<4sHHIII", b, 0)
    p = hl
    anim = Anim(0, False, {})
    for _ in range(nsec):
        m, sz = struct.unpack_from("<4sI", b, p)
        if m == b"pai1":
            frames, loop, _pad, _ntex, nent, entoff = struct.unpack_from("<HBBHHI", b, p + 8)
            anim.frames, anim.loop = frames, bool(loop)
            for eo in struct.unpack_from(f"<{nent}I", b, p + entoff):
                e = p + eo
                name = b[e : e + 0x14].split(b"\0")[0].decode()
                ntag = b[e + 0x14]
                for to in struct.unpack_from(f"<{ntag}I", b, e + 0x18):
                    t = e + to
                    tag = b[t : t + 4].decode()
                    nte = b[t + 4]
                    for teo in struct.unpack_from(f"<{nte}I", b, t + 8):
                        te = t + teo
                        idx, tgt, curve, _p, nkeys, _p2, koff = struct.unpack_from("<BBBBHHI", b, te)
                        if curve == 2:
                            keys = [struct.unpack_from("<fff", b, te + koff + 12 * k) for k in range(nkeys)]
                        else:
                            keys = [struct.unpack_from("<fH", b, te + koff + 8 * k) for k in range(nkeys)]
                        anim.curves[(name, tag, idx, tgt)] = (curve, keys)
        p += sz
    return anim


def curve_at(curve: int, keys: list, f: float) -> float:
    if curve != 2:  # step
        v = keys[0][1]
        for kf, kv in keys:
            if f >= kf:
                v = kv
        return float(v)
    if f <= keys[0][0]:
        return keys[0][1]
    if f >= keys[-1][0]:
        return keys[-1][1]
    for (f0, v0, s0), (f1, v1, s1) in zip(keys, keys[1:]):
        if f0 <= f <= f1 and f1 > f0:
            h = f1 - f0
            t = (f - f0) / h
            return ((2 * t**3 - 3 * t**2 + 1) * v0 + (t**3 - 2 * t**2 + t) * h * s0
                    + (-2 * t**3 + 3 * t**2) * v1 + (t**3 - t**2) * h * s1)  # fmt: skip
    return keys[-1][1]


# ---- CLIM textures --------------------------------------------------------------------------

# BCLIM format codes (not the GPU's enum).
FORMATS = {0: "L8", 1: "A8", 2: "LA4", 3: "LA8", 4: "HILO8", 5: "RGB565", 6: "RGB8", 7: "RGBA5551",
           8: "RGBA4", 9: "RGBA8", 10: "ETC1", 11: "ETC1A4", 12: "L4", 13: "A4"}  # fmt: skip
BPP = {"L8": 8, "A8": 8, "LA4": 8, "LA8": 16, "HILO8": 16, "RGB565": 16, "RGB8": 24, "RGBA5551": 16,
       "RGBA4": 16, "RGBA8": 32, "L4": 4, "A4": 4}  # fmt: skip


def _morton() -> np.ndarray:
    perm = np.empty(64, dtype=np.int64)
    for y in range(8):
        for x in range(8):
            perm[(x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3] = y * 8 + x
    return perm


MORTON = _morton()


@dataclass
class Clim:
    width: int
    height: int
    fmt: str
    data_size: int  # bytes of pixel data at the start of the file


def clim_info(blob: bytes) -> Clim:
    # Footer: "CLIM" header (0x14 bytes) then "imag" block, at the end of the file.
    pos = blob.rfind(b"CLIM")
    if pos < 0:
        raise ValueError("not a CLIM")
    imag = blob.find(b"imag", pos)
    w, h, fmt = struct.unpack_from("<HHI", blob, imag + 8)
    return Clim(w, h, FORMATS.get(fmt, f"?{fmt}"), pos)


def _tex_dims(c: Clim) -> tuple[int, int]:
    # Stored size is the power-of-two texture holding the image.
    def p2(n: int) -> int:
        p = 8
        while p < n:
            p *= 2
        return p

    return p2(c.width), p2(c.height)


def untile(raw: np.ndarray, tw: int, th: int) -> np.ndarray:
    """Values in tile order -> (th, tw) image, first row = top of the texture."""
    t = raw.reshape(th // 8, tw // 8, 64)
    out = np.empty_like(t)
    out[:, :, MORTON] = t
    return out.reshape(th // 8, tw // 8, 8, 8).transpose(0, 2, 1, 3).reshape(th, tw)


def tile(img: np.ndarray) -> np.ndarray:
    th, tw = img.shape
    t = img.reshape(th // 8, 8, tw // 8, 8).transpose(0, 2, 1, 3).reshape(th // 8, tw // 8, 64)
    return t[:, :, MORTON].reshape(-1)


# ---- ETC1 (every texture in the Homebrew logo uses it) -----------------------------------------
#
# Standard ETC1 blocks, but each 64-bit block is stored little-endian, and the
# blocks are grouped into 8x8 tiles: top-left, top-right, bottom-left,
# bottom-right 4x4 block; tiles run row-major from the start of the data.

ETC_TABLE = np.array([[2, 8], [5, 17], [9, 29], [13, 42], [18, 60], [24, 80], [33, 106], [47, 183]], np.int32)
# Pixel index value -> modifier: 0:+a 1:+b 2:-a 3:-b
ETC_MOD = np.stack([ETC_TABLE[:, 0], ETC_TABLE[:, 1], -ETC_TABLE[:, 0], -ETC_TABLE[:, 1]], 1)  # (8, 4)


def _etc1_block_order(tw: int, th: int) -> list[tuple[int, int]]:
    """Top-left pixel (x, y) of each 4x4 block, in storage order."""
    out = []
    for ty in range(0, th, 8):
        for tx in range(0, tw, 8):
            for by, bx in ((0, 0), (0, 4), (4, 0), (4, 4)):
                out.append((tx + bx, ty + by))
    return out


def _etc1_decode_block(v: int) -> np.ndarray:
    diff = (v >> 33) & 1
    flip = (v >> 32) & 1
    cw = ((v >> 37) & 7, (v >> 34) & 7)
    if diff:
        def ext5(x):
            return (x << 3) | (x >> 2)

        def sgn3(x):
            return x - 8 if x & 4 else x

        r1, g1, b1 = (v >> 59) & 31, (v >> 51) & 31, (v >> 43) & 31
        r2, g2, b2 = r1 + sgn3((v >> 56) & 7), g1 + sgn3((v >> 48) & 7), b1 + sgn3((v >> 40) & 7)
        base = [(ext5(r1), ext5(g1), ext5(b1)), (ext5(r2 & 31), ext5(g2 & 31), ext5(b2 & 31))]
    else:
        base = [(((v >> 60) & 15) * 17, ((v >> 52) & 15) * 17, ((v >> 44) & 15) * 17),
                (((v >> 56) & 15) * 17, ((v >> 48) & 15) * 17, ((v >> 40) & 15) * 17)]  # fmt: skip
    out = np.empty((4, 4, 3), np.int32)
    for x in range(4):
        for y in range(4):
            i = x * 4 + y
            idx = ((v >> (16 + i)) & 1) << 1 | ((v >> i) & 1)
            sub = (y >= 2) if flip else (x >= 2)
            m = ETC_MOD[cw[sub], idx]
            out[y, x] = np.clip(np.array(base[sub]) + m, 0, 255)
    return out.astype(np.uint8)


def etc1_decode(data: bytes, tw: int, th: int) -> np.ndarray:
    img = np.zeros((th, tw, 3), np.uint8)
    for k, (x, y) in enumerate(_etc1_block_order(tw, th)):
        v = struct.unpack_from("<Q", data, k * 8)[0]
        img[y : y + 4, x : x + 4] = _etc1_decode_block(v)
    return img


def _etc1_encode_block(px: np.ndarray) -> int:
    """px (4, 4, 3) uint8 -> best 64-bit block over flip, diff and table choices."""
    px = px.astype(np.int32)
    best = (1 << 62, 0)
    for flip in (0, 1):
        halves = [px[:2, :, :], px[2:, :, :]] if flip else [px[:, :2, :], px[:, 2:, :]]
        avgs = [h.reshape(-1, 3).mean(0) for h in halves]
        for diff in (1, 0):
            if diff:
                q = [np.clip(np.rint(a * 31 / 255), 0, 31).astype(np.int32) for a in avgs]
                d = q[1] - q[0]
                if np.any(d < -4) or np.any(d > 3):
                    continue
                bases = [(c << 3) | (c >> 2) for c in q]
            else:
                q = [np.clip(np.rint(a / 17), 0, 15).astype(np.int32) for a in avgs]
                bases = [c * 17 for c in q]
            err_total = 0
            tables, idxs = [], []
            for s in (0, 1):
                h = halves[s].reshape(-1, 3)  # 8 pixels
                cand = np.clip(bases[s][None, None, :] + ETC_MOD[:, :, None], 0, 255)  # (8 tables, 4, 3)
                e = ((h[None, :, None, :] - cand[:, None, :, :]) ** 2).sum(-1)  # (8, 8px, 4)
                pick = e.argmin(-1)  # (8, 8px)
                terr = e.min(-1).sum(-1)  # (8,)
                t = int(terr.argmin())
                err_total += int(terr[t])
                tables.append(t)
                idxs.append(pick[t])
            if err_total < best[0]:
                v = 0
                if diff:
                    dd = (q[1] - q[0]) & 7
                    v |= int(q[0][0]) << 59 | int(dd[0]) << 56 | int(q[0][1]) << 51 | int(dd[1]) << 48
                    v |= int(q[0][2]) << 43 | int(dd[2]) << 40
                else:
                    v |= int(q[0][0]) << 60 | int(q[1][0]) << 56 | int(q[0][1]) << 52 | int(q[1][1]) << 48
                    v |= int(q[0][2]) << 44 | int(q[1][2]) << 40
                v |= tables[0] << 37 | tables[1] << 34 | diff << 33 | flip << 32
                # Pixel order inside each half matches reshape(-1) of that half.
                for s in (0, 1):
                    hh, ww = (2, 4) if flip else (4, 2)
                    for n in range(8):
                        yy, xx = divmod(n, ww)
                        if flip:
                            y, x = yy + 2 * s, xx
                        else:
                            y, x = yy, xx + 2 * s
                        i = x * 4 + y
                        val = int(idxs[s][n])
                        v |= ((val >> 1) & 1) << (16 + i) | (val & 1) << i
                best = (err_total, v)
    return best[1]


def etc1_encode(img: np.ndarray) -> bytes:
    th, tw = img.shape[:2]
    out = bytearray()
    for x, y in _etc1_block_order(tw, th):
        out += struct.pack("<Q", _etc1_encode_block(img[y : y + 4, x : x + 4, :3]))
    return bytes(out)


def decode_rgba(blob: bytes) -> tuple[np.ndarray, Clim]:
    """CLIM -> RGBA uint8 (th, tw, 4) of the whole stored texture (top row first)."""
    c = clim_info(blob)
    tw, th = _tex_dims(c)
    n = tw * th
    if c.fmt == "ETC1":
        rgba = np.full((th, tw, 4), 255, np.uint8)
        rgba[..., :3] = etc1_decode(blob, tw, th)
        return rgba, c
    if c.fmt in ("A4", "L4"):
        raw = np.frombuffer(blob, np.uint8, n // 2)
        v = np.empty(n, np.uint8)
        v[0::2] = raw & 15
        v[1::2] = raw >> 4
        v = untile(v * 17, tw, th)
        rgba = np.zeros((th, tw, 4), np.uint8)
        if c.fmt == "A4":
            rgba[..., :3] = 255
            rgba[..., 3] = v
        else:
            rgba[..., :3] = v[..., None]
            rgba[..., 3] = 255
    elif c.fmt in ("A8", "L8"):
        v = untile(np.frombuffer(blob, np.uint8, n).copy(), tw, th)
        rgba = np.zeros((th, tw, 4), np.uint8)
        rgba[..., :3] = 255 if c.fmt == "A8" else v[..., None]
        rgba[..., 3] = v if c.fmt == "A8" else 255
    elif c.fmt == "LA4":
        raw = untile(np.frombuffer(blob, np.uint8, n).copy(), tw, th)
        rgba = np.zeros((th, tw, 4), np.uint8)
        rgba[..., :3] = ((raw >> 4) * 17)[..., None]
        rgba[..., 3] = (raw & 15) * 17
    elif c.fmt == "LA8":
        raw = untile(np.frombuffer(blob, "<u2", n).copy(), tw, th)
        rgba = np.zeros((th, tw, 4), np.uint8)
        rgba[..., :3] = (raw >> 8).astype(np.uint8)[..., None]
        rgba[..., 3] = (raw & 0xFF).astype(np.uint8)
    elif c.fmt == "RGBA4":
        raw = untile(np.frombuffer(blob, "<u2", n).copy(), tw, th)
        rgba = np.stack([(raw >> 12) & 15, (raw >> 8) & 15, (raw >> 4) & 15, raw & 15], -1).astype(np.uint8) * 17
    elif c.fmt == "RGB565":
        raw = untile(np.frombuffer(blob, "<u2", n).copy(), tw, th)
        rgba = np.stack([((raw >> 11) & 31) * 255 // 31, ((raw >> 5) & 63) * 255 // 63, (raw & 31) * 255 // 31,
                         np.full_like(raw, 255)], -1).astype(np.uint8)  # fmt: skip
    elif c.fmt == "RGBA8":
        raw = untile(np.frombuffer(blob, "<u4", n).copy(), tw, th)
        rgba = np.stack([(raw >> 24) & 255, (raw >> 16) & 255, (raw >> 8) & 255, raw & 255], -1).astype(np.uint8)
    else:
        raise ValueError(f"format {c.fmt} not supported")
    return rgba, c


def encode_rgba(rgba: np.ndarray, like: bytes) -> bytes:
    """RGBA (th, tw, 4) -> a CLIM with the same header, size and format as `like`."""
    c = clim_info(like)
    tw, th = _tex_dims(c)
    if rgba.shape[:2] != (th, tw):
        raise ValueError(f"need {tw}x{th}, got {rgba.shape[1]}x{rgba.shape[0]}")
    q = lambda v, bits: (np.rint(v.astype(np.float32) * ((1 << bits) - 1) / 255.0)).astype(np.uint32)  # noqa: E731
    r, g, b, a = (rgba[..., i] for i in range(4))
    lum = (0.299 * r + 0.587 * g + 0.114 * b).astype(np.uint8)
    if c.fmt == "ETC1":
        data = etc1_encode(rgba[..., :3])
    elif c.fmt == "A4":
        v = tile(q(a, 4).astype(np.uint8))
        data = (v[0::2] | (v[1::2] << 4)).astype(np.uint8).tobytes()
    elif c.fmt == "L4":
        v = tile(q(lum, 4).astype(np.uint8))
        data = (v[0::2] | (v[1::2] << 4)).astype(np.uint8).tobytes()
    elif c.fmt == "A8":
        data = tile(a.astype(np.uint8)).astype(np.uint8).tobytes()
    elif c.fmt == "L8":
        data = tile(lum).astype(np.uint8).tobytes()
    elif c.fmt == "LA4":
        data = tile(((q(lum, 4) << 4) | q(a, 4)).astype(np.uint8)).astype(np.uint8).tobytes()
    elif c.fmt == "LA8":
        data = tile(((lum.astype(np.uint32) << 8) | a).astype(np.uint16)).astype("<u2").tobytes()
    elif c.fmt == "RGBA4":
        v = (q(r, 4) << 12) | (q(g, 4) << 8) | (q(b, 4) << 4) | q(a, 4)
        data = tile(v.astype(np.uint16)).astype("<u2").tobytes()
    elif c.fmt == "RGB565":
        v = (q(r, 5) << 11) | (q(g, 6) << 5) | q(b, 5)
        data = tile(v.astype(np.uint16)).astype("<u2").tobytes()
    elif c.fmt == "RGBA8":
        v = (r.astype(np.uint32) << 24) | (g.astype(np.uint32) << 16) | (b.astype(np.uint32) << 8) | a
        data = tile(v.astype(np.uint32)).astype("<u4").tobytes()
    else:
        raise ValueError(f"format {c.fmt} not supported")
    if len(data) != c.data_size:
        raise ValueError(f"encoded {len(data)} bytes, expected {c.data_size}")
    return data + like[c.data_size :]  # same footer
