"""Fetch the helper programs the server needs, so the Windows app works on a
PC with nothing else installed:

  ffmpeg       transcoding (gyan.dev's Windows build)
  deno         runs YouTube's JavaScript challenges for yt-dlp
  cloudflared  Cloudflare tunnels (remote access), only if chosen

They go to <data>/tools. Programs already on the PC (PATH, winget) are used
first. yt-dlp itself changes often: the Windows app keeps the newest release
as wheels in <data>/pylib and loads them ahead of the copy it was built with.
"""

from __future__ import annotations

import io
import json
import shutil
import sys
import threading
import zipfile
from pathlib import Path

import httpx

from .config import FROZEN, settings

SOURCES = {
    "ffmpeg": "https://www.gyan.dev/ffmpeg/builds/ffmpeg-release-essentials.zip",
    "deno": "https://github.com/denoland/deno/releases/latest/download/deno-x86_64-pc-windows-msvc.zip",
    "cloudflared": "https://github.com/cloudflare/cloudflared/releases/latest/download/cloudflared-windows-amd64.exe",
}
WANT = {"ffmpeg": ["ffmpeg.exe", "ffprobe.exe"], "deno": ["deno.exe"], "cloudflared": ["cloudflared.exe"]}

progress: dict[str, dict] = {}


def tools_dir() -> Path:
    return settings.data_dir / "tools"


def _download(name: str, url: str) -> bytes:
    p = progress[name]
    buf = io.BytesIO()
    with httpx.stream("GET", url, follow_redirects=True, timeout=httpx.Timeout(30, read=60),
                      headers={"User-Agent": "popcornplay-server"}) as r:  # fmt: skip
        r.raise_for_status()
        p["total"] = int(r.headers.get("content-length", 0))
        for chunk in r.iter_bytes(1 << 20):
            buf.write(chunk)
            p["done"] = buf.tell()
    return buf.getvalue()


def _install(name: str) -> None:
    p = progress[name]
    try:
        data = _download(name, SOURCES[name])
        out = tools_dir()
        out.mkdir(parents=True, exist_ok=True)
        if SOURCES[name].endswith(".exe"):
            (out / WANT[name][0]).write_bytes(data)
        else:
            with zipfile.ZipFile(io.BytesIO(data)) as z:
                for info in z.infolist():
                    base = Path(info.filename).name
                    if base in WANT[name]:
                        with z.open(info) as src, open(out / base, "wb") as dst:
                            shutil.copyfileobj(src, dst)
        missing = [w for w in WANT[name] if not (out / w).exists()]
        if missing:
            raise RuntimeError(f"{', '.join(missing)} not in the download")
        p["state"] = "done"
        from . import tools

        tools.find.cache_clear()
        tools.ffmpeg_version.cache_clear()
        tools.deno_version.cache_clear()
    except Exception as e:  # noqa: BLE001
        p["state"] = "error"
        p["error"] = str(e)


def install(name: str) -> dict:
    if name not in SOURCES:
        raise ValueError(name)
    if progress.get(name, {}).get("state") == "running":
        return progress[name]
    progress[name] = {"state": "running", "done": 0, "total": 0, "error": ""}
    threading.Thread(target=_install, args=(name,), daemon=True).start()
    return progress[name]


# ---- yt-dlp as wheels (Windows app) ----------------------------------------------------------------

PYLIB_PACKAGES = ("yt-dlp", "yt-dlp-ejs")


def pylib_dir() -> Path:
    return settings.data_dir / "pylib"


def activate_pylib() -> None:
    """Put downloaded wheels ahead of the bundled packages. Call before importing yt_dlp."""
    d = pylib_dir()
    if not d.exists():
        return
    for whl in sorted(d.glob("*.whl")):
        if str(whl) not in sys.path:
            sys.path.insert(0, str(whl))


def update_pylib(timeout: float = 20) -> str:
    """Download the newest yt-dlp wheels if PyPI has newer ones. Takes effect at the next start."""
    d = pylib_dir()
    d.mkdir(parents=True, exist_ok=True)
    changed = []
    with httpx.Client(timeout=timeout, follow_redirects=True, headers={"User-Agent": "popcornplay-server"}) as c:
        for pkg in PYLIB_PACKAGES:
            meta = c.get(f"https://pypi.org/pypi/{pkg}/json").json()
            version = meta["info"]["version"]
            wheel = next((u for u in meta["urls"] if u["filename"].endswith("py3-none-any.whl")), None)
            if not wheel:
                continue
            target = d / wheel["filename"]
            if target.exists():
                continue
            data = c.get(wheel["url"]).content
            tmp = target.with_suffix(".tmp")
            tmp.write_bytes(data)
            prefix = pkg.replace("-", "_") + "-"
            for old in d.glob(prefix + "*.whl"):
                old.unlink(missing_ok=True)
            tmp.replace(target)
            changed.append(f"{pkg} {version}")
    return ("Downloaded " + ", ".join(changed) + ". It's used from the next start.") if changed else "yt-dlp is up to date"


def update_ytdlp() -> str:
    if FROZEN:
        try:
            return update_pylib()
        except Exception as e:  # noqa: BLE001
            return f"Couldn't check for a newer yt-dlp ({e})"
    from . import tools

    return tools.update_ytdlp()


def bundled_versions() -> dict:
    out = {}
    for whl in pylib_dir().glob("*.whl") if pylib_dir().exists() else []:
        try:
            with zipfile.ZipFile(whl) as z:
                for n in z.namelist():
                    if n.endswith(".dist-info/METADATA"):
                        for line in z.read(n).decode("utf-8", "replace").splitlines():
                            if line.startswith("Version:"):
                                out[whl.name.split("-")[0]] = line.split(":", 1)[1].strip()
                                break
        except (zipfile.BadZipFile, OSError):
            continue
    return out


def pypi_latest(pkg: str = "yt-dlp") -> str | None:
    try:
        return json.loads(httpx.get(f"https://pypi.org/pypi/{pkg}/json", timeout=8).text)["info"]["version"]
    except Exception:  # noqa: BLE001
        return None
