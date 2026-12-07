"""The dashboard: a page on this PC (opened from the tray icon) to set up a
3DS, see what each one watched, change its settings, and turn on remote access.
Only reachable from this PC, and only with the key the tray icon puts in the
address. The key is kept in the database and the browser keeps it as a cookie,
so the page survives refreshes and server restarts.
"""

from __future__ import annotations

import io
import threading
import os
import secrets
import shutil
import sys
import time
from pathlib import Path

from fastapi import APIRouter, Body, Depends, HTTPException, Request
from fastapi.responses import FileResponse, HTMLResponse, RedirectResponse, Response

from .. import __version__, autostart, db, devices, installer, library, offline, pairing, selfupdate, tools, transcode
from ..config import FROZEN, client_dir, settings
from ..netinfo import from_this_pc, lan_ips
from ..account import AccountError, account
from ..remote import remote

router = APIRouter()
COOKIE = "popcorn_admin"
COOKIE_AGE = 400 * 86400  # browsers cap cookies at 400 days
WEB = Path(__file__).resolve().parent.parent / "web"  # PyInstaller keeps the package layout
_key: tuple = (None, "")  # (database it came from, key)


def admin_key() -> str:
    """The dashboard's key: made once, kept in the database."""
    global _key
    if db._db_path is None:
        settings.ensure_dirs()
        db.init(settings.db_path)
    if _key[0] != db._db_path:
        k = db.kv_get("admin_key") or ""
        if len(k) < 20:
            k = secrets.token_urlsafe(24)
            db.kv_set("admin_key", k)
        _key = (db._db_path, k)
    return _key[1]


def admin_url() -> str:
    return f"http://127.0.0.1:{settings.port}/admin?key={admin_key()}"


def _has_key(request: Request) -> bool:
    return secrets.compare_digest(request.cookies.get(COOKIE, ""), admin_key())


def _check(request: Request) -> None:
    if not from_this_pc(request) or not _has_key(request):
        raise HTTPException(status_code=403, detail="Open the dashboard from the Popcorn & Play icon in the taskbar")
    if request.method != "GET" and request.headers.get("x-popcorn") != "1":
        raise HTTPException(status_code=403, detail="Missing header")


guard = [Depends(_check)]


@router.get("/admin", include_in_schema=False)
async def page(request: Request, key: str = "") -> Response:
    if not from_this_pc(request):
        raise HTTPException(status_code=404)
    if key:
        if not secrets.compare_digest(key, admin_key()):
            raise HTTPException(status_code=403, detail="This link is out of date. Use the tray icon again")
        r = RedirectResponse("/admin", status_code=303)
        r.set_cookie(COOKIE, admin_key(), httponly=True, samesite="strict", max_age=COOKIE_AGE)
        return r
    if not _has_key(request):
        return HTMLResponse("<p style='font:16px sans-serif;color:#fff8eb;background:#22130b;padding:40px'>"
                            "Open the dashboard from the Popcorn & Play icon in the taskbar "
                            "(double-click it, or right-click and choose Dashboard).</p>", status_code=403)  # fmt: skip
    return FileResponse(WEB / "dashboard.html", media_type="text/html", headers={"Cache-Control": "no-store"})


@router.get("/admin/static/{name}", include_in_schema=False)
async def static(name: str) -> FileResponse:
    allowed = {"Fredoka.woff2": "font/woff2", "icon.png": "image/png", "hero.jpg": "image/jpeg", "wood.jpg": "image/jpeg"}
    if name not in allowed:
        raise HTTPException(status_code=404)
    return FileResponse(WEB / name, media_type=allowed[name], headers={"Cache-Control": "max-age=3600"})


def _qr_svg(text: str) -> str:
    import qrcode
    import qrcode.image.svg

    img = qrcode.make(text, image_factory=qrcode.image.svg.SvgPathImage, box_size=10, border=2)
    buf = io.BytesIO()
    img.save(buf)
    return buf.getvalue().decode("utf-8")


def _devices() -> list[dict]:
    with db.connect() as con:
        rows = con.execute("SELECT rowid, name, created_at, last_seen, model, app FROM devices "
                           "ORDER BY last_seen DESC").fetchall()  # fmt: skip
        plays = {r["device"]: (r["n"], r["secs"]) for r in con.execute(
            "SELECT device, COUNT(*) AS n, COALESCE(SUM(watched), 0) AS secs FROM plays GROUP BY device")}  # fmt: skip
    return [{"id": r["rowid"], "name": r["name"], "created": r["created_at"], "seen": r["last_seen"],
             "model": pairing.MODELS.get(r["model"], "") if r["model"] is not None else "",
             "model_id": r["model"], "app": r["app"] or "",
             "plays": plays.get(r["rowid"], (0, 0))[0], "watched_s": int(plays.get(r["rowid"], (0, 0))[1])}
            for r in rows]  # fmt: skip


def _cache_bytes() -> int:
    total = 0
    root = settings.cache_dir
    if root.exists():
        for p in root.rglob("*"):
            if p.is_file():
                total += p.stat().st_size
    return total


@router.get("/admin/api/status", dependencies=guard)
async def status() -> dict:
    await account.ensure_profile()  # once: name, @handle and picture for sign-ins from older versions
    primary, others = lan_ips()
    addr = f"{primary}:{settings.port}" if primary else ""
    code = db.kv_get("pair_code", "") or ""
    expires = int(db.kv_get("pair_expires", "0") or 0)
    return {
        "version": __version__,
        "frozen": FROZEN,
        "address": addr,
        "other_addresses": others,
        "fbi_url": selfupdate.APP_CIA,
        "qr": _qr_svg(selfupdate.APP_CIA),
        "update": {**selfupdate.status, "auto": selfupdate.automatic(), "can": FROZEN},
        "tools": {"ytdlp": tools.ytdlp_version(), "ffmpeg": tools.ffmpeg_version(), "deno": tools.deno_version()},
        "install": installer.progress,
        "pair": {"code": code, "expires_in": max(0, expires - int(time.time()))} if code and expires > time.time() else None,
        "devices": _devices(),
        "accent": _accent(),
        "remote": remote.status(),
        "account": {**account.status(), "signed_in_playback": db.kv_get("signed_in_playback", "1") == "1"},
        "autostart": autostart.enabled(),
        "cache": {"bytes": _cache_bytes(), "cap_gb": round(settings.cache_cap_bytes / 1024**3, 1),
                  "thumbs": _dir_bytes(settings.thumbs_dir)},
        "data_dir": str(settings.data_dir),
        "pc": _pc_info(primary, others),
    }


@router.post("/admin/api/update", dependencies=guard)
async def update_app(request: Request) -> dict:
    """{"do": "check" | "install"} or {"auto": true | false}"""
    body = await request.json()
    if "auto" in body:
        db.kv_set("self_update", "1" if body["auto"] else "0")
    elif body.get("do") in ("check", "install"):
        install = body["do"] == "install"
        threading.Thread(target=selfupdate.run, args=(install,), daemon=True).start()
    return {"ok": True}


_STARTED = time.time()


def _dir_bytes(d: Path) -> int:
    return sum(p.stat().st_size for p in d.rglob("*") if p.is_file()) if d.exists() else 0


def _pc_info(primary: str | None, others: list[str]) -> dict:
    import platform
    import socket

    return {
        "name": socket.gethostname(),
        "os": f"{platform.system()} {platform.release()} (build {platform.version().split('.')[-1]})",
        "cpu": platform.processor() or platform.machine(),
        "address": primary or "",
        "other_addresses": others,
        "port": settings.port,
        "uptime_s": int(time.time() - _STARTED),
        "transcodes": len(transcode._sessions),
    }


def _accent() -> int | None:
    """The accent colour of the 3DS seen most recently, so the dashboard matches it."""
    import json

    with db.connect() as con:
        rows = con.execute("SELECT settings FROM devices WHERE settings IS NOT NULL ORDER BY last_seen DESC").fetchall()
    for r in rows:
        try:
            v = json.loads(r["settings"]).get("accent")
        except ValueError:
            continue
        if isinstance(v, int):
            return v
    return None


@router.get("/admin/api/account/avatar", dependencies=guard)
async def account_avatar() -> Response:
    from ..thumbsvc import ThumbMissing, avatar_image

    try:
        img = await avatar_image()
    except (ThumbMissing, Exception):  # noqa: BLE001
        raise HTTPException(status_code=404) from None
    buf = io.BytesIO()
    img.convert("RGB").save(buf, "JPEG", quality=90)
    return Response(buf.getvalue(), media_type="image/jpeg", headers={"Cache-Control": "max-age=3600"})


@router.post("/admin/api/pair", dependencies=guard)
async def pair() -> dict:
    return {"code": pairing.new_code(), "expires_in": pairing.PAIR_TTL}


@router.get("/admin/api/devices/{rowid}", dependencies=guard)
async def device_detail(rowid: int) -> dict:
    dev = next((d for d in _devices() if d["id"] == rowid), None)
    if dev is None:
        raise HTTPException(status_code=404, detail="That 3DS isn't paired any more")
    return {**dev, "stats": library.device_stats(rowid), "settings": devices.view(rowid)}


@router.get("/admin/api/devices/{rowid}/history", dependencies=guard)
async def device_history(rowid: int, offset: int = 0, limit: int = 24, q: str = "") -> dict:
    return library.device_history(rowid, max(0, offset), max(1, min(60, limit)), q[:100])


@router.post("/admin/api/devices/{rowid}/settings", dependencies=guard)
async def device_settings(rowid: int, body: dict = Body(...)) -> dict:
    try:
        devices.queue(rowid, body)
    except KeyError as e:
        raise HTTPException(status_code=404, detail="That 3DS isn't paired any more") from e
    return {"settings": devices.view(rowid)}


@router.post("/admin/api/devices/{rowid}/rename", dependencies=guard)
async def rename_device(rowid: int, body: dict = Body(...)) -> dict:
    name = str(body.get("name", "")).strip()[:64]
    if not name:
        raise HTTPException(status_code=422, detail="Give it a name")
    with db.connect() as con:
        con.execute("UPDATE devices SET name = ? WHERE rowid = ?", (name, rowid))
    return {"name": name}


@router.get("/admin/api/offline", dependencies=guard)
async def offline_list() -> dict:
    """Downloads for watching with no connection: every one, which 3DS has it, and each 3DS's card."""
    devs = {d["id"]: d["name"] for d in _devices()}
    items = [{**it, "saved_on": [{"id": d, "name": devs.get(d, "A 3DS no longer paired")} for d in it["saved_on"]]}
             for it in offline.items()]  # fmt: skip
    return {"items": items, "qualities": list(offline.QUALITIES), "kbps": offline.KBPS,
            "devices": [{"id": d, "name": n, "storage": offline.storage(d)} for d, n in devs.items()]}  # fmt: skip


@router.get("/admin/api/thumb/{video_id}", dependencies=guard)
async def admin_thumb(video_id: str) -> Response:
    """A video's picture for the dashboard, through this server (cached here, works with no extra lookups)."""
    from .. import thumbsvc

    if not thumbsvc.valid_id(video_id):
        raise HTTPException(status_code=404)
    try:
        data = await thumbsvc._source(video_id, 320, 180)
    except Exception as e:  # noqa: BLE001
        raise HTTPException(status_code=404) from e
    return Response(data, media_type="image/jpeg", headers={"Cache-Control": "max-age=86400"})


@router.post("/admin/api/offline", dependencies=guard)
async def offline_add(body: dict = Body(...)) -> dict:
    video_id = offline.parse_video(str(body.get("video", "")))
    quality = str(body.get("quality", "std"))
    if not video_id:
        raise HTTPException(status_code=422, detail="Paste a YouTube link or a video id")
    if quality not in offline.QUALITIES:
        raise HTTPException(status_code=422, detail="Pick a quality")
    return offline.request(video_id, quality, 0)


@router.post("/admin/api/offline/{video_id}/{quality}/remove", dependencies=guard)
async def offline_remove(video_id: str, quality: str) -> dict:
    offline.remove_everywhere(video_id, quality)
    return {"ok": True}


@router.post("/admin/api/devices/{rowid}/remove", dependencies=guard)
async def remove_device(rowid: int) -> dict:
    with db.connect() as con:
        con.execute("DELETE FROM devices WHERE rowid = ?", (rowid,))
    return {"ok": True}


@router.post("/admin/api/subscriptions/import", dependencies=guard)
async def import_subs(request: Request) -> dict:
    body = await request.body()
    if len(body) > 4 * 1024 * 1024:
        raise HTTPException(status_code=413, detail="That file is too big for a subscriptions list")
    text = body.decode("utf-8", "replace")
    added = library.import_takeout(text)
    if added == 0:
        raise HTTPException(status_code=422, detail="No channels found. Choose subscriptions.csv from Google Takeout")
    return {"added": added, "total": len(library.subscriptions())}


@router.post("/admin/api/subscriptions/{channel_id}/remove", dependencies=guard)
async def remove_sub(channel_id: str) -> dict:
    library.unsubscribe(channel_id)
    return {"ok": True}


@router.post("/admin/api/remote", dependencies=guard)
async def set_remote(body: dict = Body(...)) -> dict:
    try:
        return remote.configure(str(body.get("kind", "off")), body.get("cf_token"), body.get("cf_host"))
    except ValueError as e:
        raise HTTPException(status_code=422, detail=str(e)) from e


@router.post("/admin/api/remote/quick", dependencies=guard)
async def remote_quick() -> dict:
    """One click: Tailscale Funnel if Tailscale is set up on this PC, else a Cloudflare quick tunnel
    (getting cloudflared first if needed)."""
    return remote.quick()


@router.post("/admin/api/autostart", dependencies=guard)
async def set_autostart(body: dict = Body(...)) -> dict:
    return {"autostart": autostart.set_enabled(bool(body.get("on")))}


@router.post("/admin/api/cache", dependencies=guard)
async def set_cache(body: dict = Body(...)) -> dict:
    gb = float(body.get("cap_gb", 10))
    gb = max(1.0, min(500.0, gb))
    db.kv_set("cache_gb", str(gb))
    settings.cache_cap_bytes = int(gb * 1024**3)
    return {"cap_gb": gb}


@router.post("/admin/api/cache/clear", dependencies=guard)
async def clear_cache() -> dict:
    transcode.stop_all()
    freed = _cache_bytes()
    if settings.cache_dir.exists():
        shutil.rmtree(settings.cache_dir, ignore_errors=True)
    settings.cache_dir.mkdir(parents=True, exist_ok=True)
    return {"freed": freed}


@router.post("/admin/api/install/{name}", dependencies=guard)
async def install(name: str) -> dict:
    try:
        return installer.install(name)
    except ValueError as e:
        raise HTTPException(status_code=404) from e


@router.post("/admin/api/ytdlp/update", dependencies=guard)
async def ytdlp_update() -> dict:
    import asyncio

    msg = await asyncio.get_running_loop().run_in_executor(None, installer.update_ytdlp)
    return {"message": msg}


@router.post("/admin/api/open-data", dependencies=guard)
async def open_data() -> dict:
    if sys.platform == "win32":
        os.startfile(settings.data_dir)  # noqa: S606 - opens Explorer on our own folder
    return {"ok": True}


@router.post("/admin/api/account/signin", dependencies=guard)
async def account_signin() -> dict:
    try:
        return await account.start()
    except AccountError as e:
        raise HTTPException(status_code=502, detail=str(e)) from e


@router.post("/admin/api/account/playback", dependencies=guard)
async def account_playback(body: dict = Body(...)) -> dict:
    """Whether Play may look videos up as the account while YouTube bot-checks this PC."""
    db.kv_set("signed_in_playback", "1" if body.get("on") else "0")
    return {"signed_in_playback": bool(body.get("on"))}


@router.post("/admin/api/account/signout", dependencies=guard)
async def account_signout() -> dict:
    account.sign_out()
    return account.status()
