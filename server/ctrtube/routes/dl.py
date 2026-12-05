"""/dl/*: the latest 3DS builds, so FBI can install over Wi-Fi (Remote Install).

Open on purpose (FBI can't send a token) and limited to these two files.
"""

from __future__ import annotations

from fastapi import APIRouter, HTTPException
from fastapi.responses import FileResponse

from ..config import client_dir

router = APIRouter()

FILES = {
    "ctrtube.cia": "application/octet-stream",
    "ctrtube.3dsx": "application/octet-stream",
}


@router.api_route("/dl/{name}", methods=["GET", "HEAD"])
async def download(name: str) -> FileResponse:
    if name not in FILES:
        raise HTTPException(status_code=404, detail="Not found")
    path = client_dir() / name
    if not path.is_file():
        raise HTTPException(status_code=404, detail="Not built yet")
    return FileResponse(path, media_type=FILES[name], filename=name)
