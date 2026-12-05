"""Stop personal details from reaching the repository.

Runs as the git pre-commit hook (tools/install_hooks.py puts it there) and on its own:

    python tools/privacy_check.py            # the files staged for the next commit
    python tools/privacy_check.py --all      # every tracked and addable file

It refuses a commit when:
  - the commit would be made under a real email address (use the GitHub noreply one);
  - a file holds an email address, a home or Tailscale network address, a Windows user folder,
    a key or token, or a path to the server's private data;
  - a file matches one of your own private words, listed one per line in
    .git/info/private-patterns (that file stays on this PC: .git is never pushed).

A line that really must stay can end with the comment "privacy: ok".
"""

from __future__ import annotations

import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAX_BYTES = 2 * 1024 * 1024
ALLOWED_EMAIL = re.compile(r"@(users\.noreply\.github\.com|example\.(com|org|net)|anthropic\.com)$", re.I)
ALLOWED_IP = {"192.168.1.20", "127.0.0.1", "0.0.0.0", "255.255.255.255", "10.0.0.0", "172.16.0.0", "192.168.0.0",
              "100.64.0.0"}

CHECKS = [
    ("email address", re.compile(r"\b[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)*\.[A-Za-z]{2,}\b")),
    ("network address", re.compile(r"\b(?:192\.168|10\.\d{1,3}|172\.(?:1[6-9]|2\d|3[01])|100\.(?:6[4-9]|[7-9]\d|1[01]\d|12[0-7]))"
                                   r"\.\d{1,3}\.\d{1,3}\b")),
    ("Windows user folder", re.compile(r"[A-Za-z]:[\\/]+Users[\\/]+(?!Public\b|Default\b|<|\{|%|\$)[^\\/\s\"']+", re.I)),
    ("Tailscale machine name", re.compile(r"\b[a-z0-9-]+\.[a-z0-9-]+\.ts\.net\b", re.I)),
    ("GitHub token", re.compile(r"\b(?:gh[pousr]_[A-Za-z0-9]{30,}|github_pat_[A-Za-z0-9_]{40,})\b")),
    ("private key", re.compile(r"-----BEGIN (?:RSA |EC |OPENSSH |DSA )?PRIVATE KEY-----")),
    ("Google/YouTube key", re.compile(r"\bAIza[0-9A-Za-z_-]{35}\b")),
    ("OAuth token", re.compile(r"\bya29\.[0-9A-Za-z_-]{20,}")),
]
SKIP_SUFFIXES = {".png", ".jpg", ".jpeg", ".gif", ".ico", ".ogg", ".wav", ".mp3", ".bcfnt", ".t3x", ".woff2", ".ttf",
                 ".pcm", ".bin", ".cia", ".3dsx", ".elf", ".smdh"}
SKIP_FILES = {"client/romfs/cacert.pem", "tools/privacy_check.py"}  # public CA list; this file's own patterns
FORBIDDEN_PATHS = re.compile(r"^(server/data/|server/logs/|server/cache/|dist/|build/|client/elf/|ceasedesist/)")


def git(*args: str) -> str:
    return subprocess.run(["git", *args], cwd=ROOT, capture_output=True, text=True, check=True).stdout


def private_words() -> list[str]:
    p = ROOT / ".git" / "info" / "private-patterns"
    if not p.exists():
        return []
    return [w.strip() for w in p.read_text(encoding="utf-8").splitlines() if w.strip() and not w.startswith("#")]


def files(all_files: bool) -> list[tuple[str, bytes]]:
    if all_files:
        names = git("ls-files", "--cached", "--others", "--exclude-standard", "-z").split("\0")
        return [(n, (ROOT / n).read_bytes()) for n in names if n and (ROOT / n).is_file()]
    names = git("diff", "--cached", "--name-only", "--diff-filter=ACMR", "-z").split("\0")
    out = []
    for n in names:
        if n:
            out.append((n, subprocess.run(["git", "show", f":{n}"], cwd=ROOT, capture_output=True, check=True).stdout))
    return out


def scan(name: str, data: bytes, words: list[str]) -> list[str]:
    problems = []
    if FORBIDDEN_PATHS.match(name):
        return [f"{name}: this folder holds private or machine-specific files and must not be committed"]
    if name in SKIP_FILES or Path(name).suffix.lower() in SKIP_SUFFIXES or len(data) > MAX_BYTES or b"\0" in data[:4096]:
        return problems
    text = data.decode("utf-8", errors="replace")
    lowered_words = [w.lower() for w in words]
    for i, line in enumerate(text.splitlines(), 1):
        if "privacy: ok" in line:
            continue
        for what, rx in CHECKS:
            for m in rx.finditer(line):
                hit = m.group(0)
                if what == "email address" and ALLOWED_EMAIL.search(hit):
                    continue
                if what == "network address" and hit in ALLOWED_IP:
                    continue
                if what == "Tailscale machine name" and "example" in hit.lower():
                    continue
                problems.append(f"{name}:{i}: {what}")
        low = line.lower()
        for w in lowered_words:
            if w in low:
                problems.append(f"{name}:{i}: one of your private words")
    return problems


def author_problem() -> str | None:
    try:
        email = git("config", "user.email").strip()
    except subprocess.CalledProcessError:
        return "git has no user.email: set the GitHub noreply address for this repository"
    if not email.lower().endswith("@users.noreply.github.com"):
        return "commits here must use your GitHub noreply address, not a real email"
    return None


def main() -> int:
    all_files = "--all" in sys.argv
    words = private_words()
    problems = [] if all_files else [p for p in [author_problem()] if p]
    for name, data in files(all_files):
        problems += scan(name, data, words)
    if problems:
        print("Privacy check: not committed. Personal details found (shown by place, not content):", file=sys.stderr)
        for p in problems[:50]:
            print("  " + p, file=sys.stderr)
        if len(problems) > 50:
            print(f"  ...and {len(problems) - 50} more", file=sys.stderr)
        return 1
    print("Privacy check: ok", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
