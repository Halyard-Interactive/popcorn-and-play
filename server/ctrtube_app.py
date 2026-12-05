"""Entry point for the Windows app (PyInstaller): CTRTube Server.exe."""

import sys

from ctrtube.__main__ import main

if __name__ == "__main__":
    sys.exit(main())
