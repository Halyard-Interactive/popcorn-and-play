"""The Windows app: the server runs in the background with an icon in the
taskbar tray. Double-click the icon (or "Open dashboard") for setup and settings.
"""

from __future__ import annotations

import logging
import os
import sys
import threading
import time
import webbrowser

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

        ctypes.windll.user32.MessageBoxW(None, text, "Popcorn & Play Server", 0x40)


def _already_running(port: int) -> bool:
    try:
        return httpx.get(f"http://127.0.0.1:{port}/health", timeout=1.5).json().get("name") == "ctrtube"  # (any version)
    except Exception:  # noqa: BLE001
        return False


def run(port: int | None = None) -> int:
    from . import installer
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
    if _already_running(settings.port):
        _message("Popcorn & Play Server is already running. Look for its icon in the taskbar tray (by the clock).")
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

    def keep_serving() -> None:
        """If the server stops answering on its port (whatever the cause), start it again, so a 3DS
        is never left facing a server that looks alive but isn't listening."""
        nonlocal server, thread
        import urllib.request

        misses = 0
        while not stopping.wait(20):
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
    icon = pystray.Icon("popcornplay", Image.open(WEB / "icon.png"), "Popcorn & Play Server", menu)

    def after_start(icon) -> None:
        icon.visible = True
        for _ in range(100):  # wait for the server to answer
            if server.started:
                break
            time.sleep(0.1)
        if not server.started:
            _message(f"Popcorn & Play Server couldn't start. Is another program using port {settings.port}?")
            icon.stop()
            return
        print(f"dashboard: {admin_url()}", flush=True)
        # First run: nothing paired yet, so show the setup page.
        if pairing.device_count() == 0 and not os.environ.get("POPCORN_NO_BROWSER"):
            open_dashboard()
        else:
            icon.notify("Running in the background. Double-click the icon for the dashboard.", "Popcorn & Play Server")
        if FROZEN:
            msg = installer.update_ytdlp()
            print(f"[yt-dlp] {msg}", flush=True)

    icon.run(setup=after_start)
    server.should_exit = True
    thread.join(timeout=10)
    return 0
