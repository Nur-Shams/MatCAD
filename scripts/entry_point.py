"""Standalone PyInstaller entry point for MatCAD.exe / MatCAD binary."""

from __future__ import annotations

import sys

from matcad.__main__ import main


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
