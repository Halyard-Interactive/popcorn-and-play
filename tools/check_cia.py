"""Sanity-check a .cia before it reaches the console.

Emulators launch apps without the HOME Menu, so they miss problems only the
real console has. This checks what we have been bitten by, or could be:

  - the app must carry a logo (ExeFS "logo" or the NCCH logo region).
    Without one, the HOME Menu refuses to start it with the misleading
    error "The SD card was removed".
  - the logo must be makerom's Homebrew logo, byte for byte. A custom one
    (tools/brand/make_logo.py) passed every structural check here and still
    crashed the HOME Menu on hardware (ARM11 prefetch abort in "menu").

Run: python tools/check_cia.py client/popcornplay.cia   (exit code 1 on a problem)
"""

from __future__ import annotations

import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "brand"))
import logo_kit as lk  # noqa: E402

LOGO_MAX = 0x2000
BASE_LOGO = Path(__file__).resolve().parent / "brand" / "logo_base.bin"


def align(n: int, a: int = 64) -> int:
    return (n + a - 1) // a * a


def ncch_info(data: bytes, base: int) -> dict:
    if data[base + 0x100 : base + 0x104] != b"NCCH":
        raise ValueError("no NCCH at content start")
    mu = 0x200
    logo_off, logo_size = struct.unpack_from("<II", data, base + 0x198)
    exefs_off, exefs_size = struct.unpack_from("<II", data, base + 0x1A0)
    files, blobs = {}, {}
    if exefs_size:
        e = base + exefs_off * mu
        for i in range(8):
            name, off, size = struct.unpack_from("<8sII", data, e + i * 16)
            name = name.rstrip(b"\0").decode("ascii", "replace")
            if name:
                files[name] = size
                blobs[name] = data[e + 0x200 + off : e + 0x200 + off + size]
    logo = blobs.get("logo")
    if logo is None and logo_size:
        logo = data[base + logo_off * mu : base + (logo_off + logo_size) * mu]
    title_id = struct.unpack_from("<Q", data, base + 0x118)[0]
    return {"logo_region": logo_size * mu, "exefs_files": files, "program_id": title_id, "logo": logo}


def check_logo(logo: bytes) -> list[str]:
    problems = []
    used = len(logo.rstrip(b"\0"))
    if used > LOGO_MAX:
        problems.append(f"logo is {used} bytes; logos are at most {LOGO_MAX}")
    try:
        darc = lk.lz11_decompress(logo)
        layout = [(e.name, e.offset, e.size) for e in lk.darc_entries(darc)]
    except Exception as e:  # noqa: BLE001 - any parse failure is the finding
        return problems + [f"logo does not unpack: {e}"]
    base = lk.lz11_decompress(BASE_LOGO.read_bytes())
    if layout != [(e.name, e.offset, e.size) for e in lk.darc_entries(base)]:
        problems.append("logo archive layout differs from makerom's Homebrew logo")
    for name, _off, _size in layout:
        if name.endswith(".bclim"):
            try:
                lk.decode_rgba(lk.darc_file(darc, name))
            except Exception as e:  # noqa: BLE001
                problems.append(f"logo texture {name} does not decode: {e}")
    kind = "Homebrew" if darc == base else "custom"
    print(f"logo: {kind}, {used} of {LOGO_MAX} bytes, {len(layout)} archive entries")
    if kind != "Homebrew":
        problems.append("custom logo: one crashed the HOME Menu on hardware; build with the Homebrew logo")
    return problems


def check(path: Path) -> list[str]:
    data = path.read_bytes()
    hdr, _type, _ver, cert, tik, tmd, meta, content = struct.unpack_from("<IHHIIIIQ", data, 0)
    off = align(hdr) + align(cert) + align(tik) + align(tmd)
    info = ncch_info(data, off)
    problems = []
    has_logo = info["logo_region"] > 0 or info["exefs_files"].get("logo", 0) > 0
    if not has_logo:
        problems.append("no logo: the HOME Menu will refuse to launch it ('The SD card was removed')")
    if "icon" not in info["exefs_files"]:
        problems.append("no icon in ExeFS")
    if "banner" not in info["exefs_files"]:
        problems.append("no banner in ExeFS")
    print(f"{path.name}: program id {info['program_id']:016X}, logo region {info['logo_region']} B, "
          f"ExeFS {', '.join(f'{k}={v}' for k, v in info['exefs_files'].items())}")  # fmt: skip
    if info["logo"]:
        problems += check_logo(info["logo"])
    return problems


def main() -> int:
    problems = check(Path(sys.argv[1]))
    for p in problems:
        print("PROBLEM:", p)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
