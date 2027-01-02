#!/usr/bin/env python3
"""Writes the pictures and the two material files of `--stress-terrain-layers` (tools/stress/assets/terrain) and the tile of the scene `ride`
(terrain/stress_ride.r16 and config/nodes/StressRideTile.xml): the same bytes on every run.

    python3 tools/stress/assets/make_stress_terrain.py

Each of the four layers is a flat colour with a little grain and a bright and a dark mark off its middle, so that a plain read shows its repeat as a
grid of marks. The weight map gives most places of a tile to one layer, two or three at the borders of the patches, and repeats at the tile's border,
so that tiles side by side agree. The two materials differ in `detile` and `variation` alone.

The ride lays one tile over its whole world, so the heights of opposite borders are the same numbers, and the road comes in and goes out straight, in
the middle of the border and at one height, so that its bed leaves them equal. BagiDemo carries copies of both files. Standard library only.
"""

from __future__ import annotations

import math
import random
import re
import struct
from pathlib import Path

from make_stress_lut import png

STRESS = Path(__file__).resolve().parents[1]
HERE = STRESS / "assets" / "terrain"
CONTENT_VERSION_HEADER = STRESS.parents[1] / "src" / "Modules" / "BECore" / "Config" / "ContentVersion.h"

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

# Metres, of the tile of the ride; kRideTileSize and kRideMaxHeight of RideField.h are the same numbers
RIDE_TILE = 256
RIDE_MAX_HEIGHT = 40.0
RIDE_SIDE = RIDE_TILE + 1
# The noises the land is the sum of: the seed, the cells across a tile and the share of the height
RIDE_NOISES = ((200, 4, 0.72), (201, 13, 0.22), (202, 48, 0.06))
RIDE_ROAD_STEP = 8
RIDE_ROAD_SWING = 30.0
RIDE_ROAD_WIDTH, RIDE_ROAD_DEPTH, RIDE_ROAD_SHOULDER = 6.0, 0.8, 5.0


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


def ride_land() -> list:
    """The share of the full height at each sample, row by row from the -Z edge."""
    noises = [(tiling_noise(seed, cells), share) for seed, cells, share in RIDE_NOISES]
    return [[sum(noise(column / RIDE_TILE, row / RIDE_TILE) * share for noise, share in noises) for column in range(RIDE_SIDE)] for row in range(RIDE_SIDE)]


def ride_height_map(land: list) -> bytes:
    return b"".join(struct.pack("<H", min(65535, int(share * 65535.0 + 0.5))) for row in land for share in row)


def ride_road(land: list) -> list:
    """The points of the road in the space of the tile. The first and the last piece run straight along X: of any place of the border the nearest point of the road is its end, in both tiles."""
    points = []
    middle = RIDE_TILE // 2
    for x in range(-middle, middle + 1, RIDE_ROAD_STEP):
        way = min(1.0, max(0.0, (x + middle - RIDE_ROAD_STEP) / (RIDE_TILE - 2 * RIDE_ROAD_STEP)))
        z = RIDE_ROAD_SWING * math.sin(2.0 * math.pi * way) * math.sin(math.pi * way)
        points.append((x, land[middle + round(z)][x + middle] * RIDE_MAX_HEIGHT, z))
    return points


def ride_tile(points: list) -> str:
    version = re.search(r"kContentVersion = (\d+);", CONTENT_VERSION_HEADER.read_text(encoding="utf-8")).group(1)
    listed = "\n".join(f'            <item x="{x:g}" y="{y:.3f}" z="{round(z, 3) + 0.0:g}" />' for x, y, z in points)
    return f"""<?xml version="1.0"?>
<!-- GENERATED by tools/stress/assets/make_stress_terrain.py, which takes the road from the land: change the script and run it, not this file -->
<node contentVersion="{version}" name="StressRideTile">
  <components>
    <component type="TransformComponent" />
    <component type="TerrainComponent" heightMap="assets/terrain/stress_ride.r16" minHeight="0" maxHeight="{RIDE_MAX_HEIGHT:g}" chunkCells="64" lodDistance="96">
      <size x="{RIDE_TILE}" y="{RIDE_TILE}" />
      <material>
        <tint r="104" g="132" b="72" a="255" />
      </material>
      <strips>
        <item width="{RIDE_ROAD_WIDTH:g}" depth="{RIDE_ROAD_DEPTH:g}" shoulder="{RIDE_ROAD_SHOULDER:g}">
          <points>
{listed}
          </points>
        </item>
      </strips>
    </component>
    <component type="RigidBodyComponent" bodyType="Static" />
    <component type="TerrainColliderComponent" />
  </components>
</node>
"""


def main() -> None:
    HERE.mkdir(exist_ok=True)
    for index in range(len(COLOURS)):
        (HERE / f"stress_layer{index}.png").write_bytes(layer(index))
    (HERE / "stress_weights.png").write_bytes(weight_map(weights()))
    (HERE / "stress_terrain_plain.material.xml").write_text(material(False), encoding="utf-8", newline="\n")
    (HERE / "stress_terrain_detiled.material.xml").write_text(material(True), encoding="utf-8", newline="\n")
    land = ride_land()
    (HERE / "stress_ride.r16").write_bytes(ride_height_map(land))
    (STRESS / "config" / "nodes").mkdir(exist_ok=True)
    (STRESS / "config" / "nodes" / "StressRideTile.xml").write_text(ride_tile(ride_road(land)), encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
