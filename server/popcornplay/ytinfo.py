"""Everything we ask YouTube goes through yt-dlp, anonymously (no cookies, no API key).

Video info is cached (format URLs live for hours) so highlighting a video on
the 3DS can warm it up and Play starts quickly. yt-dlp is blocking, so calls
run on a small thread pool.
"""

from __future__ import annotations

import asyncio
import re
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass

from . import tools

INFO_TTL = 60 * 60  # how long a lookup is good when its addresses don't say
SPARE = 45 * 60  # ...and when they do: until this long before they run out (a long video takes a while to fetch)
SEARCH_TTL = 10 * 60
_pool = ThreadPoolExecutor(max_workers=4, thread_name_prefix="yt")
_info: dict[str, tuple[float, dict]] = {}
_info_wait: dict[str, asyncio.Future] = {}
_search_cache: dict[tuple[str, int], tuple[float, list[dict]]] = {}
BOT_PAUSE = 600  # after YouTube's bot check, no lookups ahead of Play for this long
BOT_HOLD = 180  # ...and Play doesn't ask YouTube again for this long (every retry would count against us)
WARM_GAP = 2.5  # seconds between lookups ahead of Play
_bot_until = 0.0
_bot_hold_until = 0.0


class YtError(Exception):
    """A user-facing reason the video can't be used."""


class BotCheck(YtError):
    """YouTube answered an anonymous lookup with "Sign in to confirm you're not a bot"."""


def _opts(**extra) -> dict:
    o = {"quiet": True, "no_warnings": True, "noplaylist": True, "skip_download": True, "socket_timeout": 15}
    deno = tools.find("deno")
    if deno:
        o["js_runtimes"] = {"deno": {"path": deno}}
    o.update(extra)
    return o


def _friendly(e: Exception) -> str:
    msg = str(e)
    for key, text in (
        ("not a bot", "YouTube is double-checking this PC. Try again in a few minutes"),
        ("Private video", "This video is private"),
        ("members-only", "This video is for channel members"),
        ("Sign in to confirm your age", "This video is age-restricted"),
        ("not available", "This video isn't available"),
        ("removed", "This video was removed"),
        ("live event will begin", "This live stream hasn't started"),
    ):
        if key in msg:
            return text
    return "YouTube didn't answer for this video"


_local = threading.local()


def _ydl(kind: str):
    """One yt-dlp instance per worker thread, kept: it remembers YouTube's player code
    and its solved challenges between videos, which saves time on every Play after the first."""
    from yt_dlp import YoutubeDL

    ydl = getattr(_local, kind, None)
    if ydl is None or getattr(_local, kind + "_uses", 0) > 200:  # a fresh one now and then
        if kind == "search":
            opts = _opts(extract_flat="in_playlist")
        elif kind == "account":  # as the TV app does when signed in (see _extract_signed_in)
            opts = _opts(extractor_args={"youtube": {"player_client": ["tv"]}})
        else:
            # HLS and DASH manifests are extra requests for formats we never use (only plain files are
            # played): skipping them takes about half a second off every lookup.
            args: dict = {"skip": ["hls", "dash", "translated_subs"]}
            if kind == "quick":  # asks as one app instead of two, the one that needs no JavaScript worked out
                args |= {"player_client": ["visionos"], "player_skip": ["js"]}
            opts = _opts(extractor_args={"youtube": args})
        ydl = YoutubeDL(opts)
        setattr(_local, kind, ydl)
        setattr(_local, kind + "_uses", 0)
    setattr(_local, kind + "_uses", getattr(_local, kind + "_uses", 0) + 1)
    return ydl


_quick_off_until = 0.0
_quick_misses = 0


def _playable(d: dict) -> bool:
    """Does it have what playing needs: a picture and a sound, each in a plain file?"""
    plain = [f for f in d.get("formats") or [] if f.get("url") and str(f.get("protocol", "")).startswith("http") and "m3u8" not in str(f.get("protocol"))]
    return (any(f.get("vcodec") not in (None, "none") and f.get("acodec") in (None, "none") for f in plain)
            and any(f.get("acodec") not in (None, "none") and f.get("vcodec") in (None, "none") for f in plain))  # fmt: skip


def _extract(video_id: str) -> dict:
    """The quick way, which is enough for nearly every video; else, or when it fails, yt-dlp's own. When the quick way
    keeps failing (YouTube changes such things), it's left alone for an hour."""
    global _quick_off_until, _quick_misses
    if time.time() >= _quick_off_until:
        try:
            ydl = _ydl("quick")
            d = ydl.sanitize_info(ydl.extract_info(f"https://www.youtube.com/watch?v={video_id}", download=False))
            if _playable(d):
                _quick_misses = 0
                return d
        except Exception as e:  # noqa: BLE001 - the full lookup says what's wrong
            setattr(_local, "quick", None)
            print(f"[yt] {video_id}: the quick lookup didn't work ({str(e)[:120]})", flush=True)
        _quick_misses += 1
        if _quick_misses >= 3:
            _quick_misses, _quick_off_until = 0, time.time() + 3600
    return _extract_full(video_id)


def _extract_full(video_id: str) -> dict:
    ydl = _ydl("info")
    try:
        return ydl.sanitize_info(ydl.extract_info(f"https://www.youtube.com/watch?v={video_id}", download=False))
    except Exception as e:  # noqa: BLE001 - yt-dlp raises many types
        setattr(_local, "info", None)  # start clean after an error
        if "not a bot" in str(e):
            global _bot_until, _bot_hold_until
            _bot_until = time.time() + BOT_PAUSE
            _bot_hold_until = time.time() + BOT_HOLD
            print("[yt] YouTube asked for a bot check: no lookups ahead of Play for 10 minutes", flush=True)
            raise BotCheck(_friendly(e)) from e
        raise YtError(_friendly(e)) from e


# ---- signed-in lookups ----------------------------------------------------------------------------
# When YouTube bot-checks anonymous lookups from this PC, Play looks the video up as the YouTube
# account signed in on this server instead, the way the YouTube TV app does: the account's sign-in
# token goes with yt-dlp's requests to YouTube's API, for that lookup only (other threads and other
# lookups stay anonymous). Used only while anonymous lookups are refused, to use the account as
# little as possible.

_auth = threading.local()
_auth_hooked = False


def _hook_auth() -> None:
    """Make yt-dlp send this thread's sign-in token (if any) with its YouTube API requests."""
    global _auth_hooked
    if _auth_hooked:
        return
    from yt_dlp.extractor.youtube._base import YoutubeBaseInfoExtractor

    plain = YoutubeBaseInfoExtractor.generate_api_headers

    def generate_api_headers(self, *args, **kwargs):
        headers = plain(self, *args, **kwargs)
        token = getattr(_auth, "token", None)
        if token:
            headers["Authorization"] = f"Bearer {token}"
        return headers

    YoutubeBaseInfoExtractor.generate_api_headers = generate_api_headers
    _auth_hooked = True


def _extract_signed_in(video_id: str, token: str) -> dict:
    _hook_auth()
    ydl = _ydl("account")
    _auth.token = token
    try:
        return ydl.sanitize_info(ydl.extract_info(f"https://www.youtube.com/watch?v={video_id}", download=False))
    except Exception as e:  # noqa: BLE001
        setattr(_local, "account", None)
        msg = _friendly(e)
        if "not a bot" in str(e):
            msg = "YouTube is double-checking this PC, even signed in. Try again later"
        raise YtError(msg) from e
    finally:
        _auth.token = None


async def _lookup(video_id: str, pool: ThreadPoolExecutor | None) -> dict:
    """Anonymous first; while YouTube bot-checks this PC, as the signed-in account."""
    loop = asyncio.get_running_loop()
    if time.time() >= _bot_hold_until:
        try:
            return await loop.run_in_executor(pool or _pool, _extract, video_id)
        except BotCheck:
            pass
    from . import db
    from .account import AccountError, account

    if account.signed_in and db.kv_get("signed_in_playback", "1") != "1":  # switched off on the dashboard
        wait = max(1, round((_bot_hold_until - time.time()) / 60))
        raise YtError(f"YouTube is double-checking this PC. Try again in {wait} min")
    if not account.signed_in:
        wait = max(1, round((_bot_hold_until - time.time()) / 60))
        raise YtError(f"YouTube is double-checking this PC. Sign in to YouTube in Settings, or try again in {wait} min")
    try:
        token = await account._token()
    except AccountError as e:
        raise YtError(str(e)) from e
    print(f"[yt] {video_id}: looking it up as the signed-in account (YouTube is checking anonymous lookups)", flush=True)
    return await loop.run_in_executor(pool or _pool, _extract_signed_in, video_id, token)


_ID = re.compile(r"^[A-Za-z0-9_-]{11}$")
_EXPIRE = re.compile(r"[?&/]expire[=/](\d{10})")


def valid_id(video_id: str) -> bool:
    return bool(_ID.match(video_id or ""))


# Lookups also go to disk (just what playing needs), so a server restart doesn't lose them: the
# stream addresses YouTube hands out last for hours, and a lookup takes seconds.
_KEEP = ("id", "title", "channel", "uploader", "channel_id", "duration", "view_count", "like_count", "timestamp",
         "description", "chapters", "is_live", "channel_follower_count")
_KEEP_FORMAT = ("format_id", "url", "ext", "acodec", "vcodec", "abr", "tbr", "filesize", "filesize_approx", "protocol",
                "http_headers", "height", "width", "fps", "language", "language_preference", "format_note")


def _disk_path(video_id: str):
    from .config import settings

    return settings.cache_dir / "info" / f"{video_id}.json"


def _save_disk(video_id: str, data: dict) -> None:
    import json

    try:
        slim = {k: data.get(k) for k in _KEEP}
        slim["formats"] = [{k: f.get(k) for k in _KEEP_FORMAT if f.get(k) is not None} for f in data.get("formats") or []]
        p = _disk_path(video_id)
        p.parent.mkdir(parents=True, exist_ok=True)
        tmp = p.with_suffix(".tmp")
        tmp.write_text(json.dumps(slim), encoding="utf-8")
        tmp.replace(p)
    except OSError:
        pass


def _good(at: float, d: dict, spare: float = SPARE) -> bool:
    """Is a lookup from then still good? YouTube's addresses say when they run out, about six hours on."""
    ends = [int(m[1]) for f in d.get("formats") or [] if (m := _EXPIRE.search(f.get("url") or ""))]
    return time.time() < min(ends) - spare if ends else time.time() - at < INFO_TTL


def _load_disk(video_id: str) -> tuple[float, dict] | None:
    import json

    p = _disk_path(video_id)
    try:
        at = p.stat().st_mtime
        d = json.loads(p.read_text(encoding="utf-8"))
        return (at, d) if _good(at, d) else None
    except (OSError, ValueError):
        return None


async def info(video_id: str, fresh: bool = False, pool: ThreadPoolExecutor | None = None) -> dict:
    """Full info (formats included), cached; concurrent callers share one extraction."""
    hit = _info.get(video_id)
    if hit and not fresh and _good(*hit):
        return hit[1]
    if not fresh and valid_id(video_id):
        disk = await asyncio.to_thread(_load_disk, video_id)
        if disk:
            _info[video_id] = disk
            return disk[1]
    if video_id in _info_wait:
        return await asyncio.shield(_info_wait[video_id])
    loop = asyncio.get_running_loop()
    fut = loop.create_future()
    _info_wait[video_id] = fut
    try:
        t0 = time.time()
        data = await _lookup(video_id, pool)
        print(f"[yt] {video_id}: looked up in {time.time() - t0:.1f} s", flush=True)
        _info[video_id] = (time.time(), data)
        if valid_id(video_id):
            asyncio.get_running_loop().run_in_executor(None, _save_disk, video_id, data)
        fut.set_result(data)
        return data
    except Exception as e:
        fut.set_exception(e)
        fut.exception()  # mark retrieved
        raise
    finally:
        _info_wait.pop(video_id, None)


def cached(video_id: str) -> dict | None:
    hit = _info.get(video_id)
    return hit[1] if hit and _good(*hit) else None


_warm_pool = ThreadPoolExecutor(max_workers=1, thread_name_prefix="yt-warm")
_warm_next: str | None = None
_warm_busy = False


def warm(video_id: str) -> None:
    """Resolve a highlighted video ahead of Play, on its own worker so it never
    delays a Play or a search. Only the newest request waits: older ones are
    dropped (the user has moved on)."""
    global _warm_next
    hit = _info.get(video_id)
    if (hit and _good(*hit, SPARE * 2)) or video_id in _info_wait or time.time() < _bot_until:
        return
    _warm_next = video_id
    if not _warm_busy:
        asyncio.ensure_future(_warm_loop())


async def _warm_loop() -> None:
    global _warm_busy, _warm_next
    _warm_busy = True
    try:
        while _warm_next:
            vid, _warm_next = _warm_next, None
            try:
                await info(vid, pool=_warm_pool)
            except Exception:  # noqa: BLE001 - a failed warm-up just means Play does the work
                pass
            await asyncio.sleep(WARM_GAP)  # gentle on YouTube while the highlight moves around
    finally:
        _warm_busy = False


def details(d: dict) -> dict:
    """The parts of an info dict the 3DS shows."""
    return {
        "id": d.get("id"),
        "title": d.get("title") or "",
        "channel": d.get("channel") or d.get("uploader") or "",
        "channel_id": d.get("channel_id") or "",
        "duration": int(d.get("duration") or 0),
        "views": int(d.get("view_count") or 0),
        "likes": int(d.get("like_count") or 0),
        "published": int(d.get("timestamp") or 0),
        "description": (d.get("description") or "")[:2000],
        "live": bool(d.get("is_live")),
        "subscribers": int(d.get("channel_follower_count") or 0),
    }


def chapters(d: dict) -> list[dict]:
    """The video's chapters (from its description), for the seek bar."""
    out = []
    for c in d.get("chapters") or []:
        try:
            out.append({"t": int(c.get("start_time") or 0), "title": str(c.get("title") or "")[:60]})
        except (TypeError, ValueError):
            continue
    return out[:40] if len(out) > 1 else []


# ---- format choice ---------------------------------------------------------------------------


@dataclass
class Choice:
    video: dict
    audio: dict
    fps: float
    width: int
    height: int


CODEC_RANK = {"avc1": 0, "vp09": 1, "vp9": 1, "av01": 2}


def audio_lang_rank(f: dict, lang: str) -> int:
    """0 best. Videos can carry dubbed soundtracks: take the language asked for,
    else the original track, never a random dub."""
    fl = (f.get("language") or "").lower()
    note = (f.get("format_note") or "").lower()
    original = "original" in note or (f.get("language_preference") or -1) >= 10
    if lang and fl and (fl == lang or fl.split("-")[0] == lang.split("-")[0]):
        return 0
    if original:
        return 1
    if "default" in note or not fl:
        return 2
    return 3


def choose(d: dict, min_height: int = 360, lang: str = "") -> Choice:
    """Smallest video at least min_height tall (H.264 preferred: cheapest to decode), plus good audio
    in the preferred language (else the original soundtrack)."""
    if d.get("is_live"):
        raise YtError("Live streams aren't supported yet")
    fmts = [f for f in d.get("formats") or [] if f.get("url") and f.get("protocol", "https").startswith("http")]
    vids = [f for f in fmts if f.get("vcodec") not in (None, "none") and f.get("acodec") in (None, "none")]
    auds = [f for f in fmts if f.get("acodec") not in (None, "none") and f.get("vcodec") in (None, "none")]
    muxed = [f for f in fmts if f.get("vcodec") not in (None, "none") and f.get("acodec") not in (None, "none")]
    if (not vids or not auds) and muxed:
        # Only files with picture and sound together (signed-in lookups can get just these): use one
        # for both; the smallest at least min_height, else the biggest.
        best = min(muxed, key=lambda f: ((f.get("height") or 0) < min_height,
                                         (f.get("height") or 0) if (f.get("height") or 0) >= min_height else -(f.get("height") or 0)))
        return Choice(best, best, float(best.get("fps") or 30), int(best.get("width") or 0), int(best.get("height") or 0))
    if not vids or not auds:
        raise YtError("No playable formats for this video")

    def vkey(f: dict) -> tuple:
        h = f.get("height") or 0
        codec = (f.get("vcodec") or "").split(".")[0]
        return (h < min_height, h if h >= min_height else -h, CODEC_RANK.get(codec, 3), f.get("tbr") or 1e9)

    def akey(f: dict) -> tuple:
        abr = f.get("abr") or f.get("tbr") or 0
        # About 128 kbps is plenty for 128-160 kbps MP3 out; prefer the original mix
        # over YouTube's "drc" (dynamic range compressed) copy, and AAC (fast to decode here).
        drc = "drc" in str(f.get("format_id") or "")
        return (audio_lang_rank(f, lang), abr < 96, drc, abs(abr - 128),
                0 if (f.get("acodec") or "").startswith("mp4a") else 1)  # fmt: skip

    v = min(vids, key=vkey)
    a = min(auds, key=akey)
    return Choice(v, a, float(v.get("fps") or 30), int(v.get("width") or 0), int(v.get("height") or 0))


# ---- search ----------------------------------------------------------------------------------

PAGE = 20


def _search(query: str, count: int) -> list[dict]:
    ydl = _ydl("search")
    try:
        res = ydl.extract_info(f"ytsearch{count}:{query}", download=False)
    except Exception as e:  # noqa: BLE001
        setattr(_local, "search", None)
        raise YtError("Search didn't work. Try again") from e
    out = []
    for e in res.get("entries") or []:
        if not e or not e.get("id") or e.get("ie_key") not in (None, "Youtube"):
            continue
        url = e.get("url") or ""
        out.append({
            "id": e["id"],
            "title": e.get("title") or "",
            "channel": e.get("channel") or e.get("uploader") or "",
            "channel_id": e.get("channel_id") or "",
            "published": int(e.get("timestamp") or 0),
            "views": int(e.get("view_count") or 0),
            "duration": int(e.get("duration") or 0),
            "short": "/shorts/" in url,
            "live": e.get("live_status") == "is_live",
        })  # fmt: skip
    return out


_api_client = None
_api_loop = None
_search_tokens: dict[tuple[str, int], str] = {}  # (query, page) -> continuation for the next page


def _api():
    import httpx

    global _api_client, _api_loop
    loop = asyncio.get_running_loop()
    if _api_client is None or _api_loop is not loop:
        _api_client = httpx.AsyncClient(timeout=httpx.Timeout(8, connect=4), http2=False,
                                        limits=httpx.Limits(max_keepalive_connections=4, keepalive_expiry=300))  # fmt: skip
        _api_loop = loop
    return _api_client


def _web_client() -> dict:
    try:
        from yt_dlp.extractor.youtube._base import INNERTUBE_CLIENTS

        c = dict(INNERTUBE_CLIENTS["web"]["INNERTUBE_CONTEXT"]["client"])
    except Exception:  # noqa: BLE001
        c = {"clientName": "WEB", "clientVersion": "2.20260701.00.00"}
    c.update({"hl": "en", "gl": "US"})
    return c


def _text(o) -> str:
    if not isinstance(o, dict):
        return ""
    return o.get("simpleText") or "".join(r.get("text", "") for r in o.get("runs", []))


def parse_search(data: dict) -> tuple[list[dict], str | None]:
    """Videos and the continuation token from a youtubei/v1/search reply."""
    from .account import _age, _duration, _views, _walk

    now = time.time()
    out, seen = [], set()
    for v in _walk(data, "videoRenderer"):
        vid = v.get("videoId") if isinstance(v, dict) else None
        if not vid or vid in seen:
            continue
        seen.add(vid)
        owner = (v.get("ownerText") or v.get("longBylineText") or {}).get("runs") or [{}]
        channel_id = ((owner[0].get("navigationEndpoint") or {}).get("browseEndpoint") or {}).get("browseId", "")
        badges = str(v.get("badges", "")) + str(v.get("thumbnailOverlays", ""))
        out.append({
            "id": vid,
            "title": _text(v.get("title")),
            "channel": owner[0].get("text", ""),
            "channel_id": channel_id if channel_id.startswith("UC") else "",
            "published": _age(_text(v.get("publishedTimeText")), now),
            "views": _views(_text(v.get("viewCountText"))),
            "duration": _duration(_text(v.get("lengthText"))),
            "short": "SHORTS" in badges.upper(),
            "live": "LIVE" in badges.upper() and not _text(v.get("lengthText")),
        })  # fmt: skip
    token = next((c.get("token") for c in _walk(data, "continuationCommand") if isinstance(c, dict)), None)
    return out, token


async def _api_search(query: str, page: int) -> tuple[list[dict], bool] | None:
    """One page straight from YouTube's search API (about half a second); None to fall back to yt-dlp."""
    body: dict = {"context": {"client": _web_client()}}
    if page == 0:
        body["query"] = query
    else:
        token = _search_tokens.get((query, page))
        if not token:
            return None
        body["continuation"] = token
    try:
        r = await _api().post("https://www.youtube.com/youtubei/v1/search", params={"prettyPrint": "false"}, json=body,
                              headers={"Content-Type": "application/json", "Origin": "https://www.youtube.com",
                                       "X-YouTube-Client-Name": "1",
                                       "X-YouTube-Client-Version": body["context"]["client"]["clientVersion"]})  # fmt: skip
        if r.status_code != 200:
            return None
        items, token = parse_search(r.json())
    except Exception:  # noqa: BLE001 - anything odd: yt-dlp does it the long way
        return None
    if not items:
        return None
    if token:
        _search_tokens[(query, page + 1)] = token
        if len(_search_tokens) > 200:
            _search_tokens.pop(next(iter(_search_tokens)))
    return items, bool(token)


async def search(query: str, page: int) -> tuple[list[dict], bool]:
    """One page of results and whether there may be more. yt-dlp can't page, so
    each deeper page asks for more results and slices; results are cached."""
    key = (query.strip().lower(), page)
    hit = _search_cache.get(key)
    if hit and time.time() - hit[0] < SEARCH_TTL and hit[1] and isinstance(hit[1][0], tuple):
        return hit[1][0]  # a page from the search API: (items, more)
    if not (hit and time.time() - hit[0] < SEARCH_TTL):
        fast = await _api_search(key[0], page)
        if fast is not None:
            _search_cache[key] = (time.time(), [fast])
            return fast
    if hit and time.time() - hit[0] < SEARCH_TTL:
        items = hit[1]
    else:
        loop = asyncio.get_running_loop()
        items = await loop.run_in_executor(_pool, _search, query, (page + 1) * PAGE)
        _search_cache[key] = (time.time(), items)
    chunk = items[page * PAGE : (page + 1) * PAGE]
    return chunk, len(items) >= (page + 1) * PAGE
