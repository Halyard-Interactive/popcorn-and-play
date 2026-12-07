"""Start with Windows: a per-user Run entry (no admin rights needed)."""

from __future__ import annotations

import sys
from pathlib import Path

from .config import FROZEN

RUN_KEY = r"Software\Microsoft\Windows\CurrentVersion\Run"
NAME = "Popcorn & Play Server"
OLD_NAMES = ("SoftTube Server", "CTRTube Server")  # entries the app made under earlier names


def command() -> str:
    if FROZEN:
        return f'"{sys.executable}" --tray'
    pythonw = Path(sys.executable).with_name("pythonw.exe")
    exe = pythonw if pythonw.exists() else Path(sys.executable)
    server_dir = Path(__file__).resolve().parent.parent
    return f'"{exe}" -c "import os,sys; os.chdir(r\'{server_dir}\'); sys.path.insert(0, r\'{server_dir}\'); ' \
           f'from popcornplay.__main__ import main; main([\'tray\'])"'


def enabled() -> bool:
    if sys.platform != "win32":
        return False
    import winreg

    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, RUN_KEY) as k:
            winreg.QueryValueEx(k, NAME)
            return True
    except OSError:
        return False


def migrate() -> None:
    """After the rename: an entry under an old name becomes one under the new name, pointing at this app."""
    if sys.platform != "win32":
        return
    import winreg

    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, RUN_KEY, 0, winreg.KEY_SET_VALUE | winreg.KEY_QUERY_VALUE) as k:
            had = False
            for old in OLD_NAMES:
                try:
                    winreg.QueryValueEx(k, old)
                    winreg.DeleteValue(k, old)
                    had = True
                except OSError:
                    pass
            if had:
                winreg.SetValueEx(k, NAME, 0, winreg.REG_SZ, command())
            elif enabled():  # keep the entry pointing at wherever this app now lives
                winreg.SetValueEx(k, NAME, 0, winreg.REG_SZ, command())
    except OSError:
        pass


def set_enabled(on: bool) -> bool:
    if sys.platform != "win32":
        return False
    import winreg

    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, RUN_KEY, 0, winreg.KEY_SET_VALUE) as k:
        if on:
            winreg.SetValueEx(k, NAME, 0, winreg.REG_SZ, command())
        else:
            try:
                winreg.DeleteValue(k, NAME)
            except OSError:
                pass
    return enabled()
