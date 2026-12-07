"""Pairing: the server shows a 6-digit code, the 3DS trades it for a token.

The code lives in the database so `python -m popcornplay pair`, run in another
terminal, can mint a code that the running server accepts. A code dies after
PAIR_TTL seconds or MAX_ATTEMPTS wrong guesses, which keeps a LAN brute force
(1 in a million per try) out of reach.
"""

from __future__ import annotations

import secrets
import time

from fastapi import Header, HTTPException, Request

from . import db

PAIR_TTL = 30 * 60
MAX_ATTEMPTS = 5


def new_code() -> str:
    code = f"{secrets.randbelow(1_000_000):06d}"
    db.kv_set("pair_code", code)
    db.kv_set("pair_expires", str(int(time.time()) + PAIR_TTL))
    db.kv_set("pair_fails", "0")
    return code


def _clear_code() -> None:
    db.kv_set("pair_code", "")
    db.kv_set("pair_expires", "0")


def redeem(code: str, name: str) -> str | None:
    """Return a new device token if `code` is right, else None."""
    current = db.kv_get("pair_code", "") or ""
    expires = int(db.kv_get("pair_expires", "0") or 0)
    if not current or time.time() > expires:
        return None
    if not secrets.compare_digest(code.strip(), current):
        fails = int(db.kv_get("pair_fails", "0") or 0) + 1
        db.kv_set("pair_fails", str(fails))
        if fails >= MAX_ATTEMPTS:
            _clear_code()
        return None
    _clear_code()
    token = secrets.token_hex(24)
    with db.connect() as con:
        con.execute(
            "INSERT INTO devices(token, name, created_at, last_seen) VALUES(?, ?, ?, ?)",
            (token, name[:64] or "3DS", int(time.time()), int(time.time())),
        )
    return token


MODELS = {0: "Nintendo 3DS", 1: "Nintendo 3DS XL", 2: "New Nintendo 3DS", 3: "Nintendo 2DS",
          4: "New Nintendo 3DS XL", 5: "New Nintendo 2DS XL"}  # fmt: skip


def _identity(header: str | None) -> tuple[int | None, str | None]:
    """'model=4; app=0.4.3' from the 3DS."""
    model, app = None, None
    for part in (header or "").split(";"):
        k, _, v = part.strip().partition("=")
        if k == "model" and v.isdigit():
            model = int(v)
        elif k == "app" and v:
            app = v[:16]
    return model, app


def device_row(token: str | None, ident: str | None = None) -> tuple[int, str] | None:
    """(id, name) of the paired device with this token; notes when it was last seen and what it is."""
    if not token:
        return None
    model, app = _identity(ident)
    with db.connect() as con:
        row = con.execute("SELECT rowid, name FROM devices WHERE token = ?", (token,)).fetchone()
        if row:
            con.execute("UPDATE devices SET last_seen = ?, model = COALESCE(?, model), app = COALESCE(?, app) "
                        "WHERE token = ?", (int(time.time()), model, app, token))  # fmt: skip
    return (row["rowid"], row["name"]) if row else None


def device_for(token: str | None, ident: str | None = None) -> str | None:
    row = device_row(token, ident)
    return row[1] if row else None


def device_count() -> int:
    with db.connect() as con:
        return con.execute("SELECT COUNT(*) FROM devices").fetchone()[0]


def token_from(authorization: str | None) -> str | None:
    if authorization and authorization.lower().startswith("bearer "):
        return authorization[7:].strip()
    return None


async def lan_or_device(request: Request, authorization: str | None = Header(default=None)) -> None:
    """FastAPI dependency: from the home network, or a paired device from anywhere."""
    from .netinfo import from_lan

    if from_lan(request):
        return
    if device_for(token_from(authorization)) is None:
        raise HTTPException(status_code=401, detail="Pair this device first")


async def require_device(request: Request, authorization: str | None = Header(default=None)) -> str:
    """FastAPI dependency: the request must carry a paired device's token."""
    row = device_row(token_from(authorization), request.headers.get("x-3ds"))
    if row is None:
        raise HTTPException(status_code=401, detail="Pair this device first")
    request.state.device_id, request.state.device = row
    return row[1]
