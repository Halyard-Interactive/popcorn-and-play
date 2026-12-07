"""Where this PC is, for a 3DS away from home.

A Cloudflare quick tunnel gets a new random address every time it starts, and a 3DS on a trip can't
ask the PC for the new one. So the server writes its current address into a secret (unlisted) gist
on the owner's GitHub account, through the GitHub CLI that's signed in on this PC. The app reads
the gist's raw address when the home address and the last known one don't answer.

The gist holds nothing but {"softtube": "<address>", "at": <unix time>} (the app's earlier name; consoles
out there look for that one). Its id is kept in the
database (beacon_gist, beacon_user); the 3DS learns the raw address from /health at home, and builds
made on this PC carry it too (tools/build.ps1).
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
import threading
import time
from pathlib import Path

from . import db

GH = Path(r"C:\Program Files\GitHub CLI\gh.exe")
NO_WINDOW = subprocess.CREATE_NO_WINDOW if sys.platform == "win32" else 0
_lock = threading.Lock()
_last = ""


def raw_url() -> str:
    gist, user = db.kv_get("beacon_gist", "") or "", db.kv_get("beacon_user", "") or ""
    return f"https://gist.githubusercontent.com/{user}/{gist}/raw/softtube.json" if gist and user else ""


def _gh(*args: str, timeout: float = 30) -> subprocess.CompletedProcess:
    env = dict(os.environ)
    env.setdefault("GH_CONFIG_DIR", str(Path.home() / ".config" / "gh"))
    return subprocess.run([str(GH), *args], capture_output=True, text=True, timeout=timeout, env=env,
                          creationflags=NO_WINDOW)  # fmt: skip


def publish(address: str) -> bool:
    """Write the current address into the gist (in the background; quick, no retries needed: the
    next change writes again). False if there's no gist or GitHub CLI here."""
    gist = db.kv_get("beacon_gist", "") or ""
    if not gist or not GH.exists():
        return False

    def run() -> None:
        global _last
        with _lock:
            if address == _last:
                return
            body = json.dumps({"softtube": address, "at": int(time.time())})
            try:
                out = _gh("api", "-X", "PATCH", f"gists/{gist}", "-f", f"files[softtube.json][content]={body}")
                if out.returncode == 0:
                    _last = address
                    print(f"[beacon] address published ({address or 'none'})", flush=True)
                else:
                    print(f"[beacon] GitHub didn't take it: {(out.stderr or out.stdout).strip()[:160]}", flush=True)
            except (OSError, subprocess.TimeoutExpired) as e:
                print(f"[beacon] couldn't run GitHub CLI: {e!r}", flush=True)

    threading.Thread(target=run, daemon=True).start()
    return True
