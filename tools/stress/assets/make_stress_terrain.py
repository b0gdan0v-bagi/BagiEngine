#!/usr/bin/env python3
"""Writes the pictures and the two material files of `--stress-terrain-layers` (tools/stress/assets/terrain): the same bytes on every run.

    python3 tools/stress/assets/make_stress_terrain.py

Each of the four layers is a flat colour with a little grain and a bright and a dark mark off its middle, so that a plain read shows its repeat as a
grid of marks. The weight map gives most places of a tile to one layer, two or three at the borders of the patches, and repeats at the tile's border,
so that tiles side by side agree. The two materials differ in `detile` and `variation` alone. Standard library only.
"""

from __future__ import annotations

import math
import random
from pathlib import Path

from make_stress_lut import png

HERE = Path(__file__).resolve().parent / "terrain"

LAYER_SIDE = 128
WEIGHT_SIDE = 128
# A whole number, so a layer lines up over the border of a tile
REPEATS = 8
DETILE_METRES = 6
VARIATION = 0.3
# Grass, dirt, rock, sand
COLOURS = ((86, 120, 58), (128, 96, 66), (112, 112, 108), (184, 164, 118))
# The centre of a mark in a layer's picture, its radius and what it multiplies the colour by
MARKS = (((0.3, 0.35), 0.16, 1.5), ((0.68, 0.7), 0.11, 0.5))
GRAIN = 0.12
# Cells of the noise of a patch across a tile, and how sharp the border between two patches is
PATCH_CELLS = 4
PATCH_SHARPNESS = 8.0


def tiling_noise(seed: int, cells: int):
    """A smooth noise of 0 to 1 over (u, v) that repeats at 1."""
    rng = random.Random(seed)
    grid = [[rng.random() for _ in range(cells)] for _ in range(cells)]

    def sample(u: float, v: float) -> float:
        x, y = u * cells, v * cells
        column, row = int(x), int(y)
        tx, ty = x - column, y - row
        tx, ty = tx * tx * (3.0 - 2.0 * tx), ty * ty * (3.0 - 2.0 * ty)
        first, second = grid[row % cells], grid[(row + 1) % cells]
        top = first[column % cells] + (first[(column + 1) % cells] - first[column % cells]) * tx
        bottom = second[column % cells] + (second[(column + 1) % cells] - second[column % cells]) * tx
        return top + (bottom - top) * ty

    return sample


def layer(index: int) -> bytes:
    rng = random.Random(index)
    rows = []
    for y in range(LAYER_SIDE):
        row = bytearray()
        for x in range(LAYER_SIDE):
            u, v = (x + 0.5) / LAYER_SIDE, (y + 0.5) / LAYER_SIDE
            shade = 1.0 + GRAIN * (rng.random() - 0.5)
            for (centre_u, centre_v), radius, factor in MARKS:
                if math.hypot(u - centre_u, v - centre_v) < radius:
                    shade *= factor
            row += bytes(min(255, int(channel * shade + 0.5)) for channel in COLOURS[index])
        rows.append(bytes(row))
    return png(LAYER_SIDE, LAYER_SIDE, rows)


def weights() -> list:
    """For each texel, row by row, the share of each layer."""
    noises = [tiling_noise(100 + index, PATCH_CELLS) for index in range(len(COLOURS))]
    rows = []
    for y in range(WEIGHT_SIDE):
        row = []
        for x in range(WEIGHT_SIDE):
            values = [noise(x / WEIGHT_SIDE, y / WEIGHT_SIDE) for noise in noises]
            highest = max(values)
            shares = [max(0.0, 1.0 - (highest - value) * PATCH_SHARPNESS) for value in values]
            total = sum(shares)
            row.append([share / total for share in shares])
        rows.append(row)
    return rows


def weight_map(shares: list) -> bytes:
    """Red, green and blue are the weights of layers 1 to 3, layer 0 takes the rest."""
    rows = [b"".join(bytes(int(share * 255.0) for share in texel[1:]) for texel in row) for row in shares]
    return png(WEIGHT_SIDE, WEIGHT_SIDE, rows)


def material(detiled: bool) -> str:
    def four(name: str, value: float) -> str:
        return f'<item name="{name}" x="{value}" y="{value}" z="{value}" w="{value}"/>'

    parameters = [four("repeats", REPEATS)]
    if detiled:
        parameters += [four("detile", DETILE_METRES), four("variation", VARIATION)]
    textures = ['<item name="weightMap" texturePath="assets/terrain/stress_weights.png"/>']
    textures += [f'<item name="layer{index}" texturePath="assets/terrain/stress_layer{index}.png" wrapU="Repeat" wrapV="Repeat"/>' for index in range(len(COLOURS))]
    what = "with the repeat hidden" if detiled else "as they are"
    lines = ['<?xml version="1.0"?>', f"<!-- The layers of the scene terrain of BagiStress, {what} (tools/stress/assets/make_stress_terrain.py) -->", '<Material shader="Terrain">']
    lines += ["  <parameters>", *(f"    {item}" for item in parameters), "  </parameters>"]
    lines += ["  <textures>", *(f"    {item}" for item in textures), "  </textures>", "</Material>", ""]
    return "\n".join(lines)


def main() -> None:
    HERE.mkdir(exist_ok=True)
    for index in range(len(COLOURS)):
        (HERE / f"stress_layer{index}.png").write_bytes(layer(index))
    (HERE / "stress_weights.png").write_bytes(weight_map(weights()))
    (HERE / "stress_terrain_plain.material.xml").write_text(material(False), encoding="utf-8", newline="\n")
    (HERE / "stress_terrain_detiled.material.xml").write_text(material(True), encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
