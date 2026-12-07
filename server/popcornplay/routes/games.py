"""A second address for this PC's other 3DS games, whose own updaters try it when their own update
server doesn't answer (away from home, through the same tunnel as Popcorn & Play). Popcorn & Play's app updates
only itself and asks for none of this.

Each game publishes into a folder of its own (its tools/publish.ps1): latest.json and the .cia.

GET /games/{key}/latest.json   one game's offer, in the shape of its own update server's latest.json
GET /games/{key}/file          a game's .cia (Range works, so a download can carry on)

No pairing needed: the games have no Popcorn & Play token, and all it hands out is the owner's own game
builds, each checked against its SHA-256. Away from home it's reached only through the tunnel, whose
address is in the owner's secret gist.
"""

from __future__ import annotations

import json
from pathlib import Path

from fastapi import APIRouter, HTTPException
from fastapi.responses import FileResponse

router = APIRouter()

GAMES = {"deedsdice": ".deedsdice", "sizzlefizz": ".sizzlefizz"}  # folder in the user's home


def publish_dir(key: str) -> Path:
    return Path.home() / GAMES[key] / "publish"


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
    return {"build": build, "version": str(info.get("version", "")), "sha256": sha, "size": size, "url": f"/games/{key}/file"}


@router.get("/games/{key}/latest.json")
async def game_latest(key: str) -> dict:
    """Like the game's own server's latest.json, with "url" pointing at the file here."""
    o = offer(key) if key in GAMES else None
    if o is None:
        raise HTTPException(status_code=404, detail="Not on offer right now")
    return o


@router.get("/games/{key}/file")
async def game_file(key: str) -> FileResponse:
    if key not in GAMES:
        raise HTTPException(status_code=404)
    o = offer(key)
    if o is None:
        raise HTTPException(status_code=404, detail="Not on offer right now")
    info = json.loads((publish_dir(key) / "latest.json").read_text(encoding="utf-8"))
    return FileResponse(publish_dir(key) / Path(str(info["url"])).name, media_type="application/octet-stream")
