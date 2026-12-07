"""Thumbnail service: fetch from i.ytimg.com, bake for the 3DS, cache on disk.

Used by /thumb (one), /thumbs (batch) and the feed route, which bakes the
thumbnails of a page in the background so they are ready before the 3DS asks.
"""

from __future__ import annotations

import asyncio
from collections import OrderedDict
import hashlib
import re
from pathlib import Path

import httpx

from . import thumbs
from .config import settings

CACHE_VERSION = "v2"  # bump when the baked format or look changes

# Sizes the client draws (keep in sync with client/source/ui/screens/home.c).
LIST = (96, 54, False)
HERO = (288, 162, False)
BACKDROP = (80, 45, True)  # the ambient gradient (new size: new cache files on the 3DS too)

# Event-loop-bound state, recreated if the loop changes (tests run several loops).
_loop: asyncio.AbstractEventLoop | None = None
_locks: dict[str, asyncio.Lock] = {}
_client: httpx.AsyncClient | None = None
_prewarm_sem: asyncio.Semaphore | None = None


def _bind_loop() -> None:
    global _loop, _client, _prewarm_sem
    loop = asyncio.get_running_loop()
    if loop is not _loop:
        _loop = loop
        _locks.clear()
        _client = None
        _prewarm_sem = asyncio.Semaphore(6)


class ThumbMissing(Exception):
    pass


def _http() -> httpx.AsyncClient:
    global _client
    _bind_loop()
    if _client is None or _client.is_closed:
        _client = httpx.AsyncClient(
            headers={"User-Agent": "popcornplay-server"},
            timeout=10,
            limits=httpx.Limits(max_connections=12, max_keepalive_connections=12),
        )
    return _client


def valid_id(video_id: str) -> bool:
    return video_id in ("test", "avatar") or bool(thumbs.VIDEO_ID.match(video_id))


def _avatar_url() -> str:
    from . import db

    return db.kv_get("yt_photo", "") or ""


def cache_path(video_id: str, w: int, h: int, blur: bool) -> Path:
    if video_id == "avatar":  # the YouTube account's picture: a new picture is a new file
        video_id = "avatar_" + hashlib.sha1(_avatar_url().encode()).hexdigest()[:10]
    return settings.thumbs_dir / f"{video_id}_{w}x{h}_{'b' if blur else 'n'}.{CACHE_VERSION}.ctx"


async def avatar_image():
    """The account's picture as an image, or raise ThumbMissing."""
    url = _avatar_url()
    if not url:
        raise ThumbMissing("avatar")
    url = re.sub(r"=s\d+", "=s256", url)  # Google image URLs pick their size from this suffix
    cached = settings.thumbs_dir / ("src_avatar_" + hashlib.sha1(url.encode()).hexdigest()[:10] + ".jpg")
    if cached.exists():
        return thumbs.open_image(cached.read_bytes())
    r = await _http().get(url)
    if r.status_code != 200 or not r.content:
        raise ThumbMissing("avatar")
    cached.write_bytes(r.content)
    return thumbs.open_image(r.content)


_src_wait: dict[str, asyncio.Future] = {}


async def _source(video_id: str, w: int, h: int) -> bytes:
    """The picture YouTube has for this video; asked for once even when several sizes want it."""
    key = f"{video_id}:{'s' if w <= 320 and h <= 180 else 'l'}"
    if key in _src_wait:
        return await asyncio.shield(_src_wait[key])
    fut = asyncio.get_running_loop().create_future()
    _src_wait[key] = fut
    try:
        data = await _source_fetch(video_id, w, h)
        fut.set_result(data)
        return data
    except Exception as e:
        fut.set_exception(e)
        fut.exception()
        raise
    finally:
        _src_wait.pop(key, None)


async def _source_fetch(video_id: str, w: int, h: int) -> bytes:
    for url in thumbs.source_urls(video_id, w, h):
        cached = settings.thumbs_dir / ("src_" + video_id + "_" + url.rsplit("/", 1)[1])
        if cached.exists():
            return cached.read_bytes()
        r = await _http().get(url)
        if r.status_code == 200 and r.content:
            cached.write_bytes(r.content)
            return r.content
    raise ThumbMissing(video_id)


# Recently baked thumbnails stay in memory: a list scrolled back and forth is answered at once.
_mem: "OrderedDict[str, bytes]" = OrderedDict()
_mem_bytes = 0
MEM_CAP = 24 * 1024 * 1024


def _remember(key: str, blob: bytes) -> None:
    global _mem_bytes
    if key in _mem:
        return
    _mem[key] = blob
    _mem_bytes += len(blob)
    while _mem_bytes > MEM_CAP and _mem:
        _k, old = _mem.popitem(last=False)
        _mem_bytes -= len(old)


async def get_thumb(video_id: str, w: int, h: int, blur: bool) -> bytes:
    """Baked CTX2 bytes for one thumbnail: from memory, then the disk cache, else baked now."""
    out = cache_path(video_id, w, h, blur)
    hit = _mem.get(out.name)
    if hit is not None:
        _mem.move_to_end(out.name)
        return hit
    if out.exists():
        blob = out.read_bytes()
        _remember(out.name, blob)
        return blob
    _bind_loop()
    lock = _locks.setdefault(out.name, asyncio.Lock())
    async with lock:
        if out.exists():
            return out.read_bytes()
        # Decoding, resizing and baking happen off the server's main loop, so a batch of thumbnails
        # never holds up a video segment or a list for the 3DS.
        if video_id == "test":
            blob = await asyncio.to_thread(lambda: thumbs.bake(thumbs.test_pattern(w, h)))
        elif video_id == "avatar":
            src_img = await avatar_image()
            blob = await asyncio.to_thread(lambda: thumbs.bake(thumbs.cover(src_img, w, h)))
        else:
            data = await _source(video_id, w, h)

            def make() -> bytes:
                src = thumbs.open_image(data)
                return thumbs.bake(thumbs.backdrop(src, w, h) if blur else thumbs.cover(src, w, h))

            blob = await asyncio.to_thread(make)
        tmp = out.with_suffix(".tmp")
        tmp.write_bytes(blob)
        tmp.replace(out)
        _remember(out.name, blob)
    _locks.pop(out.name, None)
    return blob


async def _prewarm_one(video_id: str, size: tuple[int, int, bool]) -> None:
    _bind_loop()
    assert _prewarm_sem is not None
    async with _prewarm_sem:
        try:
            await get_thumb(video_id, *size)
        except (ThumbMissing, httpx.HTTPError, OSError, ValueError):
            pass


def prewarm(video_ids: list[str], hero_count: int = 6) -> None:
    """Bake list thumbnails for a page, then hero + backdrop for its items.

    List thumbnails go first (the 3DS asks for those right away), then the
    top-screen pictures in list order, so whichever video the user moves to
    next is already baked."""
    tasks = [_prewarm_one(v, LIST) for v in video_ids]
    for v in video_ids[:hero_count]:
        tasks += [_prewarm_one(v, HERO), _prewarm_one(v, BACKDROP)]
    for t in tasks:
        asyncio.get_running_loop().create_task(t)
