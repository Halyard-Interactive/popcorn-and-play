"""Command line: python -m popcornplay <command>

  tray         the Windows app: runs in the background with a taskbar icon (default)
  serve        run the server in this window (updates yt-dlp first unless --no-update)
  pair         print a fresh 6-digit pairing code for a 3DS
"""

from __future__ import annotations

import argparse
import sys


def _print_pair_code() -> None:
    from . import db, pairing
    from .config import settings

    settings.ensure_dirs()
    db.init(settings.db_path)
    code = pairing.new_code()
    print(f"Pairing code: {code[:3]} {code[3:]}  (valid 30 minutes, enter it on the 3DS)", flush=True)


def cmd_serve(args: argparse.Namespace) -> int:
    from . import tools
    from .config import settings

    if not args.no_update:
        print("Checking for a newer yt-dlp...", flush=True)
        print(tools.update_ytdlp(), flush=True)

    missing = [name for name in ("ffmpeg", "deno") if not tools.find(name)]
    if missing:
        print(f"Warning: {', '.join(missing)} not found on PATH. Open a new terminal after installing.", flush=True)

    import logging

    import uvicorn

    from .app import app

    # ffmpeg hanging up on a source it no longer needs (a seek) is normal; don't log it.
    logging.getLogger("asyncio").setLevel(logging.ERROR)

    port = args.port or settings.port
    from . import __version__

    from .netinfo import lan_ips
    from .routes.admin import admin_url

    primary, others = lan_ips()
    print(f"Popcorn & Play Server {__version__} on port {port}", flush=True)
    if primary:
        print(f"  Enter this on the 3DS:  {primary}:{port}", flush=True)
        print(f"  Install with FBI (Remote Install > Enter URL):  http://{primary}:{port}/dl/popcornplay.cia", flush=True)
    if others:
        print(f"  (other adapters, usually not the Wi-Fi: {', '.join(others)})", flush=True)
    print(f"  Dashboard (this PC only):  {admin_url()}", flush=True)
    _print_pair_code()
    from .config import UVICORN_LOOP

    uvicorn.run(app, host=args.host or settings.host, port=port, log_level="warning", access_log=args.access_log,
                loop=UVICORN_LOOP)
    return 0


def cmd_tray(args: argparse.Namespace) -> int:
    from . import tray

    return tray.run(args.port, args.updated)


def cmd_pair(args: argparse.Namespace) -> int:
    _print_pair_code()
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="python -m popcornplay")
    sub = parser.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("serve", help="run the server")
    s.add_argument("--host", default=None)
    s.add_argument("--port", type=int, default=None)
    s.add_argument("--no-update", action="store_true", help="skip the yt-dlp update")
    s.add_argument("--access-log", action="store_true", help="print every request")
    s.set_defaults(func=cmd_serve)
    t = sub.add_parser("tray", help="run in the background with a taskbar icon (the Windows app)")
    t.add_argument("--port", type=int, default=None)
    t.add_argument("--updated", action="store_true", help="started by the version before this one, which is about to end")
    t.set_defaults(func=cmd_tray)
    p = sub.add_parser("pair", help="print a new pairing code")
    p.set_defaults(func=cmd_pair)
    if argv is None:
        argv = sys.argv[1:]
    if not argv or set(argv) <= {"--tray", "--updated"}:  # the Windows app: double-clicked, started with Windows,
        argv = ["tray"] + [a for a in argv if a == "--updated"]  # or by the version before it
    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
