"""/health and /pair."""

from __future__ import annotations

import time

from fastapi import APIRouter, Header, HTTPException
from pydantic import BaseModel, Field

from .. import API_VERSION, __version__, beacon, library, pairing, tools
from ..remote import remote

router = APIRouter()


@router.get("/health")
async def health(authorization: str | None = Header(default=None), x_3ds: str | None = Header(default=None)) -> dict:
    """Open endpoint: the 3DS uses it to find the server before pairing."""
    paired = pairing.device_for(pairing.token_from(authorization), x_3ds) is not None
    return {
        "name": "ctrtube",  # what 3DS apps before 1.0 look for, from the project's first name
        "app": "popcornplay",
        "version": __version__,
        "api": API_VERSION,
        "steps": True,  # plays a video in several qualities at once (transcode: steps)
        "ytdlp": tools.ytdlp_version(),
        "ffmpeg": tools.ffmpeg_version(),
        "deno": tools.deno_version(),
        "subscriptions": len(library.subscriptions()),
        "mode": "local",
        "paired": paired,
        # Where to reach this server away from home (only told to paired devices).
        "remote": remote.url if paired and remote.state == "on" else "",
        "beacon": beacon.raw_url() if paired else "",  # where to look up the address when away from home
        # ...and how (tailscale, cf_quick, cf_token), and whether it's working, so the 3DS can say so.
        "remote_kind": remote.kind if paired and remote.kind != "off" else "",
        "remote_state": remote.state if paired and remote.kind != "off" else "",
        "remote_error": (remote.error or "")[:80] if paired and remote.state == "error" else "",
        "time": int(time.time()),
    }


class PairRequest(BaseModel):
    code: str = Field(min_length=6, max_length=6, pattern=r"^\d{6}$")
    name: str = Field(default="3DS", max_length=64)


@router.post("/pair")
async def pair(req: PairRequest) -> dict:
    token = pairing.redeem(req.code, req.name)
    if token is None:
        raise HTTPException(status_code=403, detail="Wrong or expired code. Get a new one on the server's dashboard")
    print(f"[pair] paired '{req.name}'", flush=True)
    return {"token": token}
