"""/update: lets the installed app update itself from the latest build.

tools/build.ps1 writes client/popcornplay.build.json next to popcornplay.cia. The
3DS compares the build number with its own, downloads the .cia, checks its
SHA-256 against this manifest, and installs it.
"""

from __future__ import annotations

import hashlib
import json

from fastapi import APIRouter, Depends, HTTPException
from fastapi.responses import FileResponse

from ..config import client_dir
from ..pairing import require_device

router = APIRouter(dependencies=[Depends(require_device)])


def _cia():
    return client_dir() / "popcornplay.cia"


def _info():
    return client_dir() / "popcornplay.build.json"

_hash_cache: dict[tuple[int, int], str] = {}


def _sha256() -> str:
    cia = _cia()
    st = cia.stat()
    key = (st.st_mtime_ns, st.st_size)
    if key not in _hash_cache:
        h = hashlib.sha256()
        with cia.open("rb") as f:
            for chunk in iter(lambda: f.read(1 << 20), b""):
                h.update(chunk)
        _hash_cache.clear()
        _hash_cache[key] = h.hexdigest()
    return _hash_cache[key]


@router.get("/update")
async def manifest() -> dict:
    if not _cia().is_file() or not _info().is_file():
        raise HTTPException(status_code=404, detail="No build available")
    info = json.loads(_info().read_text(encoding="utf-8"))
    return {
        "version": str(info.get("version", "")),
        "build": int(info.get("build", 0)),
        "size": _cia().stat().st_size,
        "sha256": _sha256(),
    }


@router.get("/update/cia")
async def download() -> FileResponse:
    if not _cia().is_file():
        raise HTTPException(status_code=404, detail="No build available")
    return FileResponse(_cia(), media_type="application/octet-stream")
