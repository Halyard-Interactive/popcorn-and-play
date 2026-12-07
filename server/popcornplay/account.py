"""Your YouTube account, signed in the way TV apps do it.

The 3DS (or the dashboard) shows a short code; you enter it at
google.com/device on a phone or PC and approve. No API key, no Google Cloud
project, no Takeout. The server then reads your subscriptions feed, history
and Watch Later with YouTube's own TV-app requests, and keeps a refresh token
in its database (on this PC only).

YouTube doesn't document any of this; it is what YouTube's TV apps use. If it
stops working, the app falls back to the channels you subscribed to in it.
"""

from __future__ import annotations

import asyncio
import json
import random
import re
import string
import time
import uuid
from urllib.parse import parse_qsl, urlencode, urlsplit, urlunsplit

import httpx

from . import db
from .config import settings

CLIENT_ID = "861556708454-d6dlm3lh05idd8npek18k6be8ba3oc68.apps.googleusercontent.com"
CLIENT_SECRET = "SboVhoG9s0rNafixCSGGKXAT"
SCOPE = "http://gdata.youtube.com https://www.googleapis.com/auth/youtube"
DEVICE_CODE_URL = "https://www.youtube.com/o/oauth2/device/code"
TOKEN_URL = "https://www.youtube.com/o/oauth2/token"
API = "https://www.youtube.com/youtubei/v1"
PAGE = 20
CPN_CHARS = string.ascii_letters + string.digits + "-_"
STATE_TTL = 120  # seconds a video's subscribed/liked state is reused
WL_TTL = 300  # seconds the Watch Later membership list is reused


class AccountError(Exception):
    pass


def _tv_client() -> tuple[dict, str]:
    """YouTube's TV app identity, as yt-dlp currently knows it (kept up to date with yt-dlp)."""
    try:
        from yt_dlp.extractor.youtube._base import INNERTUBE_CLIENTS

        client = dict(INNERTUBE_CLIENTS["tv"]["INNERTUBE_CONTEXT"]["client"])
    except Exception:  # noqa: BLE001
        client = {"clientName": "TVHTML5", "clientVersion": "7.20260707.07.00",
                  "userAgent": "Mozilla/5.0 (ChromiumStylePlatform) Cobalt/25.lts.30.1034943-gold (unlike Gecko), "
                               "Unknown_TV_Unknown_0/Unknown (Unknown, Unknown)"}  # fmt: skip
    ua = client.pop("userAgent", "Mozilla/5.0 (ChromiumStylePlatform) Cobalt/Version")
    client.update({"hl": "en", "gl": "US"})
    return client, ua


# ---- reading YouTube's TV responses ----------------------------------------------------------------


def _text(o) -> str:
    if not isinstance(o, dict):
        return ""
    if "simpleText" in o:
        return o["simpleText"]
    return "".join(r.get("text", "") for r in o.get("runs", []))


def _views(s: str) -> int:
    m = re.search(r"([\d.,]+)\s*([KMB]?)", s.replace(" ", " "))
    if not m or "view" not in s.lower():
        return 0
    n = float(m.group(1).replace(",", ""))
    return int(n * {"": 1, "K": 1e3, "M": 1e6, "B": 1e9}[m.group(2)])


def _age(s: str, now: float) -> int:
    m = re.search(r"(\d+)\s+(second|minute|hour|day|week|month|year)s?\s+ago", s)
    if not m:
        return 0
    unit = {"second": 1, "minute": 60, "hour": 3600, "day": 86400, "week": 604800, "month": 2629800,
            "year": 31557600}[m.group(2)]  # fmt: skip
    return int(now - int(m.group(1)) * unit)


def _duration(s: str) -> int:
    if not re.fullmatch(r"\d+(:\d{2}){1,2}", s or ""):
        return 0
    secs = 0
    for part in s.split(":"):
        secs = secs * 60 + int(part)
    return secs


def _walk(o, key: str):
    """Every value under `key`, anywhere in the tree."""
    if isinstance(o, dict):
        for k, v in o.items():
            if k == key:
                yield v
            yield from _walk(v, key)
    elif isinstance(o, list):
        for v in o:
            yield from _walk(v, key)


def parse_tiles(data: dict, now: float | None = None) -> tuple[list[dict], str | None]:
    """Videos and the next-page token from a TV browse response."""
    now = now or time.time()
    items, seen = [], set()
    for tile in _walk(data, "tileRenderer"):
        if not isinstance(tile, dict):
            continue
        vid = tile.get("contentId") or next(iter(_walk(tile.get("onSelectCommand", {}), "videoId")), None)
        ctype = tile.get("contentType", "")
        if not vid or vid in seen or (ctype and "VIDEO" not in ctype and "SHORTS" not in ctype):
            continue
        seen.add(vid)
        meta = tile.get("metadata", {}).get("tileMetadataRenderer", {})
        lines = []
        for line in meta.get("lines", []):
            parts = [_text(i.get("lineItemRenderer", {}).get("text")) for i in line.get("lineRenderer", {}).get("items", [])]
            lines.append([p for p in parts if p and p.strip() not in ("•", "·")])
        flat = [p for line in lines for p in line]
        header = tile.get("header", {}).get("tileHeaderRenderer", {})
        duration = 0
        position = 0
        for ov in header.get("thumbnailOverlays", []):
            duration = duration or _duration(_text(ov.get("thumbnailOverlayTimeStatusRenderer", {}).get("text")))
            pct = ov.get("thumbnailOverlayResumePlaybackRenderer", {}).get("percentDurationWatched")
            if pct:
                position = int(pct)  # percent for now; scaled below once the duration is known
        channel_id = next((b for b in _walk(tile, "browseId") if isinstance(b, str) and b.startswith("UC")), "")
        short = "SHORTS" in ctype or any(True for _ in _walk(tile.get("onSelectCommand", {}), "reelWatchEndpoint"))
        items.append({
            "id": vid,
            "title": _text(meta.get("title")),
            "channel": lines[0][0] if lines and lines[0] else "",
            "channel_id": channel_id,
            "views": next((_views(p) for p in flat if _views(p)), 0),
            "published": next((_age(p, now) for p in flat if _age(p, now)), 0),
            "duration": duration,
            "position": duration * position // 100 if duration else 0,
            "short": short,
        })  # fmt: skip
    token = next(iter(_walk(data, "nextContinuationData")), {}).get("continuation") if data else None
    if not token:
        token = next((c.get("token") for c in _walk(data, "continuationCommand") if isinstance(c, dict)), None)
    return items, token


# ---- the account ------------------------------------------------------------------------------------


class Account:
    def __init__(self) -> None:
        self.state = "signed_out"  # signed_out | waiting | signed_in
        self.user_code = ""
        self.verify_url = "https://www.google.com/device"
        self.expires_at = 0.0
        self.error = ""
        self.name = ""
        self.handle = ""
        self.photo = ""
        self._device_code = ""
        self._interval = 5
        self._poll: asyncio.Task | None = None
        self._access = ""
        self._access_until = 0.0
        self._pages: dict[str, list[str | None]] = {}
        self._loaded = False
        self._state: dict[str, tuple[float, dict]] = {}  # video -> (when, {subscribed, like, channel_id})
        self._wl: tuple[float, set[str]] = (0.0, set())
        self._wl_lock = asyncio.Lock()
        self._watch: dict[str, dict] = {}  # video -> where to report watch time
        self._related: dict[str, list[dict]] = {}  # video -> "up next" videos from its page
        self.positions: dict[str, int] = {}  # resume points YouTube showed in the account's history
        self._profile_tried = False

    def _load(self) -> None:
        if self._loaded:
            return
        self._loaded = True
        if db.kv_get("yt_refresh"):
            self.state = "signed_in"
            self.name = db.kv_get("yt_name", "") or ""
            self.handle = db.kv_get("yt_handle", "") or ""
            self.photo = db.kv_get("yt_photo", "") or ""

    @property
    def signed_in(self) -> bool:
        self._load()
        return self.state == "signed_in"

    def status(self) -> dict:
        self._load()
        out = {"state": self.state, "name": self.name, "handle": self.handle, "photo": bool(self.photo),
               "error": self.error}  # fmt: skip
        if self.state == "waiting":
            out.update({"code": self.user_code, "url": self.verify_url,
                        "expires_in": max(0, int(self.expires_at - time.time()))})  # fmt: skip
        return out

    async def start(self) -> dict:
        """Ask YouTube for a code to enter at google.com/device; wait for approval in the background."""
        self._load()
        if self.state == "waiting" and time.time() < self.expires_at - 30:
            return self.status()
        device_id = db.kv_get("yt_device_id") or uuid.uuid4().hex
        db.kv_set("yt_device_id", device_id)
        async with httpx.AsyncClient(timeout=20) as c:
            r = await c.post(DEVICE_CODE_URL, data={"client_id": CLIENT_ID, "scope": SCOPE, "device_id": device_id,
                                                    "device_model": "ytlr::"})  # fmt: skip
        if r.status_code != 200:
            self.error = "YouTube didn't give a sign-in code. Try again in a minute"
            raise AccountError(self.error)
        j = r.json()
        self._device_code = j["device_code"]
        self.user_code = j["user_code"]
        self.verify_url = j.get("verification_url", self.verify_url)
        self.expires_at = time.time() + int(j.get("expires_in", 1800))
        self._interval = int(j.get("interval", 5))
        self.state = "waiting"
        self.error = ""
        if self._poll is None or self._poll.done():
            self._poll = asyncio.ensure_future(self._wait_for_approval())
        return self.status()

    async def _wait_for_approval(self) -> None:
        async with httpx.AsyncClient(timeout=20) as c:
            while self.state == "waiting" and time.time() < self.expires_at:
                await asyncio.sleep(self._interval)
                r = await c.post(TOKEN_URL, data={"client_id": CLIENT_ID, "client_secret": CLIENT_SECRET,
                                                  "code": self._device_code,
                                                  "grant_type": "http://oauth.net/grant_type/device/1.0"})  # fmt: skip
                j = r.json() if r.headers.get("content-type", "").startswith("application/json") else {}
                err = j.get("error")
                if err == "authorization_pending":
                    continue
                if err == "slow_down":
                    self._interval += 5
                    continue
                if err or "refresh_token" not in j:
                    self.state = "signed_out"
                    self.error = "Sign-in was cancelled" if err == "access_denied" else "Sign-in didn't finish. Try again"
                    return
                db.kv_set("yt_refresh", j["refresh_token"])
                self._access = j["access_token"]
                self._access_until = time.time() + int(j.get("expires_in", 3600)) - 60
                self.state = "signed_in"
                self.error = ""
                print("[account] signed in", flush=True)
                try:
                    await self._fetch_name()
                except Exception as e:  # noqa: BLE001
                    print(f"[account] couldn't read the account name: {e!r}", flush=True)
                return
        if self.state == "waiting":
            self.state = "signed_out"
            self.error = "The code expired. Get a new one"

    def sign_out(self) -> None:
        for k in ("yt_refresh", "yt_name", "yt_handle", "yt_photo"):
            db.kv_set(k, "")
        self.state = "signed_out"
        self.name = self.handle = self.photo = ""
        self._access = ""
        self._pages.clear()
        self._state.clear()
        self._wl = (0.0, set())
        self._watch.clear()
        self.positions.clear()

    async def _token(self) -> str:
        if self._access and time.time() < self._access_until:
            return self._access
        refresh = db.kv_get("yt_refresh")
        if not refresh:
            raise AccountError("Not signed in")
        async with httpx.AsyncClient(timeout=20) as c:
            r = await c.post(TOKEN_URL, data={"client_id": CLIENT_ID, "client_secret": CLIENT_SECRET,
                                              "refresh_token": refresh, "grant_type": "refresh_token"})  # fmt: skip
        j = r.json() if r.status_code < 500 else {}
        if j.get("error") in ("invalid_grant", "unauthorized_client"):
            self.sign_out()
            self.error = "YouTube signed this server out. Sign in again"
            raise AccountError(self.error)
        if "access_token" not in j:
            raise AccountError("YouTube sign-in isn't answering")
        self._access = j["access_token"]
        self._access_until = time.time() + int(j.get("expires_in", 3600)) - 60
        return self._access

    async def call(self, endpoint: str, body: dict, keep: bool = True) -> dict:
        client, ua = _tv_client()
        token = await self._token()
        async with httpx.AsyncClient(timeout=20) as c:
            r = await c.post(f"{API}/{endpoint}", params={"prettyPrint": "false"},
                             json={"context": {"client": client}, **body},
                             headers={"Authorization": f"Bearer {token}", "User-Agent": ua,
                                      "X-YouTube-Client-Name": "7",
                                      "X-YouTube-Client-Version": client.get("clientVersion", "")})  # fmt: skip
        if r.status_code == 401:
            self._access = ""
        if r.status_code != 200:
            raise AccountError(f"YouTube answered {r.status_code}")
        data = r.json()
        if not keep:
            return data
        # Keep the latest of each kind of answer: if YouTube changes its layout, this shows how.
        try:
            name = re.sub(r"\W", "_", body.get("browseId", endpoint))[:40]
            (settings.logs_dir / f"account_{name}.json").write_text(json.dumps(data)[:2_000_000], encoding="utf-8")
        except OSError:
            pass
        return data

    async def _fetch_name(self) -> None:
        """The name and @handle set on the YouTube channel (what YouTube shows, not the Google account's email)."""
        data = await self.call("account/accounts_list", {})
        name = next((_text(v) for v in _walk(data, "accountName") if _text(v)), "")
        handle = next((_text(v) for v in _walk(data, "channelHandle") if _text(v)), "")
        if name:
            self.name = name
            db.kv_set("yt_name", name)
        if handle.startswith("@"):
            self.handle = handle
            db.kv_set("yt_handle", handle)
        # The channel's picture: the biggest size YouTube lists (a Google image URL, resized by its suffix).
        thumbs = [t for p in _walk(data, "accountPhoto") if isinstance(p, dict) for t in p.get("thumbnails", [])]
        if thumbs:
            url = max(thumbs, key=lambda t: t.get("width") or 0).get("url", "")
            url = ("https:" + url) if url.startswith("//") else url
            if url.startswith("https://"):
                self.photo = url
                db.kv_set("yt_photo", url)

    async def ensure_profile(self) -> None:
        """Sign-ins from before handles were read: read it once."""
        if self.signed_in and (not self.handle or not self.photo) and not self._profile_tried:
            self._profile_tried = True
            try:
                await self._fetch_name()
            except Exception as e:  # noqa: BLE001
                print(f"[account] couldn't read the account name: {e!r}", flush=True)

    async def videos(self, browse_id: str, page: int) -> tuple[list[dict], bool]:
        """One page of a TV list: FEsubscriptions, FEhistory or VLWL."""
        pages = self._pages.setdefault(browse_id, [None])
        if page == 0:
            pages[:] = [None]
            data = await self.call("browse", {"browseId": browse_id})
        elif page < len(pages) and pages[page]:
            data = await self.call("browse", {"continuation": pages[page]})
        else:
            return [], False
        items, token = parse_tiles(data)
        if token:
            del pages[page + 1 :]
            pages.append(token)
        if browse_id == "FEhistory":
            for i in items:
                if i.get("position"):
                    self.positions[i["id"]] = int(i["position"])
        elif browse_id == "VLWL" and page == 0 and not token:
            self._wl = (time.time(), {i["id"] for i in items})  # the whole list fit on one page
        return items, bool(token)

    # ---- per-video state: subscribed, liked, in Watch Later -----------------------------------------

    async def video_state(self, video_id: str) -> dict:
        """{"subscribed", "like", "channel_id"} as YouTube shows them on the video's page."""
        hit = self._state.get(video_id)
        if hit and time.time() - hit[0] < STATE_TTL:
            return hit[1]
        data = await self.call("next", {"videoId": video_id}, keep=False)
        st = {"subscribed": None, "like": "INDIFFERENT", "channel_id": ""}
        for owner in _walk(data, "videoOwnerRenderer"):
            btn = next(iter(_walk(owner, "subscribeButtonRenderer")), None)
            if isinstance(btn, dict) and "subscribed" in btn:
                st["subscribed"] = bool(btn["subscribed"])
                st["channel_id"] = btn.get("channelId") or next(
                    (b for b in _walk(owner, "browseId") if isinstance(b, str) and b.startswith("UC")), "")
                break
        related, _ = parse_tiles(data)
        self._related[video_id] = [i for i in related if i["id"] != video_id and not i.get("short")][:24]
        if len(self._related) > 50:
            self._related.pop(next(iter(self._related)))
        like = next((b for b in _walk(data, "likeButtonRenderer")
                     if isinstance(b, dict) and (b.get("target") or {}).get("videoId") == video_id), None)  # fmt: skip
        if like:
            st["like"] = like.get("likeStatus", "INDIFFERENT")
        self._state[video_id] = (time.time(), st)
        if len(self._state) > 300:
            for k in sorted(self._state, key=lambda k: self._state[k][0])[:100]:
                self._state.pop(k, None)
        return st

    async def related(self, video_id: str) -> list[dict]:
        """What YouTube suggests watching after this video (for the player's Up next)."""
        if video_id not in self._related:
            self._state.pop(video_id, None)
            await self.video_state(video_id)
        return self._related.get(video_id, [])

    def forget_state(self, video_id: str | None = None, channel_id: str | None = None) -> None:
        if video_id:
            self._state.pop(video_id, None)
        if channel_id:
            for k, (_t, st) in list(self._state.items()):
                if st.get("channel_id") == channel_id:
                    self._state.pop(k, None)

    async def watch_later_ids(self) -> set[str]:
        """Which videos are in the account's Watch Later (first 200 or so), reused for a few minutes."""
        async with self._wl_lock:
            when, ids = self._wl
            if time.time() - when < WL_TTL:
                return ids
            found: set[str] = set()
            data = await self.call("browse", {"browseId": "VLWL"}, keep=False)
            for _ in range(10):
                items, token = parse_tiles(data)
                found.update(i["id"] for i in items)
                if not token:
                    break
                data = await self.call("browse", {"continuation": token}, keep=False)
            self._wl = (time.time(), found)
            return found

    async def like(self, video_id: str, status: str) -> None:
        """status: LIKE, DISLIKE or INDIFFERENT (take the like or dislike back)."""
        if status == "INDIFFERENT":
            await self.call("like/removelike", {"target": {"videoId": video_id}}, keep=False)
        else:
            await self.call("like/like" if status == "LIKE" else "like/dislike", {"target": {"videoId": video_id}},
                            keep=False)  # fmt: skip
        hit = self._state.get(video_id)
        if hit:
            hit[1]["like"] = status

    # ---- the account's watch history ---------------------------------------------------------------

    async def _ping(self, base: str, extra: dict) -> None:
        parts = urlsplit(base)
        qs = dict(parse_qsl(parts.query, keep_blank_values=True))
        qs.update({k: str(v) for k, v in extra.items()})
        url = urlunsplit(parts._replace(query=urlencode(qs)))
        _client, ua = _tv_client()
        token = await self._token()
        async with httpx.AsyncClient(timeout=15) as c:
            r = await c.get(url, headers={"Authorization": f"Bearer {token}", "User-Agent": ua})
        if r.status_code >= 400:
            raise AccountError(f"YouTube answered {r.status_code}")

    async def start_watch(self, video_id: str, position: float = 0) -> None:
        """Tell YouTube the account started watching, as its TV app does: the video
        goes into the account's history on youtube.com and every other app."""
        data = await self.call("player", {"videoId": video_id}, keep=False)
        pt = data.get("playbackTracking") or {}
        playback = (pt.get("videostatsPlaybackUrl") or {}).get("baseUrl")
        watchtime = (pt.get("videostatsWatchtimeUrl") or {}).get("baseUrl")
        if not playback:
            raise AccountError("YouTube gave no way to note the watch")
        length = float((data.get("videoDetails") or {}).get("lengthSeconds") or 0)
        cpn = "".join(random.choice(CPN_CHARS) for _ in range(16))
        self._watch[video_id] = {"watchtime": watchtime, "cpn": cpn, "last": position, "len": length,
                                 "at": time.time()}  # fmt: skip
        await self._ping(playback, {"ver": "2", "cpn": cpn, "cmt": f"{position:.3f}"})

    async def watch_progress(self, video_id: str, position: float, final: bool = False) -> None:
        """Report watch time since the last report; YouTube keeps the resume point from it."""
        w = self._watch.get(video_id)
        if not w or not w["watchtime"]:
            return
        st = min(w["last"], position)
        await self._ping(w["watchtime"], {"ver": "2", "cpn": w["cpn"], "st": f"{st:.3f}", "et": f"{position:.3f}",
                                          "cmt": f"{position:.3f}", "len": f"{w['len']:.3f}",
                                          "state": "paused" if final else "playing"})  # fmt: skip
        w["last"] = position
        if final:
            self._watch.pop(video_id, None)
        self.positions[video_id] = int(position)

    async def subscribe(self, channel_id: str, on: bool) -> None:
        await self.call("subscription/subscribe" if on else "subscription/unsubscribe", {"channelIds": [channel_id]},
                        keep=False)  # fmt: skip
        self.forget_state(channel_id=channel_id)

    async def watch_later(self, video_id: str, on: bool) -> None:
        action = ({"action": "ACTION_ADD_VIDEO", "addedVideoId": video_id} if on
                  else {"action": "ACTION_REMOVE_VIDEO_BY_VIDEO_ID", "removedVideoId": video_id})  # fmt: skip
        await self.call("browse/edit_playlist", {"playlistId": "WL", "actions": [action]}, keep=False)
        when, ids = self._wl
        if when:
            (ids.add if on else ids.discard)(video_id)


account = Account()
