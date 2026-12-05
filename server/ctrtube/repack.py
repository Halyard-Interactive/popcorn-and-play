"""MPEG-TS segment from ffmpeg -> the framed segment the 3DS reads ("CTS1").

The 3DS has no demuxer: it gets each video frame as a list of NAL units
(each with the 3-byte 00 00 01 prefix the hardware decoder wants) and each
MP3 frame on its own, every one with a media timestamp in milliseconds.
Repacking happens per request, so changing this format never invalidates the
transcode cache.

Layout (little-endian), header 64 bytes:
  0  'CTS1'           4  u16 version, u16 header size
  8  u32 segment      12 u32 epoch (ffmpeg run; the 3DS resets its MP3 decoder on change)
  16 u32 flags        bit 0: last segment of the video, bit 1: starts with a keyframe
  20 s32 start_ms     media time of the segment start
  24 u16 coded w, h   28 u16 visible w, h (top-left of the coded frame)
  32 u16 fps num, den 36 u32 video frames   40 u32 audio frames
  44 u32 audio rate   48 u16 channels, u16 0
  52 u32 video offset 56 u32 audio offset   60 u32 0
Video record: u32 size of the rest, s32 pts_ms, u16 nal count, u16 flags
              (bit 0 keyframe), then per NAL: u32 length, bytes. Padded to 4.
Audio record: u16 length, u16 0, s32 pts_ms, bytes. Padded to 4.
Sound only (visible size 0x0, no video records): the MPEG-TS timestamps are
already media time (see transcode.audio_args), so they are used as they are.
"""

from __future__ import annotations

import struct
from dataclasses import dataclass, field

MAGIC = b"CTS1"
VERSION = 1
HEADER = 64
TS = 188
KEEP_NALS = {1, 5, 7, 8}  # slices, IDR, SPS, PPS (no SEI/AUD: the decoder doesn't need them)

MP3_BITRATES = [0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320]  # MPEG-1 layer III, kbps
MP3_BITRATES_V2 = [0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160]
MP3_RATES = {3: [44100, 48000, 32000], 2: [22050, 24000, 16000], 0: [11025, 12000, 8000]}


@dataclass
class VideoMeta:
    coded_w: int
    coded_h: int
    vis_w: int
    vis_h: int
    fps_num: int
    fps_den: int


@dataclass
class Pes:
    pts: int | None
    data: bytearray = field(default_factory=bytearray)


def _pts(b: bytes, i: int) -> int:
    return ((b[i] >> 1) & 7) << 30 | b[i + 1] << 22 | (b[i + 2] >> 1) << 15 | b[i + 3] << 7 | b[i + 4] >> 1


def demux(ts: bytes) -> tuple[list[Pes], list[Pes]]:
    """(video PES list, audio PES list) from an MPEG-TS segment."""
    pmt_pid = None
    vpid = apid = None
    cur: dict[int, Pes] = {}
    out: dict[int, list[Pes]] = {}
    for off in range(0, len(ts) - TS + 1, TS):
        p = ts[off : off + TS]
        if p[0] != 0x47:
            continue
        pid = (p[1] & 0x1F) << 8 | p[2]
        pusi = p[1] & 0x40
        afc = (p[3] >> 4) & 3
        i = 4
        if afc & 2:
            i += 1 + p[4]
        if not afc & 1 or i >= TS:
            continue
        payload = p[i:]
        if pid == 0 and pusi:  # PAT
            s = 1 + payload[0]
            sec_len = (payload[s + 1] & 0x0F) << 8 | payload[s + 2]
            for k in range(s + 8, s + 3 + sec_len - 4, 4):
                if (payload[k] << 8 | payload[k + 1]) != 0:
                    pmt_pid = (payload[k + 2] & 0x1F) << 8 | payload[k + 3]
            continue
        if pid == pmt_pid and pusi:
            s = 1 + payload[0]
            sec_len = (payload[s + 1] & 0x0F) << 8 | payload[s + 2]
            info_len = (payload[s + 10] & 0x0F) << 8 | payload[s + 11]
            k = s + 12 + info_len
            end = s + 3 + sec_len - 4
            while k < end:
                stype = payload[k]
                epid = (payload[k + 1] & 0x1F) << 8 | payload[k + 2]
                es_len = (payload[k + 3] & 0x0F) << 8 | payload[k + 4]
                if stype == 0x1B:
                    vpid = epid
                elif stype in (0x03, 0x04):
                    apid = epid
                k += 5 + es_len
            continue
        if pid not in (vpid, apid):
            continue
        if pusi:
            if payload[:3] != b"\0\0\1":
                continue
            flags = payload[7]
            hlen = payload[8]
            pts = _pts(payload, 9) if flags & 0x80 else None
            pes = Pes(pts)
            pes.data += payload[9 + hlen :]
            cur[pid] = pes
            out.setdefault(pid, []).append(pes)
        elif pid in cur:
            cur[pid].data += payload
    return out.get(vpid, []), out.get(apid, [])


def split_nals(au: bytes) -> list[bytes]:
    """Annex B access unit -> NAL payloads (without start codes)."""
    nals = []
    i = au.find(b"\0\0\1")
    while i >= 0:
        start = i + 3
        j = au.find(b"\0\0\1", start)
        end = len(au) if j < 0 else j
        nal = au[start:end]
        # A 4-byte start code leaves a trailing zero on the previous NAL.
        while nal and nal[-1] == 0 and j >= 0:
            nal = nal[:-1]
        if nal:
            nals.append(bytes(nal))
        i = j
    return nals


def mp3_frames(pes_list: list[Pes]) -> list[tuple[int | None, bytes, int, int]]:
    """(pts of the PES the frame starts in or None, frame, sample rate, channels)."""
    stream = bytearray()
    marks: dict[int, int | None] = {}  # stream offset where a PES starts -> its pts
    for pes in pes_list:
        marks.setdefault(len(stream), pes.pts)
        stream += pes.data
    frames = []
    i = 0
    while i + 4 <= len(stream):
        h = int.from_bytes(stream[i : i + 4], "big")
        if (h >> 21) & 0x7FF != 0x7FF:
            i += 1
            continue
        ver = (h >> 19) & 3
        layer = (h >> 17) & 3
        br_i = (h >> 12) & 15
        sr_i = (h >> 10) & 3
        pad = (h >> 9) & 1
        ch = 1 if ((h >> 6) & 3) == 3 else 2
        if layer != 1 or br_i in (0, 15) or sr_i == 3 or ver == 1:
            i += 1
            continue
        rate = MP3_RATES[ver][sr_i]
        if ver == 3:
            size = 144 * MP3_BITRATES[br_i] * 1000 // rate + pad
        else:
            size = 72 * MP3_BITRATES_V2[br_i] * 1000 // rate + pad
        if i + size > len(stream):
            break
        # A frame takes the PES timestamp only if that PES starts with it.
        frames.append((marks.get(i), bytes(stream[i : i + size]), rate, ch))
        i += size
    return frames


def _pad4(b: bytearray) -> None:
    while len(b) % 4:
        b.append(0)


def repack(ts: bytes, segment: int, epoch: int, seg_ms: int, meta: VideoMeta, last: bool) -> bytes:
    vpes, apes = demux(ts)
    start_ms = segment * seg_ms
    audio_only = meta.vis_w == 0 and not vpes
    ref = next((p.pts for p in vpes if p.pts is not None), None)
    if ref is None:
        ref = next((p.pts for p in apes if p.pts is not None), 0)
    if audio_only:
        ref, start_ms = 0, 0

    def ms(pts: int) -> int:
        d = pts - ref
        if d < -(1 << 32):
            d += 1 << 33  # 33-bit wrap
        return start_ms + round(d / 90)

    video = bytearray()
    nv = 0
    first_key = False
    fps_ms = 1000 * meta.fps_den / meta.fps_num if meta.fps_num else 33.3
    last_pts = None
    for k, pes in enumerate(vpes):
        nals = [n for n in split_nals(bytes(pes.data)) if n[0] & 0x1F in KEEP_NALS]
        if not nals:
            continue
        key = any(n[0] & 0x1F == 5 for n in nals)
        if nv == 0:
            first_key = key
        pts_ms = ms(pes.pts) if pes.pts is not None else (last_pts + fps_ms if last_pts is not None else start_ms)
        last_pts = pts_ms
        body = bytearray(struct.pack("<iHH", int(round(pts_ms)), len(nals), 1 if key else 0))
        for n in nals:
            body += struct.pack("<I", len(n) + 3) + b"\0\0\1" + n
        video += struct.pack("<I", len(body)) + body
        _pad4(video)
        nv += 1

    audio = bytearray()
    na = 0
    rate, chans = 0, 0
    next_ms = None
    for pts, frame, r, c in mp3_frames(apes):
        rate, chans = r, c
        f_ms = ms(pts) if pts is not None else (next_ms if next_ms is not None else start_ms)
        next_ms = f_ms + 1152 * 1000 / r
        audio += struct.pack("<HHi", len(frame), 0, int(round(f_ms))) + frame
        _pad4(audio)
        na += 1

    flags = (1 if last else 0) | (2 if first_key else 0)
    header = struct.pack(
        "<4sHHIIIiHHHHHHIIIHHIII",
        MAGIC, VERSION, HEADER, segment, epoch, flags, segment * seg_ms,
        meta.coded_w, meta.coded_h, meta.vis_w, meta.vis_h, meta.fps_num, meta.fps_den,
        nv, na, rate, chans, 0, HEADER, HEADER + len(video), 0,
    )  # fmt: skip
    assert len(header) == HEADER
    return header + bytes(video) + bytes(audio)


def unpack(blob: bytes) -> dict:
    """Read a CTS1 segment back (tests and debugging)."""
    (magic, ver, hsize, seg, epoch, flags, start_ms, cw, ch, vw, vh, fn, fd, nv, na, rate, chans, _r, voff,
     aoff, _r2) = struct.unpack_from("<4sHHIIIiHHHHHHIIIHHIII", blob, 0)  # fmt: skip
    assert magic == MAGIC and ver == VERSION
    frames = []
    p = voff
    for _ in range(nv):
        size = struct.unpack_from("<I", blob, p)[0]
        pts, nn, fl = struct.unpack_from("<iHH", blob, p + 4)
        q = p + 12
        nals = []
        for _ in range(nn):
            ln = struct.unpack_from("<I", blob, q)[0]
            nals.append(blob[q + 4 : q + 4 + ln])
            q += 4 + ln
        frames.append({"pts": pts, "key": bool(fl & 1), "nals": nals})
        p += 4 + size
        p += -p % 4
    audio = []
    p = aoff
    for _ in range(na):
        ln, _z, pts = struct.unpack_from("<HHi", blob, p)
        audio.append({"pts": pts, "data": blob[p + 8 : p + 8 + ln]})
        p += 8 + ln
        p += -p % 4
    return {"segment": seg, "epoch": epoch, "last": bool(flags & 1), "key_start": bool(flags & 2),
            "start_ms": start_ms, "coded": (cw, ch), "visible": (vw, vh), "fps": (fn, fd),
            "rate": rate, "channels": chans, "video": frames, "audio": audio}  # fmt: skip
