"""The Windows app keeps itself up to date from the project's newest GitHub release.

Every release has a latest.json (tools/release.ps1 writes it) that names the 3DS app's and this program's
files with their sizes and SHA-256. The 3DS reads it too and updates on its own; this is the PC's half:

  look      every few hours, or when the dashboard asks
  fetch     the new .exe into <data>/update, checked against its SHA-256
  swap      once no 3DS has used this PC for a while (or at once, from the dashboard): tray.py puts the new
            program in place, starts it, and goes back to the old one if the new one doesn't answer

Files only ever come from this project's own releases, whatever latest.json says.

yt-dlp has its own updates (installer.py), far more often. A PC can stay on for weeks, so they're looked for
here too, and the program restarts itself to use one, also when no 3DS is on.
"""

from __future__ import annotations

import hashlib
import re
import threading
import time
from pathlib import Path
from typing import Callable

import httpx

from . import __version__, db, installer
from .config import FROZEN, settings

RELEASES = "https://github.com/Halyard-Interactive/popcorn-and-play/releases"
LATEST = RELEASES + "/latest/download/latest.json"
APP_CIA = RELEASES + "/latest/download/PopcornPlay.cia"  # what the install code points at: always the newest

FIRST_LOOK = 120
PERIOD = 6 * 3600
QUIET = 600  # seconds since a 3DS was last heard from before the program swaps itself
NAME = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]{0,60}$")

# idle | checking | current | available | downloading | ready | restarting | failed
status: dict = {"state": "idle", "version": "", "notes": "", "error": "", "progress": 0.0}
swap: Callable[[Path, str], None] | None = None  # set by tray.py
restart: Callable[[], None] | None = None  # set by tray.py
_refused: set[str] = set()  # yt-dlp versions this program couldn't start with
_lock = threading.Lock()
_file: Path | None = None


def newer(a: str, b: str) -> bool:
    """Is version a newer than b? (1.10.0 is newer than 1.9.2)"""

    def key(v: str) -> list[int]:
        return [int(x) for x in re.findall(r"\d+", v)][:4]

    return key(a) > key(b)


def automatic() -> bool:
    return (db.kv_get("self_update", "1") or "1") == "1"


def _client() -> httpx.Client:
    return httpx.Client(follow_redirects=True, timeout=httpx.Timeout(30, read=60), headers={"User-Agent": "popcornplay-server"})


def look() -> dict | None:
    """The newest release's entry for this program, if it's newer than this one."""
    status.update(state="checking", error="")
    try:
        with _client() as c:
            r = c.get(LATEST)
            r.raise_for_status()
            info = r.json()
        server, tag, version = info["server"], str(info["tag"]), str(info["version"])
        entry = {"file": str(server["file"]), "size": int(server["size"]), "sha256": str(server["sha256"]).lower(), "tag": tag, "version": version}
        if not (NAME.match(entry["file"]) and NAME.match(tag) and re.fullmatch(r"[0-9a-f]{64}", entry["sha256"]) and entry["size"] > 0):
            raise ValueError("unexpected names in latest.json")
    except httpx.HTTPError:
        status.update(state="failed", error="Couldn't reach GitHub")
        return None
    except (KeyError, TypeError, ValueError) as e:
        status.update(state="failed", error="GitHub's answer made no sense")
        print(f"[update] {e!r}", flush=True)
        return None
    if not newer(version, __version__):
        status.update(state="current", version=version, notes="")
        return None
    status.update(state="available", version=version, notes=str(info.get("notes", ""))[:400])
    return entry


def fetch(entry: dict) -> Path | None:
    """Download the new program and check it. None (and why, in status) if it didn't work."""
    folder = settings.data_dir / "update"
    folder.mkdir(parents=True, exist_ok=True)
    done = folder / f"{entry['sha256'][:16]}.exe"
    for old in folder.iterdir():
        if old != done:
            old.unlink(missing_ok=True)
    if done.exists() and _sha256(done) == entry["sha256"]:
        status.update(state="ready", progress=1.0)
        return done
    part = done.with_suffix(".part")
    status.update(state="downloading", progress=0.0)
    h, got = hashlib.sha256(), 0
    try:
        with _client() as c, c.stream("GET", f"{RELEASES}/download/{entry['tag']}/{entry['file']}") as r, part.open("wb") as f:
            r.raise_for_status()
            for chunk in r.iter_bytes(1 << 20):
                got += len(chunk)
                if got > entry["size"]:
                    break
                h.update(chunk)
                f.write(chunk)
                status["progress"] = got / entry["size"]
    except (httpx.HTTPError, OSError) as e:
        part.unlink(missing_ok=True)
        status.update(state="failed", error="The download stopped. It tries again later")
        print(f"[update] {e!r}", flush=True)
        return None
    if got != entry["size"] or h.hexdigest() != entry["sha256"]:
        part.unlink(missing_ok=True)
        status.update(state="failed", error="The download was damaged. It tries again later")
        return None
    part.replace(done)
    status.update(state="ready", progress=1.0)
    return done


def _sha256(p: Path) -> str:
    h = hashlib.sha256()
    with p.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def in_use() -> bool:
    """Is a 3DS on (it checks in every half minute), or is a download being made for one?"""
    with db.connect() as con:
        seen = con.execute("SELECT MAX(last_seen) FROM devices").fetchone()[0] or 0
        making = con.execute("SELECT COUNT(*) FROM offline WHERE state = 'converting'").fetchone()[0]
    return time.time() - seen < QUIET or making > 0


def run(install: bool) -> None:
    """Look, and fetch what's new; swap to it if `install`, or if it's automatic and nothing is in use."""
    global _file
    if not _lock.acquire(blocking=False):
        return
    try:
        entry = look()
        if not entry or not FROZEN:
            return
        if not install and not automatic():
            return  # the dashboard offers it
        _file = fetch(entry)
        if _file and swap and (install or not in_use()):
            status["state"] = "restarting"
            try:
                swap(_file, entry["version"])
            except Exception as e:  # noqa: BLE001 - stay on this version
                status.update(state="failed", error="Couldn't start the new version, so this one carries on")
                print(f"[update] {e!r}", flush=True)
    finally:
        _lock.release()


def use_new_ytdlp() -> None:
    """Restart with a yt-dlp that has been downloaded, if no 3DS is on."""
    new = installer.waiting_ytdlp()
    if not new or new in _refused or not restart or in_use() or not _lock.acquire(blocking=False):
        return
    try:
        print(f"[yt-dlp] restarting to use {new}", flush=True)
        restart()
    except Exception as e:  # noqa: BLE001 - carry on with the one in use
        _refused.add(new)
        print(f"[yt-dlp] {e!r}", flush=True)
    finally:
        _lock.release()


def start(stop: threading.Event) -> None:
    """Look now and then, for as long as the app runs."""

    def loop() -> None:
        look_at = time.monotonic() + FIRST_LOOK
        ytdlp_at = time.monotonic() + PERIOD  # (tray.py looks at the start)
        while not stop.wait(60):
            now = time.monotonic()
            try:
                if now >= look_at:
                    look_at = now + PERIOD
                    run(install=False)
                    if status["state"] == "ready":  # fetched, waiting for a quiet moment
                        look_at = now + 900
                if FROZEN and now >= ytdlp_at:
                    ytdlp_at = now + PERIOD
                    print(f"[yt-dlp] {installer.update_ytdlp()}", flush=True)
                if FROZEN and not stop.is_set():
                    use_new_ytdlp()
            except Exception as e:  # noqa: BLE001 - never takes the app down
                print(f"[update] {e!r}", flush=True)

    threading.Thread(target=loop, name="self-update", daemon=True).start()
