"""Entry point for the Windows app (PyInstaller): Popcorn & Play Server.exe."""

import sys

from popcornplay.__main__ import main

if __name__ == "__main__":
    sys.exit(main())
