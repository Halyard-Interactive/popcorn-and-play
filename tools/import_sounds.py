"""Popcorn & Play's sounds: recordings of real things, all in the public domain. The parts used are in
tools/sfx/recordings/, and SOURCES.md there says what each one is and where it came from.

The menus sound like Deeds & Dice's and Sizzle & Fizz's: a card laid on felt, a card slid, a small book shut.
What's this app's own is a television being switched on, and popcorn.

This turns them into what the 3DS plays: client/romfs/sfx/<name>.pcm, signed 16-bit little-endian mono at
32 kHz. Each is cut to its moment, levelled (the sounds you hear most are the quietest), and faded so nothing
clicks.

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

# Names as in client/source/core/sfx.c. name -> (recording, from s, to s, peak in dBFS, fade out s, ffmpeg filter)
CHOICE = {
    "move": ("card_slide", 0.0, 0.22, -19.0, 0.10, "anull"),  # every step through a list
    "select": ("card_down", 0.0, 0.35, -11.0, 0.10, "anull"),  # a choice
    "back": ("book_shut", 0.0, 0.40, -14.0, 0.10, "anull"),
    "tab": ("card_down2", 0.0, 0.30, -15.0, 0.10, "anull"),
    "refresh": ("ticket", 0.06, 0.33, -19.0, 0.08, "highpass=f=200"),  # a ticket torn off
    "lamp": ("lamp", 0.095, 0.30, -9.0, 0.10, "highpass=f=120"),
    "curtain": ("cloth", 0.04, 0.83, -20.0, 0.15, "highpass=f=150"),
    "award": ("tune", 0.0, 2.9, -6.0, 0.5, "anull"),  # something earned
}


def decode(name: str, af: str = "anull") -> np.ndarray:
    ffmpeg = shutil.which("ffmpeg") or "ffmpeg"
    raw = subprocess.run([ffmpeg, "-v", "error", "-i", str(SRC / f"{name}.flac"), "-af", af, "-ac", "1", "-ar", str(RATE), "-f", "f32le", "-"],
                         capture_output=True, check=True).stdout  # fmt: skip
    return np.frombuffer(raw, "<f4").astype(np.float64)


def from_first(x: np.ndarray) -> np.ndarray:
    """Without the silence before it starts: a press and its sound belong together."""
    on = np.flatnonzero(np.abs(x) > 0.04 * (np.max(np.abs(x)) or 1))
    return x[max(0, int(on[0]) - int(RATE * 0.002)) :] if len(on) else x


def cut(x: np.ndarray, start: float, end: float, peak_db: float, fade: float) -> np.ndarray:
    x = from_first(x[int(start * RATE) :])[: int((end - start) * RATE)].copy()
    x *= 10 ** (peak_db / 20) / (np.max(np.abs(x)) or 1)
    n = min(len(x), int(fade * RATE))
    x[-n:] *= np.cos(np.linspace(0, math.pi / 2, n)) ** 2
    n = min(len(x), int(RATE * 0.001))
    x[:n] *= np.linspace(0, 1, n)
    return x


def sound(name: str) -> np.ndarray:
    file, start, end, peak_db, fade, af = CHOICE[name]
    return cut(decode(file, af), start, end, peak_db, fade)


def even(x: np.ndarray, peak_db: float) -> np.ndarray:
    """Louder without being cut off: the peaks are rounded, so what's between them comes forward."""
    x = x / (np.max(np.abs(x)) or 1)
    return np.tanh(x * 2.4) / np.tanh(2.4) * 10 ** (peak_db / 20)


def television(seconds: float, peak_db: float) -> np.ndarray:
    """The set's switch, then the tube waking up: it crackles and begins to sing. The second part was recorded
    from across the room, so it's brought up to where it is when you sit before the set."""
    x = from_first(decode("television_on", "highpass=f=50"))[: int(seconds * RATE)]
    t = np.arange(len(x)) / RATE
    x = x * (1 + 15 * np.clip((t - 0.16) / 0.25, 0, 1))
    x = even(x, peak_db)
    n = int(min(0.9, seconds * 0.6) * RATE)
    x[-n:] *= np.cos(np.linspace(0, math.pi / 2, n)) ** 2
    return x


def pops(start: float, seconds: float, peak_db: float, fade: float) -> np.ndarray:
    x = decode("popping", "highpass=f=180")[int(start * RATE) : int((start + seconds) * RATE)].copy()
    x = even(x, peak_db)
    n = int(fade * RATE)
    x[-n:] *= np.cos(np.linspace(0, math.pi / 2, n)) ** 2
    x[:64] *= np.linspace(0, 1, 64)
    return x


def one_pop(peak_db: float) -> np.ndarray:
    """The loudest pop, by itself."""
    x = decode("popping", "highpass=f=180")
    i = int(np.argmax(np.abs(x)))
    return cut(x[max(0, i - int(0.012 * RATE)) :], 0, 0.16, peak_db, 0.10)


def error() -> np.ndarray:
    """Two knocks on a box: no, but never alarming."""
    box = decode("box", "highpass=f=120")[int(0.045 * RATE) :]
    out = np.zeros(int(RATE * 0.36))
    for at, peak_db in ((0.0, -14.0), (0.13, -16.0)):
        k = cut(box, 0, 0.19, peak_db, 0.12)
        i = int(at * RATE)
        out[i : i + len(k)] += k
    return out


def home_menu() -> np.ndarray:
    """For the HOME Menu: the set is switched on, and the popcorn pops."""
    out = np.zeros(int(RATE * 2.9))
    tv = television(1.5, -3.0)
    out[: len(tv)] += tv
    p = pops(0.25, 2.5, -2.5, 0.55)
    i = int(0.36 * RATE)
    out[i : i + len(p)] += p
    return np.tanh(out * 1.15) * 0.88


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    sounds = {name: sound(name) for name in CHOICE}
    sounds["error"] = error()
    sounds["tv"] = television(2.2, -6.0)
    sounds["intro"] = pops(0.25, 1.7, -7.0, 0.8)  # the name lands, and popcorn flies
    sounds["toast"] = one_pop(-15.0)  # a message appears
    for old in OUT.glob("*.pcm"):
        if old.stem not in sounds:
            old.unlink()
    for name, x in sounds.items():
        (OUT / f"{name}.pcm").write_bytes(np.round(np.clip(x, -1, 1) * 32767).astype("<i2").tobytes())
        print(f"{name:8s} {len(x) / RATE * 1000:5.0f} ms  peak {20 * math.log10(np.max(np.abs(x))):6.1f} dBFS")
    if "--preview" in sys.argv:  # the HOME Menu's, the opening as it plays, then the others in a row
        gap = np.zeros(int(RATE * 0.6))
        opening = np.zeros(int(RATE * 4.2))
        for name, at in (("lamp", 0.35), ("tv", 1.0), ("intro", 1.75)):
            i = int(at * RATE)
            opening[i : i + len(sounds[name])] += sounds[name]
        rest = [np.concatenate([sounds[n], gap]) for n in ("move", "move", "move", "select", "back", "tab", "refresh", "toast", "error", "curtain", "award")]
        allx = np.concatenate([home_menu(), gap, gap, opening, gap, *rest])
        with wave.open(sys.argv[sys.argv.index("--preview") + 1], "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(RATE)
            w.writeframes(np.round(np.clip(allx, -1, 1) * 32767).astype("<i2").tobytes())


if __name__ == "__main__":
    main()
