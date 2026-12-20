#!/usr/bin/env python3
"""Writes demo_smoke.png, the sprite of the hookah's smoke in the scene `DemoShowcase` (tools/demo/assets/textures): the same pixels on every run.

    python3 tools/demo/assets/make_smoke.py

A soft round puff: white RGB, so that the emitter's colour tints it, and straight alpha that falls from the middle to nothing at the border,
broken by a smooth noise so that turned copies of it do not read as discs.

Standard library only.
"""

from __future__ import annotations

import math
import random
import struct
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent

SIZE = 64
SEED = 11
# Cells of the noise across the image, coarse and fine, each with its share of the noise
NOISE_OCTAVES = ((4, 0.65), (9, 0.35))
# How much of the alpha the noise takes away where it is lowest
NOISE_DEPTH = 0.55


def smoothstep(t: float) -> float:
    t = min(max(t, 0.0), 1.0)
    return t * t * (3.0 - 2.0 * t)


def noise_grid(rng: random.Random, cells: int) -> list:
    return [[rng.random() for _ in range(cells + 1)] for _ in range(cells + 1)]


def sample(grid: list, u: float, v: float) -> float:
    cells = len(grid) - 1
    x, y = u * cells, v * cells
    column, row = min(int(x), cells - 1), min(int(y), cells - 1)
    tx, ty = smoothstep(x - column), smoothstep(y - row)
    top = grid[row][column] + (grid[row][column + 1] - grid[row][column]) * tx
    bottom = grid[row + 1][column] + (grid[row + 1][column + 1] - grid[row + 1][column]) * tx
    return top + (bottom - top) * ty


def pixels() -> bytes:
    rng = random.Random(SEED)
    octaves = [(noise_grid(rng, cells), share) for cells, share in NOISE_OCTAVES]
    rows = bytearray()
    for y in range(SIZE):
        rows.append(0)  # the PNG filter of the row: none
        for x in range(SIZE):
            u, v = (x + 0.5) / SIZE, (y + 0.5) / SIZE
            distance = math.hypot(u - 0.5, v - 0.5) * 2.0
            noise = sum(sample(grid, u, v) * share for grid, share in octaves)
            alpha = smoothstep(1.0 - distance) * (1.0 - NOISE_DEPTH * (1.0 - noise))
            rows += bytes((255, 255, 255, round(alpha * 255.0)))
    return bytes(rows)


def chunk(kind: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


def main() -> None:
    header = struct.pack(">IIBBBBB", SIZE, SIZE, 8, 6, 0, 0, 0)  # 8 bits a channel, RGBA
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(pixels(), 9)) + chunk(b"IEND", b"")
    path = HERE / "textures" / "demo_smoke.png"
    path.write_bytes(png)
    print(f"{path}: {SIZE}x{SIZE}, {len(png)} bytes")


if __name__ == "__main__":
    main()
