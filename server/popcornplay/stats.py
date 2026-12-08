"""What has been watched, in numbers: for the 3DS's stats and achievements (client/source/core/awards.c).

Everything comes from `plays`: one row each time a video is played, with the seconds really watched (pauses
and skips don't count). Days and hours are this PC's.
"""

from __future__ import annotations

import time
from datetime import date, datetime, timedelta

from fastapi import Request

from . import db

COUNTS = 30  # seconds watched before a video counts as watched
DONE = 0.80  # this much of it, or all but a quarter of a minute: watched to the end


def away(request: Request) -> bool:
    """Did this request come from outside the home network? (Through Cloudflare or Tailscale.)"""
    host = request.client.host if request.client else ""
    if request.headers.get("cf-ray") or request.headers.get("cf-connecting-ip"):
        return True
    a = host.split(".")
    return len(a) == 4 and a[0] == "100" and a[1].isdigit() and 64 <= int(a[1]) <= 127


def _runs(days: list[date], today: date) -> tuple[int, int]:
    """The longest run of days in a row, and the one going on now (today needn't have happened yet)."""
    best = run = 0
    last: date | None = None
    for d in days:
        run = run + 1 if last and d - last == timedelta(days=1) else 1
        best, last = max(best, run), d
    return best, run if last and today - last <= timedelta(days=1) else 0


def summary(now: float | None = None) -> dict:
    now = time.time() if now is None else now
    today = datetime.fromtimestamp(now).date()
    with db.connect() as con:
        rows = con.execute(
            "SELECT p.video_id AS id, p.started_at AS at, p.watched AS secs, p.quality AS quality, p.away AS away, "
            "COALESCE(v.title, '') AS title, COALESCE(v.channel, '') AS channel, COALESCE(v.duration, 0) AS duration "
            "FROM plays p LEFT JOIN videos v ON v.id = p.video_id WHERE p.watched > 0 ORDER BY p.started_at, p.id"
        ).fetchall()
    total = audio = away_s = week = 0.0
    finished = night = early = longest = 0
    videos: dict[str, dict] = {}
    creators: dict[str, dict] = {}
    by_day: dict[date, float] = {}
    for r in rows:
        secs, at = float(r["secs"]), datetime.fromtimestamp(r["at"])
        total += secs
        by_day[at.date()] = by_day.get(at.date(), 0.0) + secs
        if r["quality"] == "audio":
            audio += secs
        if r["away"]:
            away_s += secs
        if at.date() > today - timedelta(days=7):
            week += secs
        v = videos.setdefault(r["id"], {"id": r["id"], "title": r["title"], "channel": r["channel"], "seconds": 0.0, "times": 0})
        v["seconds"] += secs
        done = r["duration"] > 0 and (secs >= DONE * r["duration"] or (r["duration"] > 60 and secs >= r["duration"] - 15))
        if done:
            finished += 1
            longest = max(longest, int(r["duration"]))
        if done or secs >= 300:
            v["times"] += 1
        if secs >= 120:
            night += at.hour < 4
            early += 4 <= at.hour < 7
    for v in videos.values():
        if v["channel"] and v["seconds"] >= COUNTS:
            c = creators.setdefault(v["channel"], {"name": v["channel"], "seconds": 0.0, "videos": 0})
            c["seconds"] += v["seconds"]
            c["videos"] += 1
    seen = [v for v in videos.values() if v["seconds"] >= COUNTS]
    days = sorted(d for d, s in by_day.items() if s >= COUNTS)
    best_run, run = _runs(days, today)
    top = max(seen, key=lambda v: v["seconds"], default=None)
    fan = max(creators.values(), key=lambda c: c["seconds"], default=None)
    return {
        "seconds": int(total), "week_s": int(week), "today_s": int(by_day.get(today, 0)),
        "videos": len(seen), "finished": finished, "days": len(days), "run": run, "best_run": best_run,
        "best_day_s": int(max(by_day.values(), default=0)), "longest_s": longest,
        "creators": len(creators), "fan": max((c["videos"] for c in creators.values()), default=0),
        "again": max((v["times"] for v in videos.values()), default=0),
        "night": night, "early": early, "audio_s": int(audio), "away_s": int(away_s),
        "since": int(rows[0]["at"]) if rows else 0,
        "last7": [int(by_day.get(today - timedelta(days=6 - i), 0)) for i in range(7)],  # today is the last
        "weekday": today.weekday(),  # Monday is 0
        "top_video": {"id": top["id"], "title": top["title"], "channel": top["channel"], "seconds": int(top["seconds"])} if top else None,
        "top_creator": {"name": fan["name"], "seconds": int(fan["seconds"]), "videos": fan["videos"]} if fan else None,
    }  # fmt: skip
