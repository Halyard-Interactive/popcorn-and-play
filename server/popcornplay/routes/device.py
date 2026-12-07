"""The 3DS's own settings, shared with the dashboard (see devices.py)."""

from __future__ import annotations

import json

from fastapi import APIRouter, Depends, HTTPException, Request

from .. import devices
from ..pairing import require_device

router = APIRouter(dependencies=[Depends(require_device)])


@router.get("/device/settings")
async def pending(request: Request) -> dict:
    return {"changes": devices.take_pending(request.state.device_id)}


@router.post("/device/settings")
async def report(request: Request) -> dict:
    body = await request.body()
    if len(body) > 8192:
        raise HTTPException(status_code=413)
    try:
        values = json.loads(body or b"{}")
    except ValueError as e:
        raise HTTPException(status_code=422, detail="Not JSON") from e
    if not isinstance(values, dict):
        raise HTTPException(status_code=422, detail="Not an object")
    devices.report(request.state.device_id, values)
    return {"ok": True}
