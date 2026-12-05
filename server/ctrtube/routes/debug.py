"""/debug/*: logs, stats, start-up reports and screenshots sent by the 3DS.

The 3DS posts accept requests without a token on purpose: they must work even
when pairing is what's broken. They only write to size-capped files.

Screenshots: POST /debug/want-shot (from this machine only) asks the 3DS for
one; the next stats reply carries {"cmd": "shot"}, and the 3DS posts both
screens to /debug/shot. They land in data/logs/shots/ as PNG.
"""

from __future__ import annotations

import json
import struct
import time
from collections import deque
from pathlib import Path

import numpy as np
from fastapi import APIRouter, Depends, HTTPException, Query, Request
from PIL import Image

from ..config import SERVER_DIR, settings
from ..netinfo import from_this_pc
from ..pairing import lan_or_device, require_device

# Open without a token at home (pairing itself may be what's broken); over a
# tunnel only paired devices may post.
router = APIRouter(dependencies=[Depends(lan_or_device)])

MAX_BODY = 64 * 1024
MAX_SHOT = 2 * 1024 * 1024
_want_shot = False


def _append(path: Path, text: str) -> None:
    if path.exists() and path.stat().st_size > settings.log_cap_bytes:
        path.replace(path.with_suffix(path.suffix + ".1"))
    with path.open("a", encoding="utf-8") as f:
        f.write(text)


async def _body(request: Request, limit: int = MAX_BODY) -> bytes:
    from starlette.requests import ClientDisconnect

    try:
        body = await request.body()
    except ClientDisconnect as e:  # the 3DS went away mid-post (sleep, a crash): nothing to keep
        raise HTTPException(status_code=400, detail="Client went away") from e
    if len(body) > limit:
        raise HTTPException(status_code=413, detail="Too large")
    return body


def _stamp() -> str:
    return time.strftime("%H:%M:%S")


@router.post("/debug/log")
async def device_log(request: Request) -> dict:
    text = (await _body(request)).decode("utf-8", "replace")
    lines = [ln for ln in text.splitlines() if ln.strip()]
    stamped = "".join(f"{_stamp()} {ln}\n" for ln in lines)
    _append(settings.logs_dir / "device.log", stamped)
    for ln in lines:
        print(f"[3ds] {ln}", flush=True)
    return {"ok": True}


@router.post("/debug/stats")
async def device_stats(request: Request) -> dict:
    try:
        data = json.loads(await _body(request))
    except json.JSONDecodeError:
        raise HTTPException(status_code=400, detail="Bad JSON") from None
    data["server_time"] = time.time()
    _append(settings.logs_dir / "stats.jsonl", json.dumps(data, separators=(",", ":")) + "\n")
    summary = " ".join(f"{k}={v}" for k, v in data.items() if not isinstance(v, (list, dict)) and k != "server_time")
    print(f"[stats] {summary}", flush=True)
    global _want_shot
    if _want_shot:
        _want_shot = False
        return {"ok": True, "cmd": "shot"}
    return {"ok": True}


@router.post("/debug/report")
async def device_report(request: Request) -> dict:
    try:
        data = json.loads(await _body(request))
    except json.JSONDecodeError:
        raise HTTPException(status_code=400, detail="Bad JSON") from None
    data["server_time"] = time.time()
    text = json.dumps(data, indent=2)
    (settings.logs_dir / "selfreport.json").write_text(text, encoding="utf-8")
    _append(settings.logs_dir / "selfreports.jsonl", json.dumps(data, separators=(",", ":")) + "\n")
    print(f"[report]\n{text}", flush=True)
    return {"ok": True}


@router.get("/debug/tail", dependencies=[Depends(require_device)])
async def tail(n: int = Query(50, ge=1, le=500)) -> dict:
    def last(path: Path) -> list[str]:
        if not path.exists():
            return []
        with path.open(encoding="utf-8", errors="replace") as f:
            return [ln.rstrip("\n") for ln in deque(f, maxlen=n)]

    return {"log": last(settings.logs_dir / "device.log"), "stats": last(settings.logs_dir / "stats.jsonl")}


def _local(request: Request) -> bool:
    return from_this_pc(request) or (request.client is not None and request.client.host == "testclient")


EXC_TYPES = {0: "FIQ", 1: "undefined instruction", 2: "prefetch abort", 3: "data abort"}
REG_NAMES = [f"r{i}" for i in range(13)] + ["sp", "lr", "pc", "cpsr", "dfsr", "ifsr", "far", "fpexc", "fpinst", "fpinst2"]


def parse_luma_dump(data: bytes) -> dict:
    """Luma3DS exception dump: header, registers, code, stack, process name and title."""
    magic = struct.unpack_from("<II", data, 0)
    if magic != (0xDEADC0DE, 0xDEADCAFE):
        raise ValueError("not a Luma dump")
    # Header (40 bytes): magic, u16 minor, u16 major, u32 processor (low half) and
    # core (high half), type, total size, then the sizes of the four parts.
    minor, major, proc_core, etype, total, reg_size, code_size, stack_size, extra_size = struct.unpack_from(
        "<HHIIIIIII", data, 8)
    head = 40
    regs = struct.unpack_from(f"<{reg_size // 4}I", data, head)
    out = {"version": f"{major}.{minor}", "processor": proc_core & 0xFFFF, "core": proc_core >> 16,
           "type": EXC_TYPES.get(etype, str(etype)),
           "registers": {REG_NAMES[i] if i < len(REG_NAMES) else f"x{i}": f"0x{v:08X}" for i, v in enumerate(regs)}}
    extra = data[head + reg_size + code_size + stack_size :][:extra_size]
    if len(extra) >= 16:
        out["process"] = extra[:8].split(b"\0")[0].decode("ascii", "replace")
        out["title"] = f"{struct.unpack_from('<Q', extra, 8)[0]:016X}"
    stack = data[head + reg_size + code_size :][:stack_size]
    out["stack_words"] = [f"0x{w:08X}" for w in struct.unpack_from(f"<{min(len(stack) // 4, 64)}I", stack, 0)]
    return out


def _addr2line(elf: Path, addrs: list[str]) -> list[str]:
    import shutil as _sh
    import subprocess as _sp

    tool = _sh.which("arm-none-eabi-addr2line") or r"C:\devkitPro\devkitARM\bin\arm-none-eabi-addr2line.exe"
    if not elf.exists() or not Path(tool).exists():
        return []
    res = _sp.run([tool, "-f", "-C", "-p", "-e", str(elf), *addrs], capture_output=True, text=True, timeout=20)
    return res.stdout.strip().splitlines()


@router.post("/debug/crash")
async def crash(request: Request, name: str = Query("dump.dmp", max_length=64), build: int = Query(0)) -> dict:
    """A Luma3DS crash dump from the 3DS, sent at the next start after a crash."""
    body = await _body(request, 1024 * 1024)
    safe = "".join(c for c in name if c.isalnum() or c in "._-") or "dump.dmp"
    out = settings.logs_dir / "crashes"
    out.mkdir(parents=True, exist_ok=True)
    (out / f"{build}-{safe}").write_bytes(body)
    try:
        info = parse_luma_dump(body)
    except (ValueError, struct.error) as e:
        print(f"[crash] {safe}: unreadable ({e})", flush=True)
        return {"ok": True}
    regs = info["registers"]
    lines = _addr2line(SERVER_DIR.parent / "client" / "elf" / f"{build}.elf", [regs.get("pc", "0"), regs.get("lr", "0")])
    info["where"] = lines
    (out / f"{build}-{safe}.json").write_text(json.dumps(info, indent=1), encoding="utf-8")
    print(f"[crash] {safe} build {build}: {info.get('process')} {info['type']} pc={regs.get('pc')} lr={regs.get('lr')} "
          f"far={regs.get('far')} {' | '.join(lines)}", flush=True)
    return {"ok": True}


@router.post("/debug/want-shot")
async def want_shot(request: Request) -> dict:
    """Ask the 3DS for a screenshot (only from this machine)."""
    if not _local(request):
        raise HTTPException(status_code=403, detail="Local only")
    global _want_shot
    _want_shot = True
    return {"ok": True, "note": "arrives with the next stats post (within ~5 s)"}


def _screen(raw: bytes, fb_w: int, fb_h: int) -> Image.Image:
    """GPU framebuffer -> upright image. The 3DS LCDs are portrait panels: the
    buffer is fb_w (240) wide and fb_h (400/320) tall, with the visible image
    turned 90 degrees. Pixels are RGBA8 stored as A, B, G, R bytes."""
    a = np.frombuffer(raw, dtype=np.uint8).reshape(fb_h, fb_w, 4)
    rgb = a[:, :, [3, 2, 1]]
    return Image.fromarray(np.ascontiguousarray(np.rot90(rgb, 1)), "RGB")


@router.post("/debug/shot")
async def shot(request: Request) -> dict:
    body = await _body(request, MAX_SHOT)
    if len(body) < 12 or body[:4] != b"SHT1":
        raise HTTPException(status_code=400, detail="Bad screenshot")
    tw, th, bw, bh = struct.unpack_from("<HHHH", body, 4)
    if not all(8 <= v <= 1024 for v in (tw, th, bw, bh)):
        raise HTTPException(status_code=400, detail="Bad screenshot size")
    top_len, bot_len = tw * th * 4, bw * bh * 4
    if len(body) != 12 + top_len + bot_len:
        raise HTTPException(status_code=400, detail="Bad screenshot size")
    top = _screen(body[12 : 12 + top_len], tw, th)
    bottom = _screen(body[12 + top_len :], bw, bh)
    out = Image.new("RGB", (top.width, top.height + bottom.height), (0, 0, 0))
    out.paste(top, (0, 0))
    out.paste(bottom, ((top.width - bottom.width) // 2, top.height))
    shots = settings.logs_dir / "shots"
    shots.mkdir(parents=True, exist_ok=True)
    name = time.strftime("shot-%Y%m%d-%H%M%S.png")
    out.save(shots / name)
    out.save(shots / "latest.png")
    print(f"[shot] saved {name}", flush=True)
    return {"ok": True, "file": name}
