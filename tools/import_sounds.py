"""Popcorn & Play's sounds: real recordings from Kenney's public-domain packs (CC0, kenney.nl). The files
used live in tools/sfx/kenney/ with Kenney's licences. The menus sound like the sister apps': cards laid
down and slid, a book closed.

This turns them into what the 3DS plays: client/romfs/sfx/<name>.pcm, signed 16-bit little-endian mono at
32 kHz. Each is trimmed of silence, levelled (the sounds you hear most are the quietest), and faded so
nothing clicks. home_menu() mixes the HOME Menu's sound: popcorn popping, then the television's switch.

To swap a sound, point its entry in CHOICE at another file and rebuild.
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

# Order must match client/source/core/sfx.h (Sfx enum). name -> (file, peak level in dBFS, seconds at most)
CHOICE = {
    "move": ("casino-audio/card-slide-2.ogg", -21.0, 0.25),    # every step through a list: barely there
    "select": ("casino-audio/card-place-1.ogg", -12.0, 0.35),  # a choice
    "back": ("rpg-audio/bookClose.ogg", -15.0, 0.40),
    "tab": ("casino-audio/card-place-2.ogg", -15.0, 0.35),
    "on": ("interface-sounds/toggle_001.ogg", -16.0, 1.0),
    "off": ("interface-sounds/toggle_002.ogg", -17.0, 1.0),
    "open": ("casino-audio/card-place-4.ogg", -14.0, 0.35),    # a screen or sheet opens...
    "close": ("rpg-audio/bookClose.ogg", -18.0, 0.40),         # ...and closes
    "refresh": ("casino-audio/card-fan-1.ogg", -17.0, 0.60),
    "error": ("impact-sounds/impactWood_light_001.ogg", -14.0, 0.40),  # a knock, never alarming
    "toast": ("interface-sounds/glass_003.ogg", -19.0, 1.0),   # a message appears
    "tick": ("interface-sounds/tick_002.ogg", -22.0, 1.0),     # slider steps
    "intro": ("interface-sounds/confirmation_004.ogg", -15.0, 1.5),  # the name lands
    "pop1": ("impact-sounds/impactGeneric_light_000.ogg", -15.0, 0.20),  # popcorn
    "pop2": ("impact-sounds/impactGeneric_light_001.ogg", -17.0, 0.20),
    "pop3": ("impact-sounds/impactGeneric_light_003.ogg", -16.0, 0.20),
    "lamp": ("interface-sounds/switch_001.ogg", -14.0, 0.30),  # the lamp's switch, and the television's
    "tv": ("interface-sounds/switch_002.ogg", -12.0, 0.30),
}


def decode(path: Path) -> np.ndarray:
    ffmpeg = shutil.which("ffmpeg") or "ffmpeg"
    raw = subprocess.run([ffmpeg, "-v", "error", "-i", str(path), "-ac", "1", "-ar", str(RATE), "-f", "s16le", "-"],
                         capture_output=True, check=True).stdout  # fmt: skip
    return np.frombuffer(raw, "<i2").astype(np.float64) / 32768.0


def prepare(x: np.ndarray, peak_db: float, longest: float = 9.0) -> np.ndarray:
    above = np.nonzero(np.abs(x) > 0.003)[0]
    if len(above):
        start = max(0, above[0] - int(RATE * 0.002))
        x = x[start : above[-1] + int(RATE * 0.02)]
    if len(x) > longest * RATE:
        x = x[: int(longest * RATE)].copy()
        n = int(RATE * 0.1)
        x[-n:] *= np.linspace(1, 0, n)
    x = x * (10 ** (peak_db / 20) / (np.max(np.abs(x)) or 1))
    n = min(len(x), int(RATE * 0.008))  # fade out the last 8 ms
    x[-n:] *= np.linspace(1, 0, n)
    n = min(len(x), int(RATE * 0.001))  # and in over 1 ms
    x[:n] *= np.linspace(0, 1, n)
    return x


def home_menu() -> np.ndarray:
    """Popcorn popping, quicker and then slower, and the television switched on."""
    rnd = np.random.default_rng(7)
    out = np.zeros(int(RATE * 2.2))
    pops = [decode(SRC / f"impact-sounds/impactGeneric_light_00{i}.ogg") for i in range(4)]

    def put(x: np.ndarray, at: float, peak_db: float, pitch: float = 1.0) -> None:
        x = np.interp(np.arange(0, len(x) - 1, pitch), np.arange(len(x)), x)  # a little higher or lower
        x = prepare(x, peak_db, 0.2)
        i = int(at * RATE)
        out[i : i + len(x)] += x[: len(out) - i]

    for at in (0.05, 0.31, 0.46, 0.55, 0.66, 0.72, 0.83, 0.88, 0.97, 1.09, 1.16, 1.34, 1.52):
        put(pops[rnd.integers(4)], at + rnd.uniform(-0.015, 0.015), rnd.uniform(-15, -9), rnd.uniform(0.9, 1.45))
    put(decode(SRC / "interface-sounds/switch_002.ogg"), 1.80, -9)
    return np.clip(out, -0.9, 0.9)


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    sounds = {}
    for name, (file, peak_db, longest) in CHOICE.items():
        x = prepare(decode(SRC / file), peak_db, longest)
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
