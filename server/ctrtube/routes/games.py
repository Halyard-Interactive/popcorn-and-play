"""Updates for this PC's other 3DS games, served through SoftTube's server so they also reach a 3DS
away from home (through the same tunnel as SoftTube). SoftTube installs them on the 3DS when the game
is installed there and the PC offers a newer build.

Each game publishes into a folder of its own (its tools/publish.ps1): latest.json and the .cia.

GET /games                     the games on offer: name, title id, build, version, size, sha256
GET /games/{key}/latest.json   one game's offer, in the shape of its own update server's latest.json
GET /games/{key}/file          a game's .cia (Range works, so a download can carry on)

No pairing needed: the games update themselves through this too (they have no SoftTube token), and
all it hands out is the owner's own game builds, each checked against its SHA-256. Away from home it's
reached only through the tunnel, whose address is in the owner's secret gist.
"""

from __future__ import annotations

import json
from pathlib import Path

from fastapi import APIRouter, HTTPException
from fastapi.responses import FileResponse

router = APIRouter()

GAMES = {
    "deedsdice": {"name": "Deeds & Dice", "dir": ".deedsdice", "title": "000400000CEA5E00"},
    "sizzlefizz": {"name": "Sizzle & Fizz", "dir": ".sizzlefizz", "title": "0004000005F12200"},
}


def publish_dir(key: str) -> Path:
    return Path.home() / GAMES[key]["dir"] / "publish"


def offer(key: str) -> dict | None:
    """What a game's folder offers, or None (not published here, or unreadable)."""
    folder = publish_dir(key)
    try:
        info = json.loads((folder / "latest.json").read_text(encoding="utf-8"))
        cia = folder / Path(str(info.get("url", ""))).name
        build, size, sha = int(info["build"]), int(info["size"]), str(info["sha256"]).lower()
    except (OSError, ValueError, KeyError, TypeError):
        return None
    if not cia.is_file() or cia.stat().st_size != size or len(sha) != 64:
        return None  # being published right now, or damaged: offer it next time
    return {"key": key, "name": GAMES[key]["name"], "title": GAMES[key]["title"], "build": build,
            "version": str(info.get("version", "")), "size": size, "sha256": sha, "url": f"/games/{key}/file"}  # fmt: skip


@router.get("/games")
async def games() -> dict:
    return {"games": [o for o in (offer(k) for k in GAMES) if o]}


@router.get("/games/{key}/latest.json")
async def game_latest(key: str) -> dict:
    """Like the game's own server's latest.json, with "url" pointing at the file here."""
    o = offer(key) if key in GAMES else None
    if o is None:
        raise HTTPException(status_code=404, detail="Not on offer right now")
    return {"build": o["build"], "version": o["version"], "sha256": o["sha256"], "size": o["size"], "url": o["url"]}


@router.get("/games/{key}/file")
async def game_file(key: str) -> FileResponse:
    if key not in GAMES:
        raise HTTPException(status_code=404)
    o = offer(key)
    if o is None:
        raise HTTPException(status_code=404, detail="Not on offer right now")
    info = json.loads((publish_dir(key) / "latest.json").read_text(encoding="utf-8"))
    return FileResponse(publish_dir(key) / Path(str(info["url"])).name, media_type="application/octet-stream")
