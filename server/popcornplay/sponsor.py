"""SponsorBlock: parts of videos that viewers marked as sponsor reads, self-promotion
or "like and subscribe" reminders, so the player can skip them (the ads YouTube
Premium can't remove).

It asks sponsor.ajay.app by the first 4 characters of the video id's SHA-256
hash, so the service never learns which video is being watched; the server
picks this video's entry out of the answer. No account, no key.
"""

from __future__ import annotations

import asyncio
import hashlib
import json
import time

import httpx

API = "https://sponsor.ajay.app/api/skipSegments/"
# All of SponsorBlock's skippable categories; each 3DS chooses which ones to skip (Settings > SponsorBlock).
CATEGORIES = ["sponsor", "selfpromo", "interaction", "intro", "outro", "preview", "music_offtopic", "filler"]
TTL = 3600
_cache: dict[str, tuple[float, list[list]]] = {}
_wait: dict[str, asyncio.Future] = {}


def parse(entries: list, video_id: str) -> list[list]:
    """[[start, end, category], ...] for this video, in order, at most 30."""
    out = []
    for v in entries if isinstance(entries, list) else []:
        if not isinstance(v, dict) or v.get("videoID") != video_id:
            continue
        for seg in v.get("segments") or []:
            try:
                a, b = (float(x) for x in seg["segment"])
            except (KeyError, TypeError, ValueError):
                continue
            if seg.get("actionType", "skip") == "skip" and b - a >= 1 and seg.get("category") in CATEGORIES:
                out.append([round(a, 1), round(b, 1), seg["category"]])
    out.sort()
    return out[:40]


async def _fetch(video_id: str) -> list[list] | None:
    prefix = hashlib.sha256(video_id.encode()).hexdigest()[:4]
    try:
        async with httpx.AsyncClient(timeout=4) as c:
            r = await c.get(API + prefix, params={"categories": json.dumps(CATEGORIES),
                                                  "actionTypes": json.dumps(["skip"])})  # fmt: skip
    except httpx.HTTPError:
        return None
    if r.status_code == 404:  # nothing marked for any video with this prefix
        return []
    if r.status_code != 200:
        return None
    try:
        return parse(r.json(), video_id)
    except ValueError:
        return None


async def segments(video_id: str) -> list[list]:
    hit = _cache.get(video_id)
    if hit and time.time() - hit[0] < TTL:
        return hit[1]
    if video_id in _wait:
        return await asyncio.shield(_wait[video_id])
    fut = asyncio.get_running_loop().create_future()
    _wait[video_id] = fut
    try:
        found = await _fetch(video_id)
        if found is not None:
            _cache[video_id] = (time.time(), found)
            if len(_cache) > 500:
                for k in sorted(_cache, key=lambda k: _cache[k][0])[:200]:
                    _cache.pop(k, None)
        fut.set_result(found or [])
        return found or []
    finally:
        _wait.pop(video_id, None)
