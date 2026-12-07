"""The Start menu entry: "Popcorn & Play Server", pointing at this app wherever it is.
Entries left from the app's earlier names are removed."""

from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

NAME = "Popcorn & Play Server"
OLD_NAMES = ("SoftTube Server", "CTRTube Server")


def _programs() -> Path:
    return Path(os.environ.get("APPDATA", Path.home())) / "Microsoft" / "Windows" / "Start Menu" / "Programs"


def ensure() -> None:
    if sys.platform != "win32":
        return
    folder = _programs()
    for old in OLD_NAMES:
        try:
            (folder / f"{old}.lnk").unlink(missing_ok=True)
        except OSError:
            pass
    exe = Path(sys.executable)
    lnk = folder / f"{NAME}.lnk"
    # Windows' own shortcut maker, through PowerShell (no extra Python packages needed).
    script = (
        "$s = (New-Object -ComObject WScript.Shell).CreateShortcut($env:ST_LNK); "
        "$s.TargetPath = $env:ST_EXE; $s.WorkingDirectory = $env:ST_DIR; "
        "$s.Description = 'Popcorn & Play Server: YouTube for your New 3DS'; $s.Save()"
    )
    try:
        folder.mkdir(parents=True, exist_ok=True)
        subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", script], timeout=20,
                       env={**os.environ, "ST_LNK": str(lnk), "ST_EXE": str(exe), "ST_DIR": str(exe.parent)},
                       creationflags=subprocess.CREATE_NO_WINDOW, capture_output=True)  # fmt: skip
    except (OSError, subprocess.SubprocessError) as e:
        print(f"[shortcut] couldn't make the Start menu entry: {e!r}", flush=True)
