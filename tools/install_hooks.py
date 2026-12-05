"""Install the privacy check as this clone's git pre-commit hook (run once per clone)."""

from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
hook = ROOT / ".git" / "hooks" / "pre-commit"
hook.parent.mkdir(parents=True, exist_ok=True)
hook.write_text(
    "#!/bin/sh\n"
    "# Installed by tools/install_hooks.py: no personal details in commits.\n"
    'cd "$(git rev-parse --show-toplevel)" || exit 1\n'
    "# (Windows has a python3 that only opens the Store: try each one before trusting it.)\n"
    "for py in python3 python py; do\n"
    '  if "$py" -c "import sys" >/dev/null 2>&1; then exec "$py" tools/privacy_check.py; fi\n'
    "done\n"
    'echo "privacy check: no Python found, commit refused" >&2\n'
    "exit 1\n",
    encoding="utf-8",
    newline="\n",
)
hook.chmod(0o755)
print(f"installed {hook.relative_to(ROOT)}")
