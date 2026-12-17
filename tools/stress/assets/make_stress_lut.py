#!/usr/bin/env python3
"""Writes stress_grade_lut.png, the colour table of `--stress-post=lut` in the scene `crowd` (tools/stress/assets/textures): the same bytes on every run.

    python3 tools/stress/assets/make_stress_lut.py

The scene `cubes` makes the same table in code (`MakeLutPixels()` of StressPost.cpp); the scene `crowd` names a file because its camera is the scene
file's and a camera holds only the path of a table. A table's content does not change what a grade costs, so it is a mild one: a soft S curve on every
channel. Standard library only.

The file is a strip of 16 slices of 16 x 16 colours, 256 x 16 pixels: the slice is the blue, the x in a slice the red and the row (0 at the top) the green.
"""

from __future__ import annotations

import struct
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent

SIDE = 16
# How much of the smoothstep replaces the identity
CURVE = 0.4


def grade(value: float) -> int:
    smooth = value * value * (3.0 - 2.0 * value)
    return int((value + CURVE * (smooth - value)) * 255.0 + 0.5)


def png(width: int, height: int, rows: list) -> bytes:
    """An 8-bit RGB PNG of rows of bytes, no filter."""

    def chunk(kind: bytes, data: bytes) -> bytes:
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))

    raw = b"".join(b"\0" + row for row in rows)
    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")


def main() -> None:
    last = SIDE - 1
    rows = []
    for green in range(SIDE):
        row = bytearray()
        for blue in range(SIDE):
            for red in range(SIDE):
                row += bytes((grade(red / last), grade(green / last), grade(blue / last)))
        rows.append(bytes(row))
    target = HERE / "textures" / "stress_grade_lut.png"
    target.parent.mkdir(exist_ok=True)
    target.write_bytes(png(SIDE * SIDE, SIDE, rows))


if __name__ == "__main__":
    main()
