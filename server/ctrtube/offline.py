"""Downloads for watching with no connection: this PC converts a whole video once, the 3DS copies it to
its SD card and plays it from there.

A download is a folder, data/offline/<id>_<quality>/:
    video.ctp   the 3DS segments one after another (the same CTS1 segments /stream serves)
    index.bin   per segment: u32 offset, u32 length (little-endian)
    info.json   what /play answers for the video, so the 3DS's player reads it the same way
    <id>_<w>x<h>[b]_v2.ctx   thumbnails at the sizes the 3DS shows (named like its own cache)

Converting is done once, slowly and carefully (no one is waiting to watch it yet): a slower x264
preset gives a better picture for the same size. "Ultra" downloads are made from the 1080p version,
like Ultra+ when streaming, at Ultra's size, so they look as good as the screen can show without
the bigger files. Once a 3DS says it has saved a download, the copy here is deleted; its record
stays, so the dashboard can list it and remove it from that 3DS.
"""

from __future__ import annotations

import asyncio
import json
import shutil
import struct
import time
from pathlib import Path

from . import db, devices, sponsor, thumbsvc, transcode, ytinfo
from .config import settings

QUALITIES = ("audio", "low", "std", "high", "ultra")
# Typical sizes (whole kbit/s, picture and sound), for estimates on the 3DS and the dashboard.
KBPS = {"audio": 130, "low": 420, "std": 800, "high": 1500, "ultra": 2100}
THUMBS = [(96, 54, False), (272, 153, False), (80, 45, True), (320, 180, False)]
FILES = ("video.ctp", "index.bin", "info.json")
SEGMENT_WAIT = 600  # seconds for one segment at most (a slow source, a slow preset)

_wake = asyncio.Event()
_cancelled: set[tuple[str, str]] = set()


def folder(video_id: str, quality: str) -> Path:
    return settings.data_dir / "offline" / f"{video_id}_{quality}"


def thumb_name(video_id: str, w: int, h: int, blur: bool) -> str:
    return f"{video_id}_{w}x{h}{'b' if blur else ''}_v2.ctx"


def file_names(video_id: str) -> list[str]:
    return [*FILES, *(thumb_name(video_id, w, h, b) for w, h, b in THUMBS)]


def estimate_bytes(duration: float, quality: str) -> int:
    return int(max(0.0, duration) * KBPS.get(quality, 800) * 1000 / 8)


# ---- the records ---------------------------------------------------------------------------------


def _row(r) -> dict:
    saved = [int(x) for x in (r["saved_on"] or "").split(",") if x]
    return {"id": r["video_id"], "quality": r["quality"], "title": r["title"], "channel": r["channel"],
            "duration": r["duration"], "state": r["state"], "progress": round(r["progress"], 3), "size": r["size"],
            "error": r["error"], "saved_on": saved, "remove": bool(r["remove"]), "created_at": r["created_at"],
            "estimate": estimate_bytes(r["duration"], r["quality"])}  # fmt: skip


def items() -> list[dict]:
    with db.connect() as con:
        rows = con.execute("SELECT * FROM offline ORDER BY created_at DESC").fetchall()
    return [_row(r) for r in rows]


def get(video_id: str, quality: str) -> dict | None:
    with db.connect() as con:
        r = con.execute("SELECT * FROM offline WHERE video_id = ? AND quality = ?", (video_id, quality)).fetchone()
    return _row(r) if r else None


def _update(video_id: str, quality: str, **fields) -> None:
    fields["updated_at"] = int(time.time())
    cols = ", ".join(f"{k} = ?" for k in fields)
    with db.connect() as con:
        con.execute(f"UPDATE offline SET {cols} WHERE video_id = ? AND quality = ?",
                    (*fields.values(), video_id, quality))  # fmt: skip


def request(video_id: str, quality: str, device: int = 0, title: str = "", channel: str = "",
            duration: float = 0) -> dict:  # fmt: skip
    """Queue a download (or bring back a failed one). Returns its record."""
    if quality not in QUALITIES:
        raise ValueError("unknown quality")
    _cancelled.discard((video_id, quality))  # asked for again after being stopped
    now = int(time.time())
    with db.connect() as con:
        r = con.execute("SELECT state FROM offline WHERE video_id = ? AND quality = ?", (video_id, quality)).fetchone()
        if r is None:
            con.execute(
                "INSERT INTO offline(video_id, quality, title, channel, duration, state, requested_by, created_at, "
                "updated_at) VALUES(?, ?, ?, ?, ?, 'queued', ?, ?, ?)",
                (video_id, quality, title[:200], channel[:100], float(duration or 0), device, now, now),
            )
        elif r["state"] == "failed":
            con.execute("UPDATE offline SET state = 'queued', error = '', progress = 0, updated_at = ? "
                        "WHERE video_id = ? AND quality = ?", (now, video_id, quality))  # fmt: skip
        elif r["state"] == "saved":
            # Saved on some 3DS already; another one wants it too: make the files again.
            con.execute("UPDATE offline SET state = 'queued', progress = 0, remove = 0, updated_at = ? "
                        "WHERE video_id = ? AND quality = ?", (now, video_id, quality))  # fmt: skip
    _wake.set()
    return get(video_id, quality) or {}


def mark_saved(video_id: str, quality: str, device: int) -> None:
    """A 3DS has the download on its card: note it, and delete the copy here."""
    it = get(video_id, quality)
    if not it:
        return
    saved = sorted({*it["saved_on"], device})
    _update(video_id, quality, state="saved", saved_on=",".join(map(str, saved)))
    shutil.rmtree(folder(video_id, quality), ignore_errors=True)


def mark_removed(video_id: str, quality: str, device: int) -> None:
    """A 3DS deleted its copy (asked to by the dashboard, or by its owner)."""
    it = get(video_id, quality)
    if not it:
        return
    saved = [d for d in it["saved_on"] if d != device]
    if saved or it["state"] in ("queued", "converting", "ready"):
        _update(video_id, quality, saved_on=",".join(map(str, saved)), remove=int(bool(saved) and it["remove"]))
    else:
        delete(video_id, quality)


def remove_everywhere(video_id: str, quality: str) -> None:
    """From the dashboard: stop or delete the download here, and have every 3DS that saved it delete it."""
    it = get(video_id, quality)
    if not it:
        return
    _cancelled.add((video_id, quality))
    shutil.rmtree(folder(video_id, quality), ignore_errors=True)
    if it["saved_on"]:
        _update(video_id, quality, state="saved", remove=1)
    else:
        delete(video_id, quality)


def delete(video_id: str, quality: str) -> None:
    _cancelled.add((video_id, quality))
    with db.connect() as con:
        con.execute("DELETE FROM offline WHERE video_id = ? AND quality = ?", (video_id, quality))
    shutil.rmtree(folder(video_id, quality), ignore_errors=True)


def note_storage(device: int, free: int, total: int, used: int) -> None:
    db.kv_set(f"sd:{device}", json.dumps({"free": free, "total": total, "used": used, "at": int(time.time())}))


def storage(device: int) -> dict | None:
    raw = db.kv_get(f"sd:{device}")
    try:
        return json.loads(raw) if raw else None
    except ValueError:
        return None


def parse_video(text: str) -> str | None:
    """A video id from a YouTube link (watch, youtu.be, shorts, embed, live) or the id itself."""
    import re

    text = text.strip()
    for pattern in (r"(?:v=|youtu\.be/|/shorts/|/embed/|/live/)([A-Za-z0-9_-]{11})", r"^([A-Za-z0-9_-]{11})$"):
        m = re.search(pattern, text)
        if m and ytinfo.valid_id(m.group(1)):
            return m.group(1)
    return None


def for_device(device: int) -> list[dict]:
    """The list as a 3DS sees it: what it saved, what it should remove, what's on its way."""
    out = []
    for it in items():
        mine = device in it["saved_on"]
        if it["remove"] and not mine:
            continue
        out.append({**{k: it[k] for k in ("id", "quality", "title", "channel", "duration", "state", "progress", "size",
                                         "error", "estimate")},
                    "saved": mine, "remove": it["remove"] and mine,
                    "files": [{"name": n, "size": (folder(it["id"], it["quality"]) / n).stat().st_size}
                              for n in file_names(it["id"]) if (folder(it["id"], it["quality"]) / n).exists()]
                    if it["state"] == "ready" else []})  # fmt: skip
    return out


# ---- converting ----------------------------------------------------------------------------------


def _lang(device: int) -> str:
    v = (devices.view(device) or {}).get("values", {}) if device else {}
    lang = v.get("audio_lang") or ""
    return "" if lang == "orig" else str(lang or v.get("console_lang") or "").lower()[:12]


async def _convert(video_id: str, quality: str, device: int) -> None:
    final = folder(video_id, quality)
    work = final.with_name(final.name + ".part")
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True, exist_ok=True)
    s, info = await transcode.open_session(video_id, "dl-" + quality, _lang(device))
    try:
        det = ytinfo.details(info)
        _update(video_id, quality, title=det["title"][:200], channel=det["channel"][:100], duration=float(s.duration))
        total = max(1, s.segments)
        index: list[tuple[int, int]] = []
        last_note = 0.0
        with open(work / "video.ctp", "wb") as out:
            offset = 0
            for n in range(total + 1):
                if (video_id, quality) in _cancelled:
                    raise asyncio.CancelledError
                data = await s.segment(n, timeout=SEGMENT_WAIT)
                if data is None:
                    break
                out.write(data)
                index.append((offset, len(data)))
                offset += len(data)
                if time.time() - last_note > 1.5:
                    last_note = time.time()
                    _update(video_id, quality, progress=min(0.99, (n + 1) / total), size=offset)
        if not index:
            raise RuntimeError("the video gave no segments")
        (work / "index.bin").write_bytes(b"".join(struct.pack("<II", o, ln) for o, ln in index))
        try:
            skips = await asyncio.wait_for(sponsor.segments(video_id), timeout=15)
        except Exception:  # noqa: BLE001 - offline copies just don't skip
            skips = []
        answer = {
            "session": "", "duration": s.duration, "seg_ms": transcode.SEG * 1000, "segments": len(index), "resume": 0,
            "quality": quality,
            "video": {"w": transcode.CODED_W, "h": transcode.CODED_H, "vis_w": s.vis[0], "vis_h": s.vis[1],
                      "fps": s.fps, "kbps": s.profile.maxrate // 1000},
            "audio": {"rate": transcode.AUDIO_RATE, "channels": 2, "kbps": s.profile.abr, "lang": s.audio_lang},
            **{k: det[k] for k in ("title", "channel", "channel_id", "views", "likes", "published", "subscribers")},
            "description": det["description"][:1500], "saved": False, "subscribed": False, "like": "",
            "account": False, "chapters": ytinfo.chapters(info), "skips": skips, "extras_pending": False,
            "offline": True, "size": offset, "made_at": int(time.time()),
        }  # fmt: skip
        (work / "info.json").write_text(json.dumps(answer, ensure_ascii=False), encoding="utf-8")
        for w, h, b in THUMBS:
            try:
                (work / thumb_name(video_id, w, h, b)).write_bytes(await thumbsvc.get_thumb(video_id, w, h, b))
            except Exception as e:  # noqa: BLE001 - a missing picture doesn't stop the download
                print(f"[offline] {video_id}: thumbnail {w}x{h} failed: {e!r}", flush=True)
        shutil.rmtree(final, ignore_errors=True)
        work.rename(final)
        size = sum(f.stat().st_size for f in final.iterdir() if f.is_file())
        _update(video_id, quality, state="ready", progress=1.0, size=size, error="")
        print(f"[offline] {video_id} ({quality}) ready: {size // 1024} KB in {len(index)} segments", flush=True)
    finally:
        transcode.close(s.id)
        shutil.rmtree(s.dir, ignore_errors=True)  # the transcode's own segments: the download has them
        shutil.rmtree(work, ignore_errors=True)


async def worker() -> None:
    """Converts queued downloads one at a time, oldest first."""
    with db.connect() as con:  # interrupted by a restart: start them again
        con.execute("UPDATE offline SET state = 'queued', progress = 0 WHERE state = 'converting'")
    while True:
        with db.connect() as con:
            r = con.execute("SELECT video_id, quality, requested_by FROM offline WHERE state = 'queued' "
                            "ORDER BY created_at LIMIT 1").fetchone()  # fmt: skip
        if r is None:
            _wake.clear()
            try:
                await asyncio.wait_for(_wake.wait(), timeout=30)
            except asyncio.TimeoutError:
                pass
            continue
        vid, q = r["video_id"], r["quality"]
        _cancelled.discard((vid, q))
        _update(vid, q, state="converting", progress=0, error="")
        try:
            await _convert(vid, q, r["requested_by"])
        except asyncio.CancelledError:
            if (vid, q) not in _cancelled:
                raise
            print(f"[offline] {vid} ({q}) stopped", flush=True)
        except ytinfo.YtError as e:
            _update(vid, q, state="failed", error=str(e)[:200])
        except Exception as e:  # noqa: BLE001 - one bad video doesn't stop the queue
            print(f"[offline] {vid} ({q}) failed: {e!r}", flush=True)
            _update(vid, q, state="failed", error="Couldn't convert this video")
        finally:
            _cancelled.discard((vid, q))
