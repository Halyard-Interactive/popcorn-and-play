"""/thumb/{id} and /thumbs: thumbnails pre-baked for the 3DS GPU (see thumbs.py).

/thumbs?items=ID.W.H.B,ID.W.H.B,...  (B = 1 for the blurred backdrop)
returns every requested thumbnail in one response, so the 3DS pays the
per-request cost once. Body, repeated per item in request order:
    u8  status   0 = ok, 1 = no thumbnail
    11s video id
    u32 length   (little-endian), then `length` bytes of CTX2
"""

from __future__ import annotations

import asyncio
import io
import struct

import httpx
from fastapi import APIRouter, Depends, HTTPException, Query, Response

from .. import thumbs
from ..pairing import require_device
from ..thumbsvc import ThumbMissing, get_thumb, valid_id

router = APIRouter(dependencies=[Depends(require_device)])

MAX_BATCH = 24


@router.get("/thumb/{video_id}")
async def thumb(
    video_id: str,
    w: int = Query(96, ge=8, le=512),
    h: int = Query(54, ge=8, le=512),
    blur: bool = False,
    fmt: str = Query("ctx", pattern="^(ctx|png)$"),
) -> Response:
    if not valid_id(video_id):
        raise HTTPException(status_code=400, detail="Bad video id")
    try:
        blob = await get_thumb(video_id, w, h, blur)
    except (ThumbMissing, httpx.HTTPError):
        raise HTTPException(status_code=404, detail="No thumbnail for this video") from None
    if fmt == "png":
        buf = io.BytesIO()
        thumbs.unbake(blob).save(buf, "PNG")
        return Response(buf.getvalue(), media_type="image/png")
    return Response(blob, media_type="application/octet-stream", headers={"Cache-Control": "max-age=86400"})


def _parse_items(items: str) -> list[tuple[str, int, int, bool]]:
    out = []
    for part in items.split(","):
        bits = part.split(".")
        if len(bits) != 4:
            raise HTTPException(status_code=400, detail="Bad item")
        vid, w, h, b = bits
        if not valid_id(vid) or len(vid) != 11 and vid not in ("test", "avatar"):
            raise HTTPException(status_code=400, detail="Bad video id")
        try:
            wi, hi = int(w), int(h)
        except ValueError:
            raise HTTPException(status_code=400, detail="Bad size") from None
        if not (8 <= wi <= 512 and 8 <= hi <= 512):
            raise HTTPException(status_code=400, detail="Bad size")
        out.append((vid, wi, hi, b == "1"))
    if not out or len(out) > MAX_BATCH:
        raise HTTPException(status_code=400, detail=f"1 to {MAX_BATCH} items")
    return out


@router.get("/thumbs")
async def thumbs_batch(items: str = Query(..., max_length=MAX_BATCH * 24)) -> Response:
    wanted = _parse_items(items)

    async def one(vid: str, w: int, h: int, blur: bool) -> bytes | None:
        try:
            return await get_thumb(vid, w, h, blur)
        except (ThumbMissing, httpx.HTTPError, OSError, ValueError):
            return None

    blobs = await asyncio.gather(*(one(*it) for it in wanted))
    parts = []
    for (vid, _, _, _), blob in zip(wanted, blobs):
        key = vid.encode().ljust(11, b"\0")[:11]
        if blob is None:
            parts.append(struct.pack("<B11sI", 1, key, 0))
        else:
            parts.append(struct.pack("<B11sI", 0, key, len(blob)) + blob)
    return Response(b"".join(parts), media_type="application/octet-stream")
