"""The Windows app: the server runs in the background with an icon in the
taskbar tray. Double-click the icon (or "Open dashboard") for setup and settings.
"""

from __future__ import annotations

import logging
import os
import shutil
import subprocess
import sys
import threading
import time
import webbrowser
from pathlib import Path

import httpx


def _log_to_file() -> None:
    """A windowed app has no console: send prints and logs to data/logs/server.log."""
    from .config import settings

    settings.ensure_dirs()
    path = settings.logs_dir / "server.log"
    if path.exists() and path.stat().st_size > 5 * 1024 * 1024:
        path.replace(path.with_suffix(".log.1"))
    f = open(path, "a", encoding="utf-8", buffering=1)  # noqa: SIM115 - lives as long as the app
    sys.stdout = f
    sys.stderr = f
    logging.basicConfig(stream=f, level=logging.WARNING, format="%(asctime)s %(name)s: %(message)s")
    logging.getLogger("asyncio").setLevel(logging.ERROR)
    print(f"--- started {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)


def _message(text: str) -> None:
    if sys.platform == "win32":
        import ctypes

        ctypes.windll.user32.MessageBoxW(None, text, "Popcorn & Play", 0x40)


def _already_running(port: int) -> bool:
    try:
        return httpx.get(f"http://127.0.0.1:{port}/health", timeout=1.5).json().get("name") == "ctrtube"  # (any version)
    except Exception:  # noqa: BLE001
        return False


def _version_at(port: int) -> str:
    try:
        return str(httpx.get(f"http://127.0.0.1:{port}/health", timeout=3).json().get("version", ""))
    except Exception:  # noqa: BLE001
        return ""


def hand_over(exe: Path, version: str, port: int, stop_serving, wait: float = 120) -> None:
    """Stop serving, start `exe` and return once it answers as `version`. If it doesn't, it's stopped again."""
    stop_serving()
    env = {k: v for k, v in os.environ.items() if not k.startswith("_PYI")}
    env["PYINSTALLER_RESET_ENVIRONMENT"] = "1"  # a program of its own, not a helper of this one
    child = subprocess.Popen([str(exe), "--tray", "--updated"], cwd=exe.parent, env=env, close_fds=True)
    end = time.monotonic() + wait
    while time.monotonic() < end:
        if _version_at(port) == version:
            print(f"[update] version {version} is running", flush=True)
            return
        if child.poll() is not None:
            raise RuntimeError(f"it ended at once (code {child.returncode})")
        time.sleep(1)
    subprocess.run(["taskkill", "/T", "/F", "/PID", str(child.pid)], capture_output=True, creationflags=subprocess.CREATE_NO_WINDOW)
    raise RuntimeError("it didn't answer")


def swap_program(exe: Path, new: Path, version: str, port: int, stop_serving, start_serving, wait: float = 120) -> None:
    """Put the new program where this one is and start it. If it doesn't answer, put this one back and
    carry on: a PC that's far away must never be left without a server. Returns once the new one runs."""
    old = exe.with_name(exe.stem + ".old.exe")
    old.unlink(missing_ok=True)
    exe.rename(old)  # Windows lets a running program be renamed, not overwritten
    try:
        shutil.copyfile(new, exe)
        hand_over(exe, version, port, stop_serving, wait)
    except Exception:
        for _ in range(20):  # its file can stay locked for a moment
            try:
                exe.unlink(missing_ok=True)
                old.rename(exe)
                break
            except OSError:
                time.sleep(0.5)
        start_serving()
        raise


def _tidy_after_update() -> None:
    """The version before this one left its program beside it; it can go once that has ended."""

    def run() -> None:
        old = Path(sys.executable).with_name(Path(sys.executable).stem + ".old.exe")
        for _ in range(30):
            try:
                old.unlink(missing_ok=True)
                return
            except OSError:
                time.sleep(2)

    threading.Thread(target=run, daemon=True).start()


def run(port: int | None = None, updated: bool = False) -> int:
    from . import __version__, installer, selfupdate
    from .config import FROZEN, settings

    if port:
        settings.port = port
    if FROZEN or sys.stdout is None:
        _log_to_file()
    installer.activate_pylib()  # newest yt-dlp first; must happen before anything imports it

    if FROZEN:
        from . import autostart, shortcut

        autostart.migrate()
        shortcut.ensure()
    for _ in range(40 if updated else 0):  # the version before is letting go of the port
        if not _already_running(settings.port):
            break
        time.sleep(0.5)
    if FROZEN:
        _tidy_after_update()
    if _already_running(settings.port):
        _message("Popcorn & Play is already running. Look for its icon in the taskbar tray (by the clock).")
        return 0

    import pystray
    import uvicorn
    from PIL import Image

    from . import autostart, pairing
    from .app import app
    from .netinfo import lan_ips
    from .routes.admin import WEB, admin_url

    from .config import UVICORN_LOOP

    def new_server() -> "uvicorn.Server":
        return uvicorn.Server(uvicorn.Config(app, host=settings.host, port=settings.port, log_config=None,
                                             log_level="warning", access_log=False, loop=UVICORN_LOOP))  # fmt: skip

    server = new_server()
    thread = threading.Thread(target=server.run, name="server", daemon=True)
    thread.start()
    stopping = threading.Event()
    paused = threading.Event()  # on purpose, for the new version to take the port

    def keep_serving() -> None:
        """If the server stops answering on its port (whatever the cause), start it again, so a 3DS
        is never left facing a server that looks alive but isn't listening."""
        nonlocal server, thread
        import urllib.request

        misses = 0
        while not stopping.wait(20):
            if paused.is_set():
                misses = 0
                continue
            try:
                with urllib.request.urlopen(f"http://127.0.0.1:{settings.port}/health", timeout=8) as r:
                    r.read(64)
                misses = 0
                continue
            except Exception:  # noqa: BLE001 - any failure counts
                misses += 1
            if misses < 3 or stopping.is_set():
                continue
            print("[server] not answering on its port for a minute: starting it again", flush=True)
            server.should_exit = True
            thread.join(timeout=15)
            server = new_server()
            thread = threading.Thread(target=server.run, name="server", daemon=True)
            thread.start()
            misses = 0

    threading.Thread(target=keep_serving, name="keep-serving", daemon=True).start()

    def address() -> str:
        ip, _ = lan_ips()
        return f"{ip}:{settings.port}" if ip else "no network"

    def open_dashboard(icon=None, item=None) -> None:
        webbrowser.open(admin_url())

    def toggle_autostart(icon, item) -> None:
        autostart.set_enabled(not autostart.enabled())

    def quit_app(icon, item) -> None:
        stopping.set()
        server.should_exit = True
        icon.stop()

    menu = pystray.Menu(
        pystray.MenuItem("Open dashboard", open_dashboard, default=True),
        pystray.MenuItem(lambda item: f"3DS address: {address()}", None, enabled=False),
        pystray.Menu.SEPARATOR,
        pystray.MenuItem("Start with Windows", toggle_autostart, checked=lambda item: autostart.enabled()),
        pystray.MenuItem("Quit", quit_app),
    )
    def stop_serving() -> None:
        paused.set()
        server.should_exit = True
        thread.join(timeout=20)

    def start_serving() -> None:
        nonlocal server, thread
        if not paused.is_set():
            return  # it never stopped
        server = new_server()
        thread = threading.Thread(target=server.run, name="server", daemon=True)
        thread.start()
        paused.clear()

    def swap(new: Path, version: str) -> None:
        swap_program(Path(sys.executable), new, version, settings.port, stop_serving, start_serving)
        stopping.set()
        icon.stop()

    def restart() -> None:
        try:
            hand_over(Path(sys.executable), __version__, settings.port, stop_serving)
        except Exception:
            start_serving()
            raise
        stopping.set()
        icon.stop()

    icon = pystray.Icon("popcornplay", Image.open(WEB / "icon.png"), "Popcorn & Play", menu)

    def after_start(icon) -> None:
        icon.visible = True
        for _ in range(100):  # wait for the server to answer
            if server.started:
                break
            time.sleep(0.1)
        if not server.started:
            _message(f"Popcorn & Play couldn't start. Is another program using port {settings.port}?")
            icon.stop()
            return
        print(f"dashboard: {admin_url()}", flush=True)
        # First run: nothing paired yet, so show the setup page.
        if pairing.device_count() == 0 and not os.environ.get("POPCORN_NO_BROWSER"):
            open_dashboard()
        elif not updated:
            icon.notify("Running in the background. Double-click the icon for the dashboard.", "Popcorn & Play")
        if FROZEN:
            installer.tidy_pylib()
            selfupdate.swap, selfupdate.restart = swap, restart
            selfupdate.start(stopping)
            msg = installer.update_ytdlp()
            print(f"[yt-dlp] {msg}", flush=True)

    icon.run(setup=after_start)
    server.should_exit = True
    thread.join(timeout=10)
    return 0
