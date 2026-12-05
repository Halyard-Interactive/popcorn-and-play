"""Download a YouTube format to the cache in 10 MB ranges (how yt-dlp avoids
throttling), while ffmpeg reads the same file as it grows through a local
endpoint that waits for more bytes instead of ending early.

One Download per (video, format) is shared by every session that needs it.
"""

from __future__ import annotations

import asyncio
import time
from pathlib import Path

import httpx

CHUNK = 10 * 1024 * 1024
_active: dict[Path, "Download"] = {}


class Download:
    def __init__(self, url: str, headers: dict, path: Path, total: int | None) -> None:
        self.url = url
        self.headers = {k: v for k, v in headers.items() if k.lower() != "accept-encoding"}
        self.path = path
        self.total = total
        self.done = False
        self.error: str | None = None
        self.started = time.time()
        self.bytes = path.stat().st_size if path.exists() else 0
        self.changed = asyncio.Event()
        self.task: asyncio.Task | None = None
        self.users = 0

    @property
    def rate(self) -> float:
        """Average bytes per second so far."""
        return self.bytes / max(0.1, time.time() - self.started)

    def start(self) -> None:
        if self.total is not None and self.bytes >= self.total:
            self.done = True
            return
        self.task = asyncio.ensure_future(self._run())

    async def _run(self) -> None:
        self.path.parent.mkdir(parents=True, exist_ok=True)
        tries = 0
        try:
            async with httpx.AsyncClient(timeout=httpx.Timeout(20, read=30), follow_redirects=True) as client:
                with open(self.path, "ab") as f:
                    while self.total is None or self.bytes < self.total:
                        end = self.bytes + CHUNK - 1
                        if self.total is not None:
                            end = min(end, self.total - 1)
                        try:
                            async with client.stream("GET", self.url, headers={**self.headers, "Range": f"bytes={self.bytes}-{end}"}) as r:
                                if r.status_code == 416:  # past the end: the size we had was wrong
                                    break
                                r.raise_for_status()
                                if self.total is None:
                                    cr = r.headers.get("content-range", "")
                                    self.total = int(cr.rsplit("/", 1)[1]) if "/" in cr and not cr.endswith("*") else None
                                got = 0
                                async for chunk in r.aiter_bytes(256 * 1024):
                                    f.write(chunk)
                                    f.flush()
                                    self.bytes += len(chunk)
                                    got += len(chunk)
                                    self._notify()
                                if got == 0:
                                    break
                                if self.total is None and got < CHUNK:
                                    break
                            tries = 0
                        except (httpx.HTTPError, OSError) as e:
                            tries += 1
                            if tries > 4:
                                raise
                            print(f"[download] {self.path.name}: {e!r}, retry {tries}", flush=True)
                            await asyncio.sleep(0.5 * tries)
            self.done = True
        except asyncio.CancelledError:
            self.error = "cancelled"
            raise
        except Exception as e:  # noqa: BLE001
            self.error = f"download failed: {e!r}"
            print(f"[download] {self.path.name}: {self.error}", flush=True)
        finally:
            self._notify()

    def _notify(self) -> None:
        self.changed.set()
        self.changed = asyncio.Event()

    def cancel(self) -> None:
        if self.task and not self.task.done():
            self.task.cancel()

    async def read_from(self, offset: int):
        """Yield the file's bytes from offset, waiting for the download as needed."""
        with open(self.path, "rb") as f:
            f.seek(offset)
            while True:
                data = f.read(256 * 1024)
                if data:
                    yield data
                    continue
                if self.done or self.error:
                    data = f.read()
                    if data:
                        yield data
                    return
                ev = self.changed
                try:
                    await asyncio.wait_for(ev.wait(), timeout=5)
                except asyncio.TimeoutError:
                    pass


def get(url: str, headers: dict, path: Path, total: int | None) -> Download:
    d = _active.get(path)
    if d is None or d.error:
        if d is not None and d.error and path.exists():
            path.unlink(missing_ok=True)  # a failed download may hold bad bytes; start over
        d = Download(url, headers, path, total)
        _active[path] = d
        d.start()
    return d


def release(d: Download) -> None:
    """A session stopped using d; stop downloading if nobody else needs it."""
    d.users -= 1
    if d.users <= 0 and not d.done:
        d.cancel()
        _active.pop(d.path, None)
