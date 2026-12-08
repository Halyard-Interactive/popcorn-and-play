"""A server with made-up videos, for trying the 3DS app without YouTube and for the README's screenshots.

    python tools/demo_server.py <data folder> [--port 8797] [--token demo] [--sound file] [--video file.mp4]

It is the real server with its YouTube side swapped for a handful of invented videos and drawn pictures. A 3DS
(or an emulator) whose config.json has the token is paired already. Nothing is fetched from the internet. Without
--sound the videos have a soft chord made by ffmpeg.
"""

from __future__ import annotations

import argparse
import io
import math
import os
import random
import subprocess
import sys
import time
from pathlib import Path

ap = argparse.ArgumentParser()
ap.add_argument("data", type=Path)
ap.add_argument("--port", type=int, default=8797)
ap.add_argument("--token", default="demo")
ap.add_argument("--sound", type=Path)
ap.add_argument("--video", type=Path)
ap.add_argument("--signed-out", action="store_true", help="no account: the feed asks to sign in")
args = ap.parse_args()

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "server"))
os.environ["POPCORN_DATA"] = str(args.data)
os.environ["POPCORN_PORT"] = str(args.port)
os.environ["POPCORN_HOST"] = "127.0.0.1"

import numpy as np  # noqa: E402
import uvicorn  # noqa: E402
from fastapi import Request  # noqa: E402
from fastapi.responses import Response  # noqa: E402
from PIL import Image, ImageDraw, ImageFilter  # noqa: E402

from popcornplay import account, db, library, sponsor, thumbsvc, tools, ytinfo  # noqa: E402
from popcornplay.config import settings  # noqa: E402

DAY = 86400
NOW = int(time.time())
# id, title, channel, seconds, views, days ago, watched (seconds)
VIDEOS = [
    ("dEmOaUdIo01", "A slow train through the mountains", "Window Seat", 1395, 48_210, 0.2, 0),
    ("dEmOaUdIo03", "Building a tiny city out of cardboard", "Small Makes", 932, 86_400, 0.9, 0),
    ("dEmOaUdIo06", "Northern lights over a frozen lake", "Slow Earth", 3604, 3_400_000, 1.6, 1480),
    ("dEmOaUdIo05", "Ten minutes of soft piano", "Quiet Rooms", 612, 23_900, 3, 0),
    ("dEmOaUdIo04", "Ocean waves at golden hour", "Slow Earth", 7215, 512_000, 5, 0),
    ("dEmOaUdIo02", "Late night lo-fi: rain on the window", "Quiet Rooms", 5400, 1_204_000, 9, 2210),
]
CHAPTERS = [(0, "Leaving the station"), (148, "Along the river"), (402, "The long tunnel"), (655, "Snow on the pass"), (1010, "Down into the valley")]
DESCRIPTION = ("The morning train from the coast up to the pass, filmed from the last carriage. No talking, no music: the rails, "
               "the bends and a lot of weather.\n\nFilmed in one go on a clear day in October. The tunnel at 6:42 is four kilometres long, "
               "so the picture stays dark for a while.")

args.data.mkdir(parents=True, exist_ok=True)
sound = args.sound or args.data / "sound.webm"
if not sound.exists():
    tones = "+".join(f"0.06*sin(2*PI*{f}*t)" for f in (196, 246.9, 293.7, 392))
    subprocess.run([tools.find("ffmpeg") or "ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", f"aevalsrc='{tones}':s=48000:d=120",
                    "-c:a", "libopus", "-b:a", "64k", str(sound)], check=True)  # fmt: skip
SOUND = sound.read_bytes()
VIDEO = args.video.read_bytes() if args.video else b""


def item(v: tuple) -> dict:
    vid, title, channel, secs, views, days, at = v
    return {"id": vid, "title": title, "channel": channel, "channel_id": "UC" + channel.replace(" ", "").ljust(22, "x")[:22],
            "duration": secs, "views": views, "published": NOW - int(days * DAY), "position": at}  # fmt: skip


BY_ID = {v[0]: item(v) for v in VIDEOS}
settings.ensure_dirs()
db.init(settings.db_path)
db.kv_set("admin_key", "demo-dashboard-key-0123456789")
with db.connect() as con:
    con.execute("DELETE FROM devices")
    con.execute("INSERT INTO devices(token, name, created_at, last_seen) VALUES(?, 'Living room 3DS', ?, ?)", (args.token, NOW - 30 * DAY, NOW))
    device = con.execute("SELECT rowid FROM devices").fetchone()[0]
for v in reversed(VIDEOS):
    d = BY_ID[v[0]]
    if v[6]:
        library.record_play(d, device)
        library.save_position(v[0], v[6], v[3])
for vid in ("dEmOaUdIo04", "dEmOaUdIo05"):
    library.save(BY_ID[vid])


# Some watching over the last days, for the stats and the first achievements.
with db.connect() as con:
    con.execute("DELETE FROM plays")
    now, r = int(time.time()), random.Random(4)
    for day, count in ((5, 2), (4, 4), (3, 1), (2, 5), (1, 3), (0, 3)):
        for k in range(count):
            v = r.choice(VIDEOS[:6] if k else VIDEOS[:2])
            con.execute("INSERT INTO plays(device, video_id, started_at, watched, quality, away) VALUES(1, ?, ?, ?, 'std', ?)",
                        (v[0], now - day * 86400 - k * 2400 - 600, r.uniform(0.5, 1.0) * item(v)["duration"], int(day < 3)))  # fmt: skip


def info_for(video_id: str) -> dict:
    d = BY_ID.get(video_id) or BY_ID["dEmOaUdIo01"]
    url = f"http://127.0.0.1:{args.port}/demo-src/"
    return {
        "id": video_id, "title": d["title"], "channel": d["channel"], "channel_id": d["channel_id"], "duration": d["duration"],
        "view_count": d["views"], "timestamp": d["published"], "channel_follower_count": 12_400, "like_count": 2_310,
        "description": DESCRIPTION, "chapters": [{"start_time": t, "title": n} for t, n in CHAPTERS] if video_id == "dEmOaUdIo01" else [],
        "formats": [
            {"format_id": "251", "url": url + "sound.webm", "ext": "webm", "acodec": "opus", "vcodec": "none", "abr": 128,
             "filesize": len(SOUND), "protocol": "http"},
            {"format_id": "134", "url": url + "video.mp4", "ext": "mp4", "acodec": "none", "vcodec": "avc1.4d401e", "height": 360,
             "width": 640, "fps": 30, "filesize": len(VIDEO) or None, "protocol": "http"},
        ],
    }  # fmt: skip


async def fake_info(video_id: str, *a, **k) -> dict:
    return info_for(video_id)


async def fake_search(query: str, page: int):
    return [{k: v for k, v in item(x).items() if k != "position"} for x in VIDEOS], False


async def fake_segments(*a, **k) -> list:
    return [[92.0, 141.0, "sponsor"]]


async def fake_signin(*a, **k) -> dict:
    """A code to look at; nobody can enter it anywhere."""
    acct = account.account
    acct.state, acct.user_code, acct.verify_url, acct.expires_at, acct.error = "waiting", "DEMO-CODE", "https://www.google.com/device", time.time() + 1800, ""
    return acct.status()


ytinfo.info = fake_info
ytinfo.search = fake_search
ytinfo.cached = lambda video_id, *a, **k: info_for(video_id)
ytinfo.warm = lambda video_id, *a, **k: None
sponsor.segments = fake_segments
account.account.start = fake_signin


def _grad(w, h, top, bottom):
    t = np.linspace(0, 1, h)[:, None, None]
    a = np.array(top, float)[None, None, :]
    b = np.array(bottom, float)[None, None, :]
    return np.repeat(a * (1 - t) + b * t, w, axis=1)


def _glow(img, cx, cy, r, color, strength):
    h, w, _ = img.shape
    y, x = np.mgrid[0:h, 0:w]
    d = np.exp(-(((x - cx) / r) ** 2 + ((y - cy) / r) ** 2))
    img += d[:, :, None] * np.array(color, float)[None, None, :] * strength
    return img


def _ridge(w, base, amp, seed, rough):
    rnd = random.Random(seed)
    pts = []
    ph = [rnd.uniform(0, 6.28) for _ in range(4)]
    for x in range(0, w + 1, 8):
        y = base
        for k, f in enumerate((1.3, 2.9, 6.1, 13.0)):
            y -= amp * (0.55 ** k) * math.sin(x / w * f * math.pi + ph[k]) * (1 if k < 2 else rough)
        pts.append((x, y))
    return pts


def art(video_id: str, w: int = 1280, h: int = 720) -> bytes:
    """Calm illustrations for the made-up videos (drawn here, no outside pictures)."""
    rnd = random.Random(video_id)
    kind = int(video_id[-2:]) % 6
    if kind == 1:  # mountains at sunrise, a train
        img = _grad(w, h, (255, 186, 140), (120, 160, 220))
        img = _glow(img, w * 0.68, h * 0.42, w * 0.18, (255, 230, 170), 0.9)
        im = Image.fromarray(np.clip(img, 0, 255).astype("uint8"))
        d = ImageDraw.Draw(im)
        for i, (base, amp, col) in enumerate([(h * 0.62, h * 0.16, (150, 120, 160)), (h * 0.72, h * 0.12, (96, 82, 128)),
                                              (h * 0.84, h * 0.08, (58, 52, 88))]):
            pts = _ridge(w, base, amp, video_id + str(i), 0.6)
            d.polygon([(0, h)] + pts + [(w, h)], fill=col)
        d.rectangle([0, h * 0.86, w, h * 0.875], fill=(40, 34, 60))
        for k in range(6):  # carriages
            x0 = w * 0.2 + k * w * 0.075
            d.rounded_rectangle([x0, h * 0.815, x0 + w * 0.068, h * 0.862], radius=8, fill=(232, 96, 72) if k else (250, 200, 90))
            for j in range(3):
                d.rectangle([x0 + 10 + j * 26, h * 0.826, x0 + 26 + j * 26, h * 0.842], fill=(255, 236, 190))
    elif kind == 2:  # rain on a night window
        img = _grad(w, h, (24, 30, 70), (70, 60, 110))
        img = _glow(img, w * 0.72, h * 0.62, w * 0.2, (255, 170, 90), 0.85)
        im = Image.fromarray(np.clip(img, 0, 255).astype("uint8"))
        d = ImageDraw.Draw(im)
        d.rectangle([w * 0.08, h * 0.1, w * 0.92, h * 0.9], outline=(14, 16, 30), width=int(w * 0.02))
        d.line([w * 0.5, h * 0.1, w * 0.5, h * 0.9], fill=(14, 16, 30), width=int(w * 0.014))
        for _ in range(240):
            x, y, s = rnd.uniform(0, w), rnd.uniform(0, h), rnd.uniform(3, 8)
            d.ellipse([x, y, x + s * 0.7, y + s], fill=(170, 190, 230))
    elif kind == 3:  # a cardboard city at dusk
        img = _grad(w, h, (255, 150, 120), (110, 90, 160))
        img = _glow(img, w * 0.3, h * 0.55, w * 0.22, (255, 210, 150), 0.7)
        im = Image.fromarray(np.clip(img, 0, 255).astype("uint8"))
        d = ImageDraw.Draw(im)
        x = 0
        while x < w:
            bw, bh = rnd.uniform(w * 0.06, w * 0.12), rnd.uniform(h * 0.25, h * 0.6)
            col = (int(rnd.uniform(150, 190)), int(rnd.uniform(110, 140)), int(rnd.uniform(70, 95)))
            d.rectangle([x, h - bh, x + bw, h], fill=col)
            for wy in np.arange(h - bh + 18, h - 20, 34):
                for wx in np.arange(x + 12, x + bw - 18, 28):
                    if rnd.random() < 0.6:
                        d.rectangle([wx, wy, wx + 14, wy + 18], fill=(255, 226, 150))
            x += bw + rnd.uniform(4, 16)
    elif kind == 4:  # the sea at golden hour
        img = _grad(w, h, (255, 196, 120), (255, 120, 110))
        img = _glow(img, w * 0.5, h * 0.52, w * 0.12, (255, 245, 210), 1.0)
        im = Image.fromarray(np.clip(img, 0, 255).astype("uint8"))
        d = ImageDraw.Draw(im)
        sea = _grad(w, int(h * 0.42), (70, 120, 170), (24, 50, 100))
        im.paste(Image.fromarray(np.clip(sea, 0, 255).astype("uint8")), (0, int(h * 0.58)))
        for i in range(90):  # the sun's path: short glints, wider and fainter towards the shore
            t = rnd.random()
            y = h * 0.6 + t * t * h * 0.38
            half = 30 + t * w * 0.16
            x = w * 0.5 + rnd.uniform(-half, half)
            ln = rnd.uniform(20, 60) * (0.5 + t)
            g = int(200 + 55 * (1 - t))
            d.line([x - ln / 2, y, x + ln / 2, y], fill=(255, g, int(150 + 40 * (1 - t))), width=2)
        for i in range(30):
            y = h * 0.62 + rnd.uniform(0, h * 0.36)
            x = rnd.uniform(0, w)
            d.arc([x, y, x + 60, y + 14], 200, 340, fill=(150, 190, 230), width=3)
    elif kind == 5:  # piano keys in warm light
        img = _grad(w, h, (60, 40, 40), (24, 18, 22))
        img = _glow(img, w * 0.3, h * 0.2, w * 0.3, (255, 190, 120), 0.8)
        im = Image.fromarray(np.clip(img, 0, 255).astype("uint8"))
        d = ImageDraw.Draw(im)
        y0, y1 = h * 0.45, h * 0.95
        kw = w / 14
        for k in range(15):
            d.rounded_rectangle([k * kw + 3, y0, (k + 1) * kw - 3, y1], radius=10, fill=(242, 236, 226))
        for k in range(14):
            if k % 7 in (2, 6):
                continue
            x = (k + 1) * kw
            d.rounded_rectangle([x - kw * 0.3, y0, x + kw * 0.3, y0 + (y1 - y0) * 0.6], radius=6, fill=(30, 26, 28))
    else:  # northern lights over a lake
        img = _grad(w, h, (8, 16, 40), (20, 40, 70))
        for i in range(5):
            img = _glow(img, w * (0.15 + i * 0.18), h * (0.25 + 0.05 * (i % 2)), w * 0.13, (60, 255, 170), 0.35)
        img = _glow(img, w * 0.7, h * 0.2, w * 0.12, (160, 90, 255), 0.25)
        im = Image.fromarray(np.clip(img, 0, 255).astype("uint8"))
        d = ImageDraw.Draw(im)
        for _ in range(120):
            x, y = rnd.uniform(0, w), rnd.uniform(0, h * 0.5)
            d.ellipse([x, y, x + 2.4, y + 2.4], fill=(230, 240, 255))
        pts = _ridge(w, h * 0.66, h * 0.08, video_id, 0.8)
        d.polygon([(0, h)] + pts + [(w, h)], fill=(10, 18, 30))
        lake = _grad(w, int(h * 0.26), (30, 90, 90), (10, 22, 36))
        for i in range(3):
            lake = _glow(lake, w * (0.3 + i * 0.2), 10, w * 0.1, (60, 200, 150), 0.25)
        im.paste(Image.fromarray(np.clip(lake, 0, 255).astype("uint8")), (0, int(h * 0.74)))
    im = im.filter(ImageFilter.GaussianBlur(1.0))
    out = io.BytesIO()
    im.convert("RGB").save(out, "JPEG", quality=90)
    return out.getvalue()


PICTURES = {vid: art(vid) for vid in BY_ID}


async def fake_source(video_id: str, w: int, h: int) -> bytes:
    return PICTURES.get(video_id) or PICTURES["dEmOaUdIo01"]


thumbsvc._source = fake_source

from popcornplay.app import create_app  # noqa: E402

app = create_app()


def ranged(request: Request, blob: bytes, mime: str) -> Response:
    rng = request.headers.get("range", "")
    if rng.startswith("bytes="):
        a, _, b = rng[6:].partition("-")
        first, last = int(a or 0), min(int(b) if b else len(blob) - 1, len(blob) - 1)
        return Response(blob[first : last + 1], status_code=206, media_type=mime,
                        headers={"Content-Range": f"bytes {first}-{last}/{len(blob)}", "Accept-Ranges": "bytes"})  # fmt: skip
    return Response(blob, media_type=mime)


async def demo_video(request: Request) -> Response:
    return ranged(request, VIDEO, "video/mp4")


async def demo_sound(request: Request) -> Response:
    return ranged(request, SOUND, "audio/webm")


async def demo_feed(page: int = 0) -> dict:
    items = [] if page else [item(v) for v in VIDEOS]
    thumbsvc.prewarm([i["id"] for i in items])
    return {"items": items, "next": None, "demo": False, "setup": False}


async def demo_next(video_id: str) -> dict:
    return {"items": [item(v) for v in VIDEOS if v[0] != video_id], "next": None}


app.add_api_route("/demo-src/video.mp4", demo_video)
app.add_api_route("/demo-src/sound.webm", demo_sound)
app.add_api_route("/video/{video_id}/next", demo_next)
if not args.signed_out:
    app.add_api_route("/feed/subscriptions", demo_feed)
app.router.routes.sort(key=lambda r: not getattr(getattr(r, "endpoint", None), "__name__", "").startswith("demo_"))  # ours first

print(f"demo server on 127.0.0.1:{args.port}", flush=True)
uvicorn.run(app, host="127.0.0.1", port=args.port, log_level="warning")
