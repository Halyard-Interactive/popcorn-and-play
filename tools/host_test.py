"""Compile and run the 3DS client's pure-C unit tests on this machine.

Uses the zig C compiler from pip (`ziglang`), so no Visual Studio is needed.
Strict warnings match the 3DS build's spirit; sanitizers catch memory bugs
that would otherwise only show up as crashes on the console.

Run: python tools/host_test.py
"""

from __future__ import annotations

import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "client" / "source"
OUT = ROOT / "client" / "tests" / "build"

PURE = [
    "ui/anim.c",
    "ui/nav.c",
    "ui/scroll.c",
    "ui/textfit.c",
    "core/awards.c",
    "core/feed.c",
    "core/cts.c",
    "core/dns.c",
    "player/steps.c",
    "player/sync.c",
    "core/cJSON.c",
]


# System services the HOME menu needs as well. An app that keeps one open can leave the HOME menu
# waiting: the console looks frozen, or HOME takes seconds (0.9.0 to 0.12.2 and 1.0.3). So each is
# opened and closed within one function, and these two not at all outside the place named.
SHARED = ["gspLcd", "sslc", "ndmu", "am", "mcuHwc", "news", "ptmu", "ptmSysm", "ac", "cfgu", "httpc", "nwmExt", "frd", "boss"]
ONLY_IN = {"sslc": "random_draw", "ndmu": None}


def held_services() -> list[str]:
    bad = []
    for path in sorted(SRC.rglob("*.c")):
        text = re.sub(r"//[^\n]*", "", path.read_text(encoding="utf-8"))
        for fn in re.finditer(r"^\w[^;{}\n]*?(\w+)\([^;{}]*\)\s*\{\n(.*?)^\}", text, re.M | re.S):
            name, body = fn.groups()
            for s in SHARED:
                if not re.search(rf"\b{s}Init\(", body):
                    continue
                where = f"{path.relative_to(ROOT).as_posix()}: {name}()"
                if s in ONLY_IN and name != ONLY_IN[s]:
                    bad.append(f"{where} opens {s}, which belongs in {ONLY_IN[s] or 'no function'}")
                elif not re.search(rf"\b{s}Exit\(", body):
                    bad.append(f"{where} opens {s} and doesn't close it")
    return bad


def freed_socket_memory() -> list[str]:
    """What socInit was given stays the socket service's: freeing it can crash the console, and no emulator shows it."""
    bad = []
    for path in sorted(SRC.rglob("*.c")):
        text = re.sub(r"//[^\n]*", "", path.read_text(encoding="utf-8"))
        for buf in sorted(set(re.findall(r"\bsocInit\(\s*(\w+)", text))):
            if re.search(rf"\bfree\(\s*{buf}\s*\)", text):
                bad.append(f"{path.relative_to(ROOT).as_posix()} frees {buf}")
    return bad


def main() -> int:
    if bad := held_services():
        print("services the HOME menu would have to wait for:", *bad, sep="\n  ")
        return 1
    if bad := freed_socket_memory():
        print("memory lent to the socket service:", *bad, sep="\n  ")
        return 1
    OUT.mkdir(parents=True, exist_ok=True)
    exe = OUT / ("host_tests.exe" if sys.platform == "win32" else "host_tests")
    cmd = [
        sys.executable, "-m", "ziglang", "cc",
        "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
        "-Wno-unused-parameter",
        "-fsanitize=undefined", "-fno-sanitize-recover=undefined",
        f"-I{SRC}", "-o", str(exe),
        str(ROOT / "client" / "tests" / "test_main.c"),
        *[str(SRC / p) for p in PURE],
        "-lm",
    ]  # fmt: skip
    # cJSON is third-party; don't hold it to our warning flags.
    cmd.insert(cmd.index(str(SRC / "core/cJSON.c")), "-Wno-error")
    print("compiling...", flush=True)
    res = subprocess.run(cmd)
    if res.returncode != 0:
        return res.returncode
    return subprocess.run([str(exe)]).returncode


if __name__ == "__main__":
    sys.exit(main())
