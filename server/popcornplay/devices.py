"""Each paired 3DS's settings, so the dashboard can show and change them.

The 3DS reports its settings after it starts and whenever they change. A change
made on the dashboard waits in `pending` until the 3DS next asks (it does when
it starts and every couple of minutes on its home screen), then it applies it
and reports back.
"""

from __future__ import annotations

import json

from . import db

# name -> ("int", lo, hi) | ("bool",) | ("str", max_len). Names match the 3DS's config.json.
SCHEMA: dict[str, tuple] = {
    "quality": ("int", 0, 6),  # 0 auto, 1 low, 2 standard, 3 high, 4 ultra, 5 audio only, 6 ultra+ (from 1080p)
    "audio_lang": ("str", 12),  # "" = the console's language, "orig" = the video's own
    "accent": ("int", 0, 31),
    "theme": ("int", 0, 31),
    "sound_on": ("bool",),
    "sound_volume": ("int", 0, 100),
    "hide_shorts": ("bool",),
    "auto_update": ("bool",),
    "battery_saver": ("bool",),
    "reduce_motion": ("bool",),
    "skip_short": ("int", 5, 30),  # ZL / ZR, seconds
    "skip_long": ("int", 10, 120),  # L / R, seconds
    "skip_sponsors": ("bool",),
    "sb_mode": ("int", 0, 3),  # SponsorBlock: 0 off, 1 skip, 2 ask (START skips), 3 only mark the seek bar
    "sb_cats": ("int", 0, 255),  # categories, a bit each in sponsor.CATEGORIES order
    "autoplay": ("bool",),
    "dim_secs": ("int", 0, 600),
    "playback_plus": ("bool",),  # loads further ahead, keeps the last seconds, starts sooner
    "ambient": ("bool",),  # Ambient mode: the video's colours glow around it
    "start_lists": ("bool",),  # opens on the lists and their tabs, not the title's buttons
    "show_stats": ("bool",),
    "console_lang": ("str", 8),  # reported by the 3DS (its system language); changing it does nothing
}


def clean(values: dict) -> dict:
    """Only known settings, with values of the right type and range."""
    out = {}
    for k, v in (values or {}).items():
        spec = SCHEMA.get(k)
        if not spec:
            continue
        kind = spec[0]
        if kind == "bool" and isinstance(v, bool):
            out[k] = v
        elif kind == "int" and isinstance(v, (int, float)) and not isinstance(v, bool):
            out[k] = max(spec[1], min(spec[2], int(v)))
        elif kind == "str" and isinstance(v, str):
            s = "".join(c for c in v if c.isalnum() or c == "-")[: spec[1]]
            out[k] = s.lower()
    return out


def _load(text: str | None) -> dict:
    try:
        v = json.loads(text or "{}")
        return v if isinstance(v, dict) else {}
    except ValueError:
        return {}


def report(device: int, values: dict) -> None:
    """The 3DS says what its settings are now."""
    with db.connect() as con:
        con.execute("UPDATE devices SET settings = ? WHERE rowid = ?", (json.dumps(clean(values)), device))


def take_pending(device: int) -> dict | None:
    """Changes waiting for this 3DS; handed over once."""
    with db.connect() as con:
        row = con.execute("SELECT pending FROM devices WHERE rowid = ?", (device,)).fetchone()
        if not row or not row["pending"]:
            return None
        con.execute("UPDATE devices SET pending = NULL WHERE rowid = ?", (device,))
    return _load(row["pending"]) or None


def queue(device: int, values: dict) -> dict:
    """The dashboard changes settings; returns what the 3DS will get."""
    changes = clean(values)
    with db.connect() as con:
        row = con.execute("SELECT pending FROM devices WHERE rowid = ?", (device,)).fetchone()
        if row is None:
            raise KeyError(device)
        merged = {**_load(row["pending"]), **changes}
        con.execute("UPDATE devices SET pending = ? WHERE rowid = ?", (json.dumps(merged), device))
    return merged


def view(device: int) -> dict | None:
    """Settings as the dashboard shows them: what the 3DS last reported, with waiting changes on top."""
    with db.connect() as con:
        row = con.execute("SELECT settings, pending FROM devices WHERE rowid = ?", (device,)).fetchone()
    if row is None:
        return None
    pending = _load(row["pending"])
    return {"reported": bool(row["settings"]), "values": {**_load(row["settings"]), **pending},
            "pending": sorted(pending)}  # fmt: skip
