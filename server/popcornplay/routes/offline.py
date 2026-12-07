"""Downloads, as the 3DS sees them (see offline.py).

GET  /offline                          the list for this 3DS: on its way, ready to copy, saved, to remove
POST /offline/{id}?quality=            ask for one (title, channel, duration so the list shows it at once)
GET  /offline/{id}/{quality}/{name}    one of its files (Range works, so a copy can carry on after a drop)
POST /offline/{id}/{quality}/saved     the 3DS has it on its card (the copy here goes)
POST /offline/{id}/{quality}/removed   the 3DS deleted its copy
POST /offline/{id}/{quality}/forget    stop or forget one this 3DS asked for (also DELETE)
"""

from __future__ import annotations

from fastapi import APIRouter, Depends, HTTPException, Query, Request
from fastapi.responses import FileResponse

from .. import offline, ytinfo
from ..pairing import require_device

router = APIRouter(dependencies=[Depends(require_device)])
QUALITY = "^(audio|low|std|high|ultra)$"


def _device(request: Request) -> int:
    return int(getattr(request.state, "device_id", 0) or 0)


def _check_id(video_id: str) -> None:
    if not ytinfo.valid_id(video_id):
        raise HTTPException(status_code=400, detail="Not a video id")


@router.get("/offline")
async def list_downloads(request: Request, free: int = Query(-1), total: int = Query(-1), used: int = Query(-1)) -> dict:
    """free / total / used: the 3DS's SD card space and what its downloads take (bytes), for the dashboard."""
    if free >= 0 and total > 0:
        offline.note_storage(_device(request), free, total, max(0, used))
    return {"items": offline.for_device(_device(request)), "kbps": offline.KBPS}


@router.post("/offline/{video_id}")
async def request_download(request: Request, video_id: str, quality: str = Query(..., pattern=QUALITY),
                           title: str = Query("", max_length=300), channel: str = Query("", max_length=200),
                           duration: float = Query(0, ge=0)) -> dict:  # fmt: skip
    _check_id(video_id)
    return offline.request(video_id, quality, _device(request), title, channel, duration)


@router.get("/offline/{video_id}/{quality}/{name}")
async def download_file(video_id: str, quality: str, name: str) -> FileResponse:
    _check_id(video_id)
    if quality not in offline.QUALITIES or name not in offline.file_names(video_id):
        raise HTTPException(status_code=404)
    path = offline.folder(video_id, quality) / name
    if not path.is_file():
        raise HTTPException(status_code=404, detail="Not ready on the PC")
    return FileResponse(path, media_type="application/octet-stream")


@router.post("/offline/{video_id}/{quality}/saved")
async def saved(request: Request, video_id: str, quality: str) -> dict:
    _check_id(video_id)
    offline.mark_saved(video_id, quality, _device(request))
    return {"ok": True}


@router.post("/offline/{video_id}/{quality}/removed")
async def removed(request: Request, video_id: str, quality: str) -> dict:
    _check_id(video_id)
    offline.mark_removed(video_id, quality, _device(request))
    return {"ok": True}


@router.post("/offline/{video_id}/{quality}/forget")
@router.delete("/offline/{video_id}/{quality}")
async def forget(request: Request, video_id: str, quality: str) -> dict:
    _check_id(video_id)
    it = offline.get(video_id, quality)
    if it and not it["saved_on"]:
        offline.delete(video_id, quality)
    elif it:
        offline.mark_removed(video_id, quality, _device(request))
    return {"ok": True}
