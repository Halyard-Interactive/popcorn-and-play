"""Playback: /play starts a session, /stream serves its segments.

/internal/src/<key> is how ffmpeg reads a source while it downloads: bytes
come from the growing cache file, and a read far ahead of the download (a
seek, or a container index at the end) is fetched straight from YouTube.
"""

from __future__ import annotations

import asyncio
import time

import httpx
from fastapi import APIRouter, Depends, HTTPException, Query, Request, Response
from fastapi.responses import StreamingResponse

from .. import library, sponsor, stats, transcode, ytinfo
from ..account import account
from ..pairing import require_device

router = APIRouter()
auth = [Depends(require_device)]
STEP = "^(|low|std|high|ultra|ultraplus)$"  # a step's name, or none
AHEAD_WAIT = 2 * 1024 * 1024  # within this of the download, wait for it rather than fetch directly
# Play waits this long for the account's view of the video (like, saved) and its SponsorBlock parts;
# whatever isn't ready by then the 3DS fetches from /video/{id}/extras once the sound has started.
EXTRAS_WAIT = 0.05  # just enough to pick up ones already fetched while the video was highlighted
EXTRAS_TTL = 120
_extras_tasks: dict[tuple[str, bool], tuple[float, asyncio.Future]] = {}


def _extras_task(video_id: str, skips: bool) -> asyncio.Future:
    """One lookup of a video's extras at a time, shared by Play, warm-up and the 3DS's follow-up."""
    now = time.time()
    for k in [k for k, (t, _f) in _extras_tasks.items() if now - t > EXTRAS_TTL]:
        _extras_tasks.pop(k, None)
    hit = _extras_tasks.get((video_id, skips))
    if hit and not (hit[1].done() and hit[1].exception() is not None):
        return hit[1]
    fut = asyncio.ensure_future(_extras(video_id, skips))
    _extras_tasks[(video_id, skips)] = (now, fut)
    return fut


@router.post("/play/{video_id}", dependencies=auth)
async def play(request: Request, video_id: str, quality: str = Query("std", pattern="^(low|std|high|ultra|ultraplus|audio)$"),
               t: float = Query(-1), lang: str = Query("", max_length=12, pattern=r"^[A-Za-z-]*$"),
               sb: int = Query(1, ge=0, le=1), prepare: int = Query(0, ge=0, le=1),
               first: str = Query("", pattern=STEP), after: str = Query("", alias="next", max_length=11)) -> dict:  # fmt: skip
    """Start a session. prepare=1 (Playback+): the 3DS is getting the video ready before Play is
    pressed. Nothing goes in the history or to YouTube until it calls /play/{session}/start.
    first: the step it will ask for first (see transcode: steps), when its connection is slow.
    next: the video after it in the list. It's only looked up, once this one is ready."""
    lang = lang.lower()
    extras = _extras_task(video_id, bool(sb))
    try:
        s = await transcode.claim(video_id, quality, lang)
        info = await ytinfo.info(video_id) if s else None
        if s is None or info is None:
            s, info = await transcode.open_session(video_id, quality, lang)
    except ytinfo.YtError as e:
        extras.cancel()
        raise HTTPException(status_code=422, detail=str(e)) from e
    det = ytinfo.details(info)
    resume = _resume_point(video_id, det["duration"]) if t < 0 else t
    if not prepare:
        s.play_id = library.record_play(det, getattr(request.state, "device_id", 0), s.profile_name, stats.away(request))
        s.note_position(resume)
    # Start converting now, not when the first segment is asked for: saves a round trip and ffmpeg's start.
    asyncio.ensure_future(_start_run(s.step(first), int(max(0, resume) // transcode.SEG)))
    # The account's view of this video was most likely fetched while it was highlighted; if not,
    # the sound doesn't wait for it.
    pending = False
    try:
        state, skips = await asyncio.wait_for(asyncio.shield(extras), timeout=EXTRAS_WAIT)
    except asyncio.TimeoutError:
        state, skips, pending = None, [], True
    if account.signed_in and not prepare:
        asyncio.ensure_future(_report_start(video_id, resume))
    if prepare and ytinfo.valid_id(after):
        ytinfo.warm(after)
    return {
        "session": s.id,
        "duration": s.duration,
        "seg_ms": transcode.SEG * 1000,
        "segments": s.segments,
        "resume": int(max(0, resume)),
        "quality": s.profile_name,
        "steps": s.steps,
        "video": {"w": transcode.CODED_W, "h": transcode.CODED_H, "vis_w": s.vis[0], "vis_h": s.vis[1],
                  "fps": s.fps, "kbps": s.profile.maxrate // 1000},  # fmt: skip
        "audio": {"rate": transcode.AUDIO_RATE, "channels": 2, "kbps": s.profile.abr, "lang": s.audio_lang},
        **{k: det[k] for k in ("title", "channel", "channel_id", "views", "likes", "published", "subscribers")},
        "description": det["description"][:1500],
        "saved": state["saved"] if state else library.is_saved(video_id),
        "subscribed": state["subscribed"] if state and state["subscribed"] is not None
        else library.is_subscribed(det["channel_id"]),
        "like": state["like"] if state else "",
        "account": account.signed_in,
        "chapters": ytinfo.chapters(info),
        "skips": skips,
        "extras_pending": pending,
    }


async def _start_run(s: transcode.Session, seg: int) -> None:
    try:
        await s._ensure_run(seg)
    except Exception as e:  # noqa: BLE001 - the first /stream request starts it again and reports it
        print(f"[play] {s.video_id}: early start failed: {e!r}", flush=True)


@router.get("/video/{video_id}/extras", dependencies=auth)
async def video_extras(video_id: str, sb: int = Query(1, ge=0, le=1)) -> dict:
    """What Play didn't wait for: the account's view of the video (like, saved, subscribed) and its
    SponsorBlock parts."""
    try:
        state, skips = await asyncio.wait_for(asyncio.shield(_extras_task(video_id, bool(sb))), timeout=12)
    except asyncio.TimeoutError:
        state, skips = None, []
    det = ytinfo.details(ytinfo.cached(video_id) or {})
    return {
        "saved": state["saved"] if state else library.is_saved(video_id),
        "subscribed": state["subscribed"] if state and state["subscribed"] is not None
        else library.is_subscribed(det["channel_id"]),
        "like": state["like"] if state else "",
        "skips": skips,
    }


def _resume_point(video_id: str, duration: float) -> float:
    """Where this video was left: on this server, else in the YouTube account's history."""
    pos = library.position(video_id) or float(account.positions.get(video_id, 0))
    return 0 if pos > duration - 15 else pos  # finished last time: start over


async def _account_state(video_id: str) -> dict | None:
    if not account.signed_in:
        return None
    try:
        st, wl = await asyncio.gather(account.video_state(video_id), account.watch_later_ids())
    except Exception as e:  # noqa: BLE001 - fall back to this server's lists
        print(f"[account] couldn't read the state of {video_id}: {e!r}", flush=True)
        return None
    return {**st, "saved": video_id in wl}


async def _extras(video_id: str, skips: bool) -> tuple[dict | None, list]:
    state, segs = await asyncio.gather(_account_state(video_id),
                                       sponsor.segments(video_id) if skips else _nothing())  # fmt: skip
    return state, segs


async def _nothing() -> list:
    return []


async def _report_start(video_id: str, position: float) -> None:
    try:
        await account.start_watch(video_id, position)
        library.mark_synced(video_id)
    except Exception as e:  # noqa: BLE001 - the server's own history still has it
        print(f"[account] watch not added to YouTube history: {e!r}", flush=True)


async def _report_progress(video_id: str, position: float, final: bool) -> None:
    try:
        await account.watch_progress(video_id, position, final)
    except Exception as e:  # noqa: BLE001
        print(f"[account] watch time not sent: {e!r}", flush=True)


@router.get("/stream/{sid}/{n}", dependencies=auth)
async def stream(sid: str, n: int, q: str = Query("", pattern=STEP), start: int = Query(0, ge=0, alias="from"),
                 size: int = Query(0, ge=0, alias="of")) -> Response:  # fmt: skip
    """Segment n, in the step q. After a connection broke off: the rest of it, from a byte on ("from"), if
    it's still the same segment (its size, "of"). Then the answer is 206, else the whole segment again."""
    s = transcode.session(sid)
    if s is None:
        raise HTTPException(status_code=410, detail="Session ended")
    t0 = time.time()
    try:
        data = await s.packed(q, n)
    except TimeoutError as e:
        raise HTTPException(status_code=503, detail="Still preparing", headers={"Retry-After": "1"}) from e
    except RuntimeError as e:
        raise HTTPException(status_code=500, detail=str(e)) from e
    if data is None:
        raise HTTPException(status_code=404, detail="Past the end")
    rest = 0 < start < len(data) and size == len(data)
    return Response(content=data[start:] if rest else data, status_code=206 if rest else 200,
                    media_type="application/octet-stream",
                    headers={"X-Wait-Ms": str(int((time.time() - t0) * 1000))})  # fmt: skip


@router.post("/play/{sid}/start", dependencies=auth)
async def start(request: Request, sid: str, position: float = Query(-1)) -> dict:
    """Play was pressed on a video got ready with prepare=1: count it now (history, YouTube)."""
    s = transcode.session(sid)
    if s is None:
        raise HTTPException(status_code=410, detail="Session ended")
    if not s.play_id:
        info = ytinfo.cached(s.video_id)
        if info is None:
            try:
                info = await ytinfo.info(s.video_id)
            except ytinfo.YtError as e:
                raise HTTPException(status_code=422, detail=str(e)) from e
        pos = max(0.0, position)
        s.play_id = library.record_play(ytinfo.details(info), getattr(request.state, "device_id", 0), s.profile_name, stats.away(request))
        s.note_position(pos)
        if account.signed_in:
            asyncio.ensure_future(_report_start(s.video_id, pos))
    return {"ok": True}


@router.post("/play/{sid}/stop", dependencies=auth)
async def stop(sid: str, position: float = Query(-1)) -> dict:
    s = transcode.session(sid)
    if s and position >= 0:
        library.save_position(s.video_id, position, s.duration)
        library.add_watched(s.play_id, s.note_position(position))
        if account.signed_in:
            asyncio.ensure_future(_report_progress(s.video_id, position, True))
    transcode.close(sid)
    return {"ok": True}


@router.post("/play/{sid}/progress", dependencies=auth)
async def progress(sid: str, position: float = Query(..., ge=0)) -> dict:
    s = transcode.session(sid)
    if s:
        library.save_position(s.video_id, position, s.duration)
        library.add_watched(s.play_id, s.note_position(position))
        if account.signed_in and time.time() - s.reported_at >= 30:
            s.reported_at = time.time()
            asyncio.ensure_future(_report_progress(s.video_id, position, False))
    return {"ok": True}


def _range(header: str | None, total: int) -> tuple[int, int]:
    if not header or not header.startswith("bytes="):
        return 0, total - 1
    a, _, b = header[6:].split(",")[0].partition("-")
    start = int(a) if a else max(0, total - int(b))
    end = int(b) if (a and b) else total - 1
    return start, min(end, total - 1)


@router.get("/internal/src/{key}")
async def source(key: str, request: Request) -> Response:
    if request.client is None or request.client.host not in ("127.0.0.1", "::1"):
        raise HTTPException(status_code=404)
    d = transcode.source(key)
    if d is None:
        raise HTTPException(status_code=404)
    # The size comes with the first downloaded chunk if YouTube didn't list it.
    for _ in range(200):
        if d.total is not None or d.error:
            break
        ev = d.changed
        try:
            await asyncio.wait_for(ev.wait(), timeout=0.1)
        except asyncio.TimeoutError:
            pass
    if d.total is None:
        raise HTTPException(status_code=502, detail="source size unknown")
    total = d.total
    start, end = _range(request.headers.get("range"), total)
    if start >= total:
        return Response(status_code=416, headers={"Content-Range": f"bytes */{total}"})
    length = end - start + 1
    headers = {"Accept-Ranges": "bytes", "Content-Length": str(length)}
    status = 200
    if request.headers.get("range"):
        status = 206
        headers["Content-Range"] = f"bytes {start}-{end}/{total}"

    if start <= d.bytes + AHEAD_WAIT or d.done:
        async def from_file():
            sent = 0
            async for chunk in d.read_from(start):
                chunk = chunk[: length - sent]
                if not chunk:
                    break
                yield chunk
                sent += len(chunk)
                if sent >= length:
                    break

        return StreamingResponse(from_file(), status_code=status, headers=headers, media_type="application/octet-stream")

    async def direct():
        # Exactly the bytes promised: a source that ignores Range sends the whole file from byte 0.
        skip = 0
        sent = 0
        async with httpx.AsyncClient(timeout=httpx.Timeout(20, read=30), follow_redirects=True) as client:
            async with client.stream("GET", d.url, headers={**d.headers, "Range": f"bytes={start}-{end}"}) as r:
                if r.status_code == 200:
                    skip = start
                async for chunk in r.aiter_bytes(256 * 1024):
                    if skip:
                        cut = min(skip, len(chunk))
                        chunk, skip = chunk[cut:], skip - cut
                    chunk = chunk[: length - sent]
                    if chunk:
                        yield chunk
                        sent += len(chunk)
                    if sent >= length:
                        break

    return StreamingResponse(direct(), status_code=status, headers=headers, media_type="application/octet-stream")


# ---- video details and search ---------------------------------------------------------------


@router.get("/video/{video_id}", dependencies=auth)
async def video(video_id: str) -> dict:
    try:
        d = await ytinfo.info(video_id)
    except ytinfo.YtError as e:
        raise HTTPException(status_code=422, detail=str(e)) from e
    out = ytinfo.details(d)
    state = await _account_state(video_id)
    out["saved"] = state["saved"] if state else library.is_saved(video_id)
    out["subscribed"] = (state["subscribed"] if state and state["subscribed"] is not None
                         else library.is_subscribed(out["channel_id"]))  # fmt: skip
    out["like"] = state["like"] if state else ""
    out["position"] = int(_resume_point(video_id, out["duration"]))
    return out


@router.post("/video/{video_id}/like", dependencies=auth)
async def like(video_id: str, status: str = Query(..., pattern="^(LIKE|DISLIKE|INDIFFERENT)$")) -> dict:
    if not account.signed_in:
        raise HTTPException(status_code=409, detail="Sign in to YouTube in Settings to like videos")
    try:
        await account.like(video_id, status)
    except Exception as e:  # noqa: BLE001
        raise HTTPException(status_code=502, detail="YouTube didn't take the like. Try again") from e
    return {"like": status}


@router.get("/video/{video_id}/next", dependencies=auth)
async def up_next(video_id: str) -> dict:
    """What to watch after this video, as a list like the feed's (from the YouTube account's view of it)."""
    items: list[dict] = []
    if account.signed_in:
        try:
            items = await account.related(video_id)
        except Exception as e:  # noqa: BLE001 - the player just shows no list
            print(f"[account] up next for {video_id} failed: {e!r}", flush=True)
    items = [{k: v for k, v in i.items() if k != "short"} for i in items]
    for i in items:
        local = int(library.position(i["id"]))
        if local:
            i["position"] = local
    from ..thumbsvc import prewarm

    prewarm([i["id"] for i in items], hero_count=0)
    return {"items": items, "next": None}


_warm_latest = ""


QUALITY_KEYS = ["high", "low", "std", "high", "ultra", "audio", "ultraplus"]  # the 3DS's Quality setting (Auto: High, from std up)


def warm_for_device(video_id: str, device: int) -> None:
    """Get a video ready the way this 3DS would play it (its reported settings), before it asks.
    Used for the top search result: the video most likely to be played next."""
    from .. import devices

    v = (devices.view(device) or {}).get("values", {})
    q = v.get("quality", 0)
    quality = QUALITY_KEYS[q] if isinstance(q, int) and 0 <= q < len(QUALITY_KEYS) else "std"
    lang = v.get("audio_lang") or ""
    lang = "" if lang == "orig" else (lang or v.get("console_lang") or "")
    start_warm(video_id, quality, str(lang).lower()[:12], v.get("sb_mode", 1) != 0, "std" if q == 0 else "")


def start_warm(video_id: str, quality: str, lang: str, sb: bool, first: str = "") -> None:
    global _warm_latest
    _warm_latest = video_id
    ytinfo.warm(video_id)
    _extras_task(video_id, sb)  # ready for Play
    if quality:
        asyncio.ensure_future(_prewarm(video_id, quality, lang, first))


@router.post("/video/{video_id}/warm", dependencies=auth)
async def warm(video_id: str, quality: str = Query("", pattern="^(|low|std|high|ultra|ultraplus|audio)$"),
               lang: str = Query("", max_length=12, pattern=r"^[A-Za-z-]*$"), sb: int = Query(1, ge=0, le=1),
               first: str = Query("", pattern=STEP)) -> dict:  # fmt: skip
    """The 3DS rested on this video: look it up now, and (when it says how it would play it)
    start the transcode, so Play starts at once."""
    start_warm(video_id, quality, lang.lower(), bool(sb), first)
    return {"ok": True}


async def _prewarm(video_id: str, quality: str, lang: str, first: str = "") -> None:
    for _ in range(200):  # wait for the lookup (on its own worker), while this is still the latest
        if _warm_latest != video_id:
            return
        if ytinfo.cached(video_id):
            break
        await asyncio.sleep(0.1)
    else:
        return
    if _warm_latest != video_id:
        return
    d = ytinfo.cached(video_id) or {}
    start = int(_resume_point(video_id, float(d.get("duration") or 0)) // transcode.SEG)
    try:
        await transcode.prewarm(video_id, quality, lang, start, first)
    except Exception as e:  # noqa: BLE001
        print(f"[play] getting {video_id} ready failed: {e!r}", flush=True)
