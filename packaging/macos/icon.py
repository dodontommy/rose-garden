"""The Mac app's icon, RoseGarden.icns: the AppImage's rose (linux/package.py, icon()) at every size macOS asks.

    python3 icon.py OUT.icns

Run by the build on macOS (app/CMakeLists.txt), which puts the file in RoseGarden.app/Contents/Resources, where
Info.plist's CFBundleIconFile names it. The program's own drawing, nothing of the games'. Python's standard library
alone; the .icns is written here (Apple's format: "icns", the file's length, then each picture as a four-letter type,
its length and a PNG), so no tool of Xcode's is needed.
"""

from __future__ import annotations

import importlib.util
import struct
import sys
from pathlib import Path

# (type, pixels a side): the 1x and 2x pictures macOS 10.7 and later read as PNG.
ENTRIES = (
    ("icp4", 16), ("ic11", 32),    # 16 pt, 1x and 2x
    ("icp5", 32), ("ic12", 64),    # 32 pt
    ("ic07", 128), ("ic13", 256),  # 128 pt
    ("ic08", 256), ("ic14", 512),  # 256 pt
    ("ic09", 512), ("ic10", 1024),  # 512 pt
)
# Samples a side of each pixel: fewer where the pixels are many and the drawing's edges are smooth at that size.
SUB = {512: 2, 1024: 1}
# The clear margin of a Mac app's icon (Apple's Human Interface Guidelines, "App icons", macOS: an 824-pixel shape on a
# 1024-pixel canvas), so the rose sits in the Dock and Finder at the size of other apps' icons.
INSET = (1024 - 824) / 2 / 1024


def drawing():
    """packaging/linux/package.py's icon(), shared rather than copied."""
    path = Path(__file__).resolve().parents[1] / "linux" / "package.py"
    spec = importlib.util.spec_from_file_location("rose_garden_linux_package", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.icon


def icns() -> bytes:
    icon = drawing()
    pictures: dict[int, bytes] = {}
    body = b""
    for kind, size in ENTRIES:
        if size not in pictures:
            pictures[size] = icon(size, SUB.get(size, 3), INSET)
        png = pictures[size]
        body += kind.encode("ascii") + struct.pack(">I", 8 + len(png)) + png
    return b"icns" + struct.pack(">I", 8 + len(body)) + body


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    out = Path(sys.argv[1])
    out.parent.mkdir(parents=True, exist_ok=True)
    data = icns()
    out.write_bytes(data)
    print(f"{out}: {len(data)} bytes, {len(ENTRIES)} pictures")
    return 0


if __name__ == "__main__":
    sys.exit(main())
