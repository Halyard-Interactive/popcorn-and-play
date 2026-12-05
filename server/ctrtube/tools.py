"""Find external programs (ffmpeg, ffprobe, deno) and report their versions."""

from __future__ import annotations

import functools
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path


def _candidates() -> list[Path]:
    from .config import settings

    dirs = [settings.data_dir / "tools"]  # downloaded by the Windows app (installer.py)
    local = os.environ.get("LOCALAPPDATA")
    if local:
        # winget puts command aliases here; a shell opened before the install
        # may not have it on PATH yet.
        dirs.append(Path(local) / "Microsoft" / "WinGet" / "Links")
    return dirs


def _registry_path() -> str:
    """PATH as Windows has it now (a program started before an install has an older copy)."""
    if sys.platform != "win32":
        return ""
    import winreg

    parts = []
    for root, key in ((winreg.HKEY_CURRENT_USER, "Environment"),
                      (winreg.HKEY_LOCAL_MACHINE, r"SYSTEM\CurrentControlSet\Control\Session Manager\Environment")):  # fmt: skip
        try:
            with winreg.OpenKey(root, key) as k:
                parts.append(os.path.expandvars(winreg.QueryValueEx(k, "Path")[0]))
        except OSError:
            pass
    return os.pathsep.join(parts)


@functools.cache
def find(name: str) -> str | None:
    found = shutil.which(name) or shutil.which(name, path=_registry_path() or None)
    if found:
        return found
    exe = name + (".exe" if sys.platform == "win32" else "")
    for d in _candidates():
        p = d / exe
        if p.exists():
            return str(p)
    # winget keeps some packages under its Packages folder without a link.
    local = os.environ.get("LOCALAPPDATA")
    if local:
        for p in (Path(local) / "Microsoft" / "WinGet" / "Packages").glob(f"*/**/{exe}"):
            return str(p)
    return None


def _first_line(cmd: list[str]) -> str:
    try:
        out = subprocess.run(cmd, capture_output=True, text=True, timeout=15)
        return (out.stdout or out.stderr).splitlines()[0]
    except (OSError, subprocess.SubprocessError, IndexError):
        return ""


@functools.cache
def ffmpeg_version() -> str | None:
    exe = find("ffmpeg")
    if not exe:
        return None
    m = re.search(r"ffmpeg version (\S+)", _first_line([exe, "-hide_banner", "-version"]))
    return m.group(1) if m else "unknown"


@functools.cache
def deno_version() -> str | None:
    exe = find("deno")
    if not exe:
        return None
    m = re.search(r"deno (\S+)", _first_line([exe, "--version"]))
    return m.group(1) if m else "unknown"


def ytdlp_version() -> str | None:
    try:
        from yt_dlp.version import __version__
    except ImportError:
        return None
    return __version__


def update_ytdlp(timeout: int = 180) -> str:
    """Upgrade yt-dlp (nightly channel, as yt-dlp recommends) before it is imported."""
    cmd = [sys.executable, "-m", "pip", "install", "-q", "-U", "--pre", "yt-dlp[default]"]
    try:
        res = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        return "yt-dlp update timed out; using the installed version"
    if res.returncode != 0:
        tail = (res.stderr or res.stdout).strip().splitlines()[-1:] or ["unknown error"]
        return f"yt-dlp update failed ({tail[0]}); using the installed version"
    return "yt-dlp is up to date"
