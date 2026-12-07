"""Server settings. Everything has a default; environment variables override.

Paths are kept relative to the server folder so the whole thing can move to a
Linux box later without changes.
"""

from __future__ import annotations

import os
import sys
from dataclasses import dataclass, field
from pathlib import Path

SERVER_DIR = Path(__file__).resolve().parent.parent
# The Windows app (PyInstaller) carries the 3DS builds inside it and keeps its
# data in the user's profile; from source, both sit next to the server folder.
FROZEN = getattr(sys, "frozen", False)
CLIENT_DIR = Path(getattr(sys, "_MEIPASS", "")) / "client" if FROZEN else SERVER_DIR.parent / "client"
def _frozen_data() -> Path:
    # A "data" folder next to the exe wins (the app installed under
    # %LOCALAPPDATA%\Programs keeps everything together); else the profile.
    beside = Path(sys.executable).resolve().parent / "data"
    if beside.is_dir():
        return beside
    base = Path(os.environ.get("LOCALAPPDATA", Path.home()))
    here = base / "Popcorn and Play"
    if not here.exists():
        for old in ("SoftTube Server", "CTRTube Server"):  # the app's earlier names: carry on with their data
            if (base / old / "data").is_dir():
                return base / old / "data"
    return here / "data"


_DEFAULT_DATA = _frozen_data() if FROZEN else SERVER_DIR / "data"


def _env_path(name: str, default: Path) -> Path:
    value = os.environ.get(name)
    return Path(value).expanduser().resolve() if value else default


# The event loop the server runs on. On Windows not the default "proactor" loop: when a client
# drops its connection while it's being accepted (a 3DS switched off or frozen mid-request), that
# loop's accept fails with WinError 64 and it closes the listening socket for good, so the server
# looks alive but no 3DS can reach it until it's restarted. The selector loop has no such fault.
# (ffmpeg runs through subprocess.Popen, not asyncio, so nothing here needs the proactor loop.)
UVICORN_LOOP = "asyncio:SelectorEventLoop" if sys.platform == "win32" else "auto"


@dataclass
class Settings:
    host: str = os.environ.get("POPCORN_HOST", "0.0.0.0")
    port: int = int(os.environ.get("POPCORN_PORT", "8787"))
    data_dir: Path = field(default_factory=lambda: _env_path("POPCORN_DATA", _DEFAULT_DATA))
    # Disk cap for finished transcodes (LRU), bytes.
    cache_cap_bytes: int = int(float(os.environ.get("POPCORN_CACHE_GB", "10")) * 1024**3)
    # Device logs and stats rotate when they pass this size.
    log_cap_bytes: int = 5 * 1024**2

    @property
    def db_path(self) -> Path:
        return self.data_dir / "popcornplay.db"

    @property
    def thumbs_dir(self) -> Path:
        return self.data_dir / "thumbs"

    @property
    def logs_dir(self) -> Path:
        return self.data_dir / "logs"

    @property
    def cache_dir(self) -> Path:
        return self.data_dir / "cache"

    def ensure_dirs(self) -> None:
        for d in (self.data_dir, self.thumbs_dir, self.logs_dir, self.cache_dir):
            d.mkdir(parents=True, exist_ok=True)


settings = Settings()


def client_dir() -> Path:
    """Where the 3DS build to offer lives: the one bundled with the app, or a
    newer one dropped into <data>/client (so 3DS fixes don't need a new .exe)."""
    import json

    best, best_build = CLIENT_DIR, -1
    for d in (CLIENT_DIR, settings.data_dir / "client"):
        try:
            build = int(json.loads((d / "popcornplay.build.json").read_text(encoding="utf-8")).get("build", 0))
        except (OSError, ValueError):
            continue
        if build > best_build and (d / "popcornplay.cia").is_file():
            best, best_build = d, build
    return best
