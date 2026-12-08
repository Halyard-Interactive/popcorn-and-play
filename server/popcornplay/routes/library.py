"""Search, channels, history, Watch Later and subscriptions."""

from __future__ import annotations

import time

from fastapi import APIRouter, Depends, HTTPException, Query, Request

from .. import library, stats, ytinfo
from ..account import AccountError, account
from ..feeds import feed_cache
from ..pairing import require_device
from ..thumbsvc import prewarm

router = APIRouter(dependencies=[Depends(require_device)])


def _page(items: list[dict], page: int, more: bool) -> dict:
    prewarm([i["id"] for i in items], hero_count=len(items))
    return {"items": items, "next": page + 1 if more else None}


@router.get("/search")
async def search(request: Request, q: str = Query(..., min_length=1, max_length=120), page: int = Query(0, ge=0, le=10),
                 shorts: bool = False) -> dict:  # fmt: skip
    try:
        items, more = await ytinfo.search(q, page)
    except ytinfo.YtError as e:
        raise HTTPException(status_code=502, detail=str(e)) from e
    items = [i for i in items if not i.pop("live", False) and (shorts or not i.pop("short", False))]
    for i in items:
        i.pop("short", None)
    if page == 0 and items:  # the top result is the one most often played: start on it now
        from .play import warm_for_device

        warm_for_device(items[0]["id"], getattr(request.state, "device_id", 0))
    return _page(items, page, more)


async def _from_account(browse_id: str, page: int) -> dict | None:
    """A list from the YouTube account, with resume points from this server; None if not signed in."""
    if not account.signed_in:
        return None
    try:
        items, more = await account.videos(browse_id, page)
    except AccountError as e:
        print(f"[account] {browse_id} failed, using this server's list: {e}", flush=True)
        return None
    for i in items:
        i.pop("short", None)
        local = int(library.position(i["id"]))
        if local:
            i["position"] = local
    return _page(items, page, more)


async def _best_effort(coro) -> None:
    try:
        await coro
    except Exception as e:  # noqa: BLE001 - the app's own list already changed
        print(f"[account] change not sent to YouTube: {e}", flush=True)


@router.get("/stats")
async def watch_stats() -> dict:
    """What has been watched, in numbers (see stats.py)."""
    return stats.summary()


@router.get("/history")
async def history(page: int = Query(0, ge=0, le=100)) -> dict:
    acct = await _from_account("FEhistory", page)
    if acct is not None:
        if page == 0:
            # Plays on the 3DS that the account doesn't list (yet) go first, so nothing watched goes missing.
            shown = {i["id"] for i in acct["items"]}
            local = library.recent_local(int(time.time()) - 30 * 86400, shown)
            if local:
                acct["items"] = local + acct["items"]
        return acct
    items, more = library.history(page)
    return _page(items, page, more)


@router.delete("/history/{video_id}")
@router.post("/history/{video_id}/remove")
async def forget(video_id: str) -> dict:
    library.forget(video_id)
    return {"ok": True}


@router.post("/history/clear")
async def clear_history() -> dict:
    library.forget()
    return {"ok": True}


@router.get("/later")
async def later(page: int = Query(0, ge=0, le=100)) -> dict:
    acct = await _from_account("VLWL", page)
    if acct is not None:
        return acct
    items, more = library.saved(page)
    return _page(items, page, more)


@router.post("/later/{video_id}")
async def save(video_id: str) -> dict:
    try:
        d = await ytinfo.info(video_id)
    except ytinfo.YtError as e:
        raise HTTPException(status_code=422, detail=str(e)) from e
    library.save(ytinfo.details(d))
    if account.signed_in:
        await _best_effort(account.watch_later(video_id, True))
    return {"saved": True}


@router.delete("/later/{video_id}")
@router.post("/later/{video_id}/remove")  # the 3DS client only sends GET and POST
async def unsave(video_id: str) -> dict:
    library.unsave(video_id)
    if account.signed_in:
        await _best_effort(account.watch_later(video_id, False))
    return {"saved": False}


@router.get("/subscriptions")
async def subscriptions() -> dict:
    return {"channels": library.subscriptions()}


@router.post("/subscriptions/{channel_id}")
async def subscribe(channel_id: str, name: str = Query("", max_length=100)) -> dict:
    if not library.subscribe(channel_id, name):
        raise HTTPException(status_code=422, detail="Not a channel")
    feed_cache.invalidate_merge()
    if account.signed_in:
        await _best_effort(account.subscribe(channel_id, True))
    return {"subscribed": True}


@router.delete("/subscriptions/{channel_id}")
@router.post("/subscriptions/{channel_id}/remove")
async def unsubscribe(channel_id: str) -> dict:
    library.unsubscribe(channel_id)
    feed_cache.invalidate_merge()
    if account.signed_in:
        await _best_effort(account.subscribe(channel_id, False))
    return {"subscribed": False}


@router.get("/channel/{channel_id}")
async def channel(channel_id: str, shorts: bool = False) -> dict:
    items = await feed_cache.merged([channel_id], hide_shorts=not shorts)
    name = items[0].channel if items else ""
    chunk = [i.to_json() for i in items]
    prewarm([i["id"] for i in chunk], hero_count=len(chunk))
    return {"channel_id": channel_id, "name": name, "subscribed": library.is_subscribed(channel_id),
            "items": chunk, "next": None}  # fmt: skip
