"""Popcorn & Play's sounds: recordings of real things, all in the public domain. The parts used are in
tools/sfx/recordings/, and SOURCES.md there says what each one is and where it came from.

This turns them into what the 3DS plays: client/romfs/sfx/<name>.pcm, signed 16-bit little-endian mono at
32 kHz. Each is cut to its moment, levelled (the sounds you hear most are the quietest), and faded so nothing
clicks. Nothing is made up or put together here, except that error() knocks twice and home_menu() lets the
popcorn pop before the set is switched on, for the HOME Menu.

To swap a sound, point its entry in CHOICE at another recording and rebuild.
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
SRC = ROOT / "tools" / "sfx" / "recordings"
OUT = ROOT / "client" / "romfs" / "sfx"
RATE = 32000

# Order as in client/source/core/sfx.h. name -> (recording, from s, to s, peak in dBFS, fade out s, ffmpeg filter)
SOFT = "lowpass=f=7000"
CHOICE = {
    "move": ("box", 0.045, 0.13, -25.0, 0.05, "highpass=f=120"),  # every step through a list: barely there
    "select": ("deck_click", 0.08, 0.30, -10.5, 0.12, "highpass=f=90"),  # a choice: a tape deck's button
    "back": ("deck_press", 0.165, 0.36, -17.0, 0.10, "highpass=f=90"),  # ...and the button coming back up
    "tab": ("knob", 0.405, 0.60, -15.0, 0.12, "highpass=f=150," + SOFT),  # the next tab: a knob's next click
    "on": ("flashlight_on", 0.060, 0.20, -8.0, 0.08, SOFT),
    "off": ("flashlight_off", 0.325, 0.46, -8.0, 0.08, SOFT),
    "open": ("deck_press", 0.035, 0.36, -16.0, 0.12, "highpass=f=90"),  # a sheet opens...
    "close": ("deck_press", 0.165, 0.34, -20.0, 0.10, "highpass=f=90"),  # ...and closes
    "refresh": ("ticket", 0.06, 0.33, -21.0, 0.08, "highpass=f=200"),  # a ticket torn off
    "toast": ("pottery", 0.155, 0.95, -21.0, 0.55, "highpass=f=300"),  # a message appears
    "tick": ("knob", 0.140, 0.19, -24.0, 0.03, "highpass=f=200," + SOFT),  # slider steps
    "intro": ("glass_bell", 0.105, 2.30, -15.0, 1.40, "highpass=f=250"),  # the name lands
    "pour": ("pour", 0.17, 1.62, -8.0, 0.35, "highpass=f=170,lowpass=f=5200"),  # popcorn into its bucket
    "lamp": ("lamp", 0.095, 0.30, -11.0, 0.10, "highpass=f=120"),
    "tv": ("power_on", 0.255, 2.10, -11.5, 1.10, "highpass=f=60"),  # the set: its switch, and the hum coming up
    "curtain": ("cloth", 0.04, 0.83, -21.0, 0.15, "highpass=f=150"),
}


def decode(name: str, af: str = "anull") -> np.ndarray:
    ffmpeg = shutil.which("ffmpeg") or "ffmpeg"
    raw = subprocess.run([ffmpeg, "-v", "error", "-i", str(SRC / f"{name}.flac"), "-af", af, "-ac", "1", "-ar", str(RATE), "-f", "f32le", "-"],
                         capture_output=True, check=True).stdout  # fmt: skip
    return np.frombuffer(raw, "<f4").astype(np.float64)


def cut(x: np.ndarray, start: float, end: float, peak_db: float, fade: float) -> np.ndarray:
    x = x[int(start * RATE) : int(end * RATE)].copy()
    x *= 10 ** (peak_db / 20) / (np.max(np.abs(x)) or 1)
    n = min(len(x), int(fade * RATE))
    x[-n:] *= np.cos(np.linspace(0, math.pi / 2, n)) ** 2
    n = min(len(x), int(RATE * 0.002))
    x[:n] *= np.linspace(0, 1, n)
    return x


def sound(name: str) -> np.ndarray:
    file, start, end, peak_db, fade, af = CHOICE[name]
    return cut(decode(file, af), start, end, peak_db, fade)


def error() -> np.ndarray:
    """Two knocks on the box: no, but never alarming."""
    box = decode("box", "highpass=f=120")
    out = np.zeros(int(RATE * 0.36))
    for at, peak_db in ((0.0, -16.0), (0.13, -18.0)):
        k = cut(box, 0.045, 0.24, peak_db, 0.12)
        i = int(at * RATE)
        out[i : i + len(k)] += k
    return out


def home_menu() -> np.ndarray:
    """Popcorn popping (the microwave's hum turned down between the pops), and the set switched on."""
    out = np.zeros(int(RATE * 2.8))
    pops = cut(decode("popping", "highpass=f=700,agate=threshold=0.05:ratio=6:range=0.03:attack=0.5:release=70"), 1.10, 2.95, -7.0, 0.5)
    out[: len(pops)] += pops
    tv = cut(decode("power_on", "highpass=f=60"), 0.255, 1.45, -9.0, 0.9)
    i = int(1.55 * RATE)
    out[i : i + len(tv)] += tv
    return np.clip(out, -0.9, 0.9)


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    sounds = {name: sound(name) for name in CHOICE}
    sounds["error"] = error()
    for old in OUT.glob("*.pcm"):
        if old.stem not in sounds:
            old.unlink()
    for name, x in sounds.items():
        (OUT / f"{name}.pcm").write_bytes(np.round(np.clip(x, -1, 1) * 32767).astype("<i2").tobytes())
        print(f"{name:8s} {len(x) / RATE * 1000:5.0f} ms  peak {20 * math.log10(np.max(np.abs(x))):6.1f} dBFS")
    if "--preview" in sys.argv:  # the opening's sounds as it plays them, then every other one in a row
        opening = np.zeros(int(RATE * 5.6))
        for name, at in (("lamp", 0.62), ("pour", 1.22), ("tv", 2.36), ("intro", 3.08)):
            i = int(at * RATE)
            opening[i : i + len(sounds[name])] += sounds[name]
        gap = np.zeros(int(RATE * 0.5))
        rest = [np.concatenate([sounds[n], gap]) for n in ("move", "move", "select", "back", "tab", "on", "off", "open", "close", "refresh", "error", "toast", "curtain")]
        allx = np.concatenate([opening, gap, *rest, home_menu()])
        with wave.open(sys.argv[sys.argv.index("--preview") + 1], "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(RATE)
            w.writeframes(np.round(np.clip(allx, -1, 1) * 32767).astype("<i2").tobytes())


if __name__ == "__main__":
    main()
