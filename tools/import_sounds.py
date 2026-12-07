"""Popcorn & Play's menu sounds: real recordings from Kenney's public-domain packs (CC0, kenney.nl),
"Interface Sounds" and "UI Audio". The files used live in tools/sfx/kenney/ with Kenney's licenses.

This turns them into what the 3DS plays: client/romfs/sfx/<name>.pcm, signed 16-bit little-endian
mono at 32 kHz. Each is trimmed of silence, levelled (Kenney's files are recorded at full volume;
the sounds you hear most are the quietest), and given a short fade so nothing clicks.

To swap a sound, point its entry in CHOICE at another file from the packs and rebuild.
Run: python tools/import_sounds.py [--preview out.wav]   (needs ffmpeg)
"""

from __future__ import annotations

import math
import shutil
import subprocess
import sys
import wave
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "tools" / "sfx" / "kenney"
OUT = ROOT / "client" / "romfs" / "sfx"
RATE = 32000

# Order must match client/source/core/sfx.h (Sfx enum). name -> (file, peak level in dBFS)
CHOICE = {
    "move": ("ui-audio/rollover2.ogg", -21.0),           # every step through a list: barely there
    "select": ("interface-sounds/select_006.ogg", -15.0),  # a choice
    "back": ("interface-sounds/back_002.ogg", -15.0),
    "tab": ("interface-sounds/drop_002.ogg", -18.0),     # a soft, warm pop
    "on": ("interface-sounds/toggle_001.ogg", -16.0),
    "off": ("interface-sounds/toggle_002.ogg", -17.0),
    "open": ("interface-sounds/maximize_002.ogg", -19.0),  # a sheet or screen opens...
    "close": ("interface-sounds/minimize_002.ogg", -19.0),  # ...and closes
    "refresh": ("interface-sounds/glass_001.ogg", -16.0),
    "error": ("interface-sounds/error_006.ogg", -16.0),  # gentle, never alarming
    "toast": ("interface-sounds/glass_003.ogg", -17.0),  # a message appears
    "tick": ("interface-sounds/tick_002.ogg", -22.0),    # slider detents
    "intro": ("interface-sounds/confirmation_004.ogg", -13.0),  # start-up
}


def decode(path: Path) -> np.ndarray:
    ffmpeg = shutil.which("ffmpeg") or "ffmpeg"
    raw = subprocess.run([ffmpeg, "-v", "error", "-i", str(path), "-ac", "1", "-ar", str(RATE), "-f", "s16le", "-"],
                         capture_output=True, check=True).stdout  # fmt: skip
    return np.frombuffer(raw, "<i2").astype(np.float64) / 32768.0


def prepare(x: np.ndarray, peak_db: float) -> np.ndarray:
    above = np.nonzero(np.abs(x) > 0.003)[0]
    if len(above):
        start = max(0, above[0] - int(RATE * 0.002))
        x = x[start : above[-1] + int(RATE * 0.02)]
    x = x * (10 ** (peak_db / 20) / (np.max(np.abs(x)) or 1))
    n = min(len(x), int(RATE * 0.008))  # fade out the last 8 ms
    x[-n:] *= np.linspace(1, 0, n)
    n = min(len(x), int(RATE * 0.001))  # and in over 1 ms
    x[:n] *= np.linspace(0, 1, n)
    return x


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    sounds = {}
    for name, (file, peak_db) in CHOICE.items():
        x = prepare(decode(SRC / file), peak_db)
        sounds[name] = x
        (OUT / f"{name}.pcm").write_bytes(np.round(np.clip(x, -1, 1) * 32767).astype("<i2").tobytes())
        print(f"{name:8s} {len(x) / RATE * 1000:5.0f} ms  peak {20 * math.log10(np.max(np.abs(x))):6.1f} dBFS  ({file})")
    if "--preview" in sys.argv:  # every sound in a row, for listening on the PC
        gap = np.zeros(int(RATE * 0.4))
        allx = np.concatenate([np.concatenate([sounds[n], gap]) for n in CHOICE])
        with wave.open(sys.argv[sys.argv.index("--preview") + 1], "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(RATE)
            w.writeframes(np.round(np.clip(allx, -1, 1) * 32767).astype("<i2").tobytes())


if __name__ == "__main__":
    main()
