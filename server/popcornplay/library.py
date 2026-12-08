"""Your library, kept on the server: watch history with resume points, Watch
Later, and the channels you subscribe to. It needs no Google account, so it
always works; an account can be added on top later.
"""

from __future__ import annotations

import csv
import io
import re
import time

from . import db

PAGE = 20
_CHANNEL_RE = re.compile(r"^UC[\w-]{22}$")


def _remember(con, v: dict) -> None:
    con.execute(
        "INSERT INTO videos(id, title, channel, channel_id, duration, views, published, updated) "
        "VALUES(?,?,?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET title=excluded.title, channel=excluded.channel, "
        "channel_id=excluded.channel_id, duration=MAX(videos.duration, excluded.duration), "
        "views=MAX(videos.views, excluded.views), published=MAX(videos.published, excluded.published), "
        "updated=excluded.updated",
        (v["id"], v.get("title") or "", v.get("channel") or "", v.get("channel_id") or "",
         int(v.get("duration") or 0), int(v.get("views") or 0), int(v.get("published") or 0), int(time.time())),
    )  # fmt: skip


def _item(row) -> dict:
    d = {k: row[k] for k in ("id", "title", "channel", "channel_id", "duration", "views", "published")}
    if "position" in row.keys():
        d["position"] = int(row["position"] or 0)
    return d


# ---- history -------------------------------------------------------------------------------------


def record_play(details: dict, device: int = 0, quality: str = "", away: bool = False) -> int:
    """Note a play in the history (and in the device's own list); returns the play's id."""
    now = int(time.time())
    with db.connect() as con:
        _remember(con, details)
        con.execute(
            "INSERT INTO history(video_id, position, duration, watched_at) VALUES(?, 0, ?, ?) "
            "ON CONFLICT(video_id) DO UPDATE SET watched_at=excluded.watched_at, plays=history.plays+1, synced=0",
            (details["id"], details.get("duration") or 0, now),
        )
        cur = con.execute("INSERT INTO plays(device, video_id, started_at, quality, away) VALUES(?, ?, ?, ?, ?)",
                          (device, details["id"], now, quality, int(away)))  # fmt: skip
        return int(cur.lastrowid or 0)


def add_watched(play_id: int, seconds: float) -> None:
    if play_id and seconds > 0:
        with db.connect() as con:
            con.execute("UPDATE plays SET watched = watched + ? WHERE id = ?", (seconds, play_id))


def mark_synced(video_id: str) -> None:
    """The play reached the YouTube account's own history."""
    with db.connect() as con:
        con.execute("UPDATE history SET synced=1 WHERE video_id=?", (video_id,))


def recent_local(since: int, exclude: set[str]) -> list[dict]:
    """History entries the YouTube account doesn't show yet: plays it never got, and the
    last few minutes' plays (YouTube takes a moment to list them)."""
    with db.connect() as con:
        rows = con.execute(
            "SELECT v.*, h.position FROM history h JOIN videos v ON v.id=h.video_id "
            "WHERE h.watched_at >= ? AND (h.synced = 0 OR h.watched_at >= ?) ORDER BY h.watched_at DESC LIMIT 20",
            (since, int(time.time()) - 600),
        ).fetchall()
    return [_item(r) for r in rows if r["id"] not in exclude]


def device_stats(device: int) -> dict:
    """What one 3DS has watched, for its page on the dashboard."""
    with db.connect() as con:
        tot = con.execute("SELECT COUNT(*) AS n, COALESCE(SUM(watched), 0) AS secs, COUNT(DISTINCT video_id) AS uniq "
                          "FROM plays WHERE device = ?", (device,)).fetchone()  # fmt: skip
        week = con.execute("SELECT COALESCE(SUM(watched), 0) FROM plays WHERE device = ? AND started_at >= ?",
                           (device, int(time.time()) - 7 * 86400)).fetchone()[0]  # fmt: skip
        top = con.execute(
            "SELECT v.channel AS channel, SUM(p.watched) AS secs FROM plays p JOIN videos v ON v.id = p.video_id "
            "WHERE p.device = ? AND v.channel != '' GROUP BY v.channel ORDER BY secs DESC LIMIT 3",
            (device,),
        ).fetchall()
    return {
        "plays": tot["n"], "videos": tot["uniq"], "watched_s": int(tot["secs"]), "week_s": int(week),
        "recent": device_history(device, 0, 12)["items"],
        "top_channels": [{"channel": r["channel"], "watched_s": int(r["secs"])} for r in top],
    }  # fmt: skip


def device_history(device: int, offset: int = 0, limit: int = 24, query: str = "") -> dict:
    """One 3DS's plays, newest first, one entry per video (watching it again moves it up and counts it)."""
    where, args = "", [device]
    query = query.strip()
    if query:
        pat = "%" + query.replace("\\", "\\\\").replace("%", "\\%").replace("_", "\\_") + "%"
        where = "AND (v.title LIKE ? ESCAPE '\\' OR v.channel LIKE ? ESCAPE '\\')"
        args += [pat, pat]
    with db.connect() as con:
        rows = con.execute(
            "SELECT p.video_id, MAX(p.started_at) AS at, COUNT(*) AS times, COALESCE(SUM(p.watched), 0) AS watched, "
            "v.title, v.channel, v.duration FROM plays p LEFT JOIN videos v ON v.id = p.video_id "
            f"WHERE p.device = ? {where} GROUP BY p.video_id ORDER BY at DESC, MAX(p.rowid) DESC LIMIT ? OFFSET ?",
            (*args, limit + 1, offset),
        ).fetchall()
    items = [{"id": r["video_id"], "title": r["title"] or r["video_id"], "channel": r["channel"] or "",
              "duration": int(r["duration"] or 0), "at": r["at"], "watched_s": int(r["watched"]), "times": r["times"]}
             for r in rows[:limit]]  # fmt: skip
    return {"items": items, "more": len(rows) > limit, "offset": offset}


def save_position(video_id: str, position: float, duration: float) -> None:
    with db.connect() as con:
        con.execute(
            "UPDATE history SET position=?, duration=MAX(duration, ?), watched_at=? WHERE video_id=?",
            (max(0.0, position), duration, int(time.time()), video_id),
        )


def position(video_id: str) -> float:
    with db.connect() as con:
        row = con.execute("SELECT position FROM history WHERE video_id=?", (video_id,)).fetchone()
    return float(row["position"]) if row else 0.0


def history(page: int) -> tuple[list[dict], bool]:
    with db.connect() as con:
        rows = con.execute(
            "SELECT v.*, h.position FROM history h JOIN videos v ON v.id=h.video_id "
            "ORDER BY h.watched_at DESC LIMIT ? OFFSET ?",
            (PAGE + 1, page * PAGE),
        ).fetchall()
    return [_item(r) for r in rows[:PAGE]], len(rows) > PAGE


def forget(video_id: str | None = None) -> None:
    with db.connect() as con:
        if video_id:
            con.execute("DELETE FROM history WHERE video_id=?", (video_id,))
        else:
            con.execute("DELETE FROM history")


# ---- Watch Later ---------------------------------------------------------------------------------


def is_saved(video_id: str) -> bool:
    with db.connect() as con:
        return con.execute("SELECT 1 FROM later WHERE video_id=?", (video_id,)).fetchone() is not None


def save(details: dict) -> None:
    with db.connect() as con:
        _remember(con, details)
        con.execute("INSERT OR IGNORE INTO later(video_id, added_at) VALUES(?, ?)", (details["id"], int(time.time())))


def unsave(video_id: str) -> None:
    with db.connect() as con:
        con.execute("DELETE FROM later WHERE video_id=?", (video_id,))


def saved(page: int) -> tuple[list[dict], bool]:
    with db.connect() as con:
        rows = con.execute(
            "SELECT v.*, h.position FROM later l JOIN videos v ON v.id=l.video_id "
            "LEFT JOIN history h ON h.video_id=l.video_id ORDER BY l.added_at DESC LIMIT ? OFFSET ?",
            (PAGE + 1, page * PAGE),
        ).fetchall()
    return [_item(r) for r in rows[:PAGE]], len(rows) > PAGE


# ---- subscriptions -------------------------------------------------------------------------------


def subscriptions() -> list[dict]:
    with db.connect() as con:
        rows = con.execute("SELECT channel_id, name FROM subscriptions ORDER BY name COLLATE NOCASE").fetchall()
    return [{"channel_id": r["channel_id"], "name": r["name"]} for r in rows]


def channel_ids() -> list[str]:
    return [s["channel_id"] for s in subscriptions()]


def is_subscribed(channel_id: str) -> bool:
    if not channel_id:
        return False
    with db.connect() as con:
        return con.execute("SELECT 1 FROM subscriptions WHERE channel_id=?", (channel_id,)).fetchone() is not None


def subscribe(channel_id: str, name: str) -> bool:
    if not _CHANNEL_RE.match(channel_id):
        return False
    with db.connect() as con:
        con.execute(
            "INSERT INTO subscriptions(channel_id, name, added_at) VALUES(?, ?, ?) "
            "ON CONFLICT(channel_id) DO UPDATE SET name=excluded.name",
            (channel_id, name.strip()[:100] or channel_id, int(time.time())),
        )
    return True


def unsubscribe(channel_id: str) -> None:
    with db.connect() as con:
        con.execute("DELETE FROM subscriptions WHERE channel_id=?", (channel_id,))


def import_takeout(text: str) -> int:
    """Google Takeout's subscriptions.csv: "Channel Id,Channel Url,Channel Title"."""
    added = 0
    for row in csv.reader(io.StringIO(text.lstrip("﻿"))):
        if len(row) >= 3 and _CHANNEL_RE.match(row[0].strip()):
            added += subscribe(row[0].strip(), row[2])
    return added
