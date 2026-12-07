"""Before a release goes out: does anything in it tell about the PC it was made on?

    python tools/check_release.py dist/release

Looks inside the files people download, unpacked: the Windows app's bundled modules and data, the 3DS app's
program code and romfs. It searches for this PC's user folder, user name in a path, computer name and home
addresses, the address note's location, tunnel addresses, and your own private words
(.git/info/private-patterns, see tools/privacy_check.py).
"""

from __future__ import annotations

import getpass
import re
import socket
import subprocess
import sys
from pathlib import Path

from privacy_check import ROOT, private_words


def needles() -> list[tuple[str, re.Pattern[bytes]]]:
    user = re.escape(getpass.getuser()).encode()
    out = [
        ("this PC's user folder", re.compile(rb"[\\/]users[\\/]+" + user, re.I)),
        ("this PC's name", re.compile(rb"\b" + re.escape(socket.gethostname()).encode() + rb"\b", re.I)),
        ("the address note", re.compile(rb"gist\.githubusercontent\.com/[\w.-]+/[0-9a-f]{20,}/raw/softtube\.json")),
        ("a tunnel address", re.compile(rb"https://[a-z]+(?:-[a-z]+){2,}\.trycloudflare\.com")),
    ]
    for ip in {i[4][0] for i in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET)}:
        out.append(("this PC's home address", re.compile(rb"\b" + re.escape(ip).encode() + rb"\b")))
    for w in private_words():
        out.append(("one of your private words", re.compile(re.escape(w).encode("utf-8"), re.I)))
    return out


def windows_parts(exe: Path):
    """(name, bytes) of everything in a PyInstaller program, modules unpacked."""
    from PyInstaller.archive.readers import CArchiveReader, ZlibArchiveReader

    arc = CArchiveReader(str(exe))
    yield "(the program itself)", exe.read_bytes()[: 2 << 20]
    for name, entry in arc.toc.items():
        if entry[-1] == "z":
            pyz = arc.open_embedded_archive(name)
            assert isinstance(pyz, ZlibArchiveReader)
            for mod in pyz.toc:
                data = pyz.extract(mod, raw=True)
                if data:
                    yield mod, data
        else:
            yield name, arc.extract(name)


def app_parts():
    """The 3DS program as it runs (its .elf without the debug information) and its romfs."""
    raw = ROOT / "client" / "build" / "check.bin"
    objcopy = Path("C:/devkitPro/devkitARM/bin/arm-none-eabi-objcopy.exe")
    subprocess.run([str(objcopy), "-O", "binary", str(ROOT / "client" / "popcornplay.elf"), str(raw)], check=True)
    yield "program", raw.read_bytes()
    raw.unlink()
    for p in (ROOT / "client" / "romfs").rglob("*"):
        if p.is_file():
            yield "romfs/" + p.name, p.read_bytes()


def main() -> int:
    folder = Path(sys.argv[1])
    search, found, parts = needles(), [], 0
    sources = [("PopcornPlay.cia", app_parts()), ("PopcornPlayServer.exe", windows_parts(folder / "PopcornPlayServer.exe")),
               ("latest.json", iter([("", (folder / "latest.json").read_bytes())]))]  # fmt: skip
    for file, items in sources:
        for name, data in items:
            parts += 1
            for blob in (data, _utf16(data)):
                for what, rx in search:
                    m = rx.search(blob)
                    if m:
                        found.append(f"{file}: {name}: {what}")
    for line in sorted(set(found)):
        print(line)
    print(f"release check: {parts} parts, {'ok' if not found else str(len(set(found))) + ' problem(s)'}")
    return 1 if found else 0


def _utf16(data: bytes) -> bytes:
    """Words stored two bytes a letter (Windows' own strings), as plain text."""
    return data[::2] if len(data) < 4 << 20 else b""


if __name__ == "__main__":
    sys.exit(main())
