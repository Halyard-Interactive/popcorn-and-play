"""SQLite storage. One connection per call; SQLite handles the locking.

Schema changes are appended to MIGRATIONS and applied in order on startup.
"""

from __future__ import annotations

import sqlite3
import threading
from contextlib import contextmanager
from pathlib import Path
from typing import Iterator

MIGRATIONS: list[str] = [
    # 1: devices and key/value settings
    """
    CREATE TABLE kv (key TEXT PRIMARY KEY, value TEXT NOT NULL);
    CREATE TABLE devices (
        token TEXT PRIMARY KEY,
        name TEXT NOT NULL,
        created_at INTEGER NOT NULL,
        last_seen INTEGER
    );
    """,
    # 2: the library: what was watched (and where it stopped), saved, subscribed
    """
    CREATE TABLE videos (
        id TEXT PRIMARY KEY, title TEXT NOT NULL, channel TEXT NOT NULL, channel_id TEXT NOT NULL,
        duration INTEGER NOT NULL DEFAULT 0, views INTEGER NOT NULL DEFAULT 0,
        published INTEGER NOT NULL DEFAULT 0, updated INTEGER NOT NULL
    );
    CREATE TABLE history (
        video_id TEXT PRIMARY KEY, position REAL NOT NULL DEFAULT 0, duration REAL NOT NULL DEFAULT 0,
        watched_at INTEGER NOT NULL, plays INTEGER NOT NULL DEFAULT 1
    );
    CREATE INDEX history_time ON history(watched_at);
    CREATE TABLE later (video_id TEXT PRIMARY KEY, added_at INTEGER NOT NULL);
    CREATE TABLE subscriptions (channel_id TEXT PRIMARY KEY, name TEXT NOT NULL, added_at INTEGER NOT NULL);
    """,
    # 3: which console each paired device is, for the dashboard
    """
    ALTER TABLE devices ADD COLUMN model INTEGER;
    ALTER TABLE devices ADD COLUMN app TEXT;
    """,
    # 4: what each 3DS played (for its page on the dashboard), its settings (so the dashboard can
    #    change them), and whether a play reached the YouTube account's history
    """
    CREATE TABLE plays (
        id INTEGER PRIMARY KEY AUTOINCREMENT, device INTEGER NOT NULL, video_id TEXT NOT NULL,
        started_at INTEGER NOT NULL, watched REAL NOT NULL DEFAULT 0
    );
    CREATE INDEX plays_device ON plays(device, started_at);
    ALTER TABLE devices ADD COLUMN settings TEXT;
    ALTER TABLE devices ADD COLUMN pending TEXT;
    ALTER TABLE history ADD COLUMN synced INTEGER NOT NULL DEFAULT 0;
    """,
    # 5: downloads for watching with no connection (see offline.py)
    """
    CREATE TABLE offline (
        video_id TEXT NOT NULL, quality TEXT NOT NULL,
        title TEXT NOT NULL DEFAULT '', channel TEXT NOT NULL DEFAULT '', duration REAL NOT NULL DEFAULT 0,
        state TEXT NOT NULL, progress REAL NOT NULL DEFAULT 0, size INTEGER NOT NULL DEFAULT 0,
        error TEXT NOT NULL DEFAULT '', requested_by INTEGER NOT NULL DEFAULT 0,
        saved_on TEXT NOT NULL DEFAULT '', remove INTEGER NOT NULL DEFAULT 0,
        created_at INTEGER NOT NULL, updated_at INTEGER NOT NULL,
        PRIMARY KEY (video_id, quality)
    );
    """,
    # 6: for the stats: how each play was watched (sound only?), and whether from outside the home
    """
    ALTER TABLE plays ADD COLUMN quality TEXT NOT NULL DEFAULT '';
    ALTER TABLE plays ADD COLUMN away INTEGER NOT NULL DEFAULT 0;
    """,
]

_lock = threading.Lock()
_db_path: Path | None = None


def _take_over_old(path: Path) -> None:
    """The database from before the app was renamed holds the pairing, sign-in and history. Its
    write-ahead files move first, so the main file never appears under the new name without them."""
    old = path.with_name("ctrtube.db")
    if path.exists() or not old.exists():
        return
    for tail in ("-wal", "-shm", ""):
        part = old.with_name(old.name + tail)
        if part.exists():
            part.replace(path.with_name(path.name + tail))


def init(path: Path) -> None:
    """Open (or create) the database and apply pending migrations."""
    global _db_path
    path.parent.mkdir(parents=True, exist_ok=True)
    _take_over_old(path)
    _db_path = path
    with _lock, connect() as con:
        con.execute("PRAGMA journal_mode=WAL")
        version = con.execute("PRAGMA user_version").fetchone()[0]
        for i, sql in enumerate(MIGRATIONS[version:], start=version + 1):
            con.executescript(sql)
            con.execute(f"PRAGMA user_version = {i}")


@contextmanager
def connect() -> Iterator[sqlite3.Connection]:
    if _db_path is None:
        raise RuntimeError("db.init() was not called")
    con = sqlite3.connect(_db_path, timeout=10)
    con.row_factory = sqlite3.Row
    try:
        yield con
        con.commit()
    finally:
        con.close()


def kv_get(key: str, default: str | None = None) -> str | None:
    with connect() as con:
        row = con.execute("SELECT value FROM kv WHERE key = ?", (key,)).fetchone()
    return row["value"] if row else default


def kv_set(key: str, value: str) -> None:
    with connect() as con:
        con.execute(
            "INSERT INTO kv(key, value) VALUES(?, ?) "
            "ON CONFLICT(key) DO UPDATE SET value = excluded.value",
            (key, value),
        )
