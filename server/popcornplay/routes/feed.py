"""/feed/subscriptions: newest uploads from your YouTube account, or from the
channels you subscribed to in the app. With neither, the 3DS shows a setup guide."""

from __future__ import annotations

from fastapi import APIRouter, Depends, Query

from .. import library
from ..account import AccountError, account
from ..feeds import feed_cache
from ..pairing import require_device
from ..thumbsvc import prewarm

router = APIRouter(dependencies=[Depends(require_device)])

PAGE = 20


def keep(items: list[dict], shorts: bool) -> list[dict]:
    out = []
    for i in items:
        if i.pop("short", False) and not shorts:
            continue
        out.append(i)
    return out


@router.get("/feed/subscriptions")
async def subscriptions(page: int = Query(0, ge=0, le=50), refresh: bool = False, shorts: bool = False) -> dict:
    if account.signed_in:
        try:
            items, more = await account.videos("FEsubscriptions", page)
            items = keep(items, shorts)
            prewarm([i["id"] for i in items], hero_count=len(items))
            return {"items": items, "next": page + 1 if more else None, "source": "account"}
        except AccountError as e:
            print(f"[account] feed failed, using the app's subscriptions: {e}", flush=True)
    channels = library.channel_ids()
    if not channels:
        return {"items": [], "next": None, "setup": True, "source": "none"}
    feed = await feed_cache.merged(channels, hide_shorts=not shorts, force=refresh)
    chunk = feed[page * PAGE : (page + 1) * PAGE]
    prewarm([i.id for i in chunk], hero_count=len(chunk))
    return {
        "items": [i.to_json() for i in chunk],
        "next": page + 1 if (page + 1) * PAGE < len(feed) else None,
        "source": "local",
    }
