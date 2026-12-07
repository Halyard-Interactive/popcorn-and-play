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

import hashlib
import io
import json
import re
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

PYPI = "https://pypi.org/pypi"


def pylib_dir() -> Path:
    return settings.data_dir / "pylib"


def _chosen() -> list[Path]:
    """The wheels to load: the newest yt-dlp and the yt-dlp-ejs it was made for."""
    d = pylib_dir()
    try:
        wheels = [d / Path(n).name for n in json.loads((d / "current.json").read_text(encoding="utf-8"))]
        if wheels and all(w.is_file() for w in wheels):
            return wheels
    except (OSError, ValueError, TypeError):
        pass
    newest: dict[str, Path] = {}  # from before 1.0.2, which kept no list
    for w in sorted(d.glob("*.whl"), key=lambda w: [int(x) for x in re.findall(r"\d+", w.name.split("-")[1])]):
        newest[w.name.split("-")[0]] = w
    return list(newest.values())


def activate_pylib() -> None:
    """Put downloaded wheels ahead of the bundled packages. Call before importing yt_dlp."""
    for whl in _chosen():
        if str(whl) not in sys.path:
            sys.path.insert(0, str(whl))


def tidy_pylib() -> None:
    """Delete wheels no longer used. Only once this program is up: until then the one before may still go on
    with its own. (And never right after a download: Windows doesn't delete a file that's in use.)"""
    keep = {str(w) for w in _chosen()} | set(sys.path)
    for f in pylib_dir().glob("*"):
        if f.suffix in (".whl", ".tmp") and str(f) not in keep:
            try:
                f.unlink()
            except OSError:
                pass  # next time


def waiting_ytdlp() -> str:
    """A yt-dlp that's downloaded but not in use yet (its file's name), or ""."""
    return next((w.name for w in _chosen() if w.name.startswith("yt_dlp-") and str(w) not in sys.path), "")


def update_pylib(timeout: float = 20) -> str:
    """Download the newest yt-dlp if PyPI has a newer one. It's used from the program's next start."""
    d = pylib_dir()
    d.mkdir(parents=True, exist_ok=True)
    before = [w.name for w in _chosen()]
    names = []
    with httpx.Client(timeout=timeout, follow_redirects=True, headers={"User-Agent": "popcornplay-server"}) as c:

        def get(url: str) -> httpx.Response:
            r = c.get(url)
            r.raise_for_status()
            return r

        meta = get(f"{PYPI}/yt-dlp/json").json()
        version = meta["info"]["version"]
        pin = next((m.group(1) for r in meta["info"].get("requires_dist") or [] if (m := re.match(r"yt-dlp-ejs==([\w.]+)", r))), "")
        for m in (meta, get(f"{PYPI}/yt-dlp-ejs/{pin}/json" if pin else f"{PYPI}/yt-dlp-ejs/json").json()):
            wheel = next(u for u in m["urls"] if u["filename"].endswith("py3-none-any.whl"))
            target = d / Path(wheel["filename"]).name
            if not target.exists():
                data = get(wheel["url"]).content
                if hashlib.sha256(data).hexdigest() != wheel["digests"]["sha256"]:
                    raise ValueError("the download was damaged")
                tmp = target.with_suffix(".tmp")
                tmp.write_bytes(data)
                tmp.replace(target)
            names.append(target.name)
    if sorted(names) == sorted(before):
        return "yt-dlp is up to date"
    tmp = d / "current.tmp"
    tmp.write_text(json.dumps(names), encoding="utf-8")
    tmp.replace(d / "current.json")
    return f"Downloaded yt-dlp {version}. It's put to use once no 3DS is on."


def update_ytdlp() -> str:
    if FROZEN:
        try:
            return update_pylib()
        except Exception as e:  # noqa: BLE001
            return f"Couldn't get a newer yt-dlp ({e})"
    from . import tools

    return tools.update_ytdlp()
