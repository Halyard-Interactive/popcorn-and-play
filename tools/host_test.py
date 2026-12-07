"""Compile and run the 3DS client's pure-C unit tests on this machine.

Uses the zig C compiler from pip (`ziglang`), so no Visual Studio is needed.
Strict warnings match the 3DS build's spirit; sanitizers catch memory bugs
that would otherwise only show up as crashes on the console.

Run: python tools/host_test.py
"""

from __future__ import annotations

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
    "core/feed.c",
    "core/cts.c",
    "player/steps.c",
    "player/sync.c",
    "core/cJSON.c",
]


def main() -> int:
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
