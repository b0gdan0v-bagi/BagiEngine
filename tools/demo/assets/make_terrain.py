#!/usr/bin/env python3
"""Writes the content of the scene `DemoTerrain` that comes from numbers: the same bytes on every run (on a machine with the same zlib and libm).

    python3 tools/demo/assets/make_terrain.py

- assets/terrain/west.r16, east.r16: the height maps of the two tiles, cut from one function so that the samples of their border agree;
- assets/terrain/*_weights.png and grass.png, dirt.png, rock.png, sand.png: the weight maps and the four layers of the material;
- assets/models/demo_road.glb: the road, wet, with puddles in its roughness map;
- config/nodes/DemoTerrainWest.xml, DemoTerrainEast.xml: the tiles, their strips made of the points the road is made of.

The land is the engine's own work, under the engine's licence (LICENSE). Standard library only.
"""

from __future__ import annotations

import math
import random
import re
import struct
import sys
from pathlib import Path

sys.dont_write_bytecode = True  # no __pycache__ among the assets

from make_physics_models import Primitive, cross, glb, mix, png, scale, smoothstep, unit  # noqa: E402

HERE = Path(__file__).resolve().parent
DEMO = HERE.parent
CONTENT_VERSION_HEADER = DEMO.parents[1] / "src" / "Modules" / "BECore" / "Config" / "ContentVersion.h"

# Two square tiles side by side along X, their middles at x = -TILE / 2 and +TILE / 2
TILE = 64.0
SIDE = 257
MIN_HEIGHT, MAX_HEIGHT = 0.0, 12.0
TILES = (("west", "DemoTerrainWest", -TILE / 2.0), ("east", "DemoTerrainEast", TILE / 2.0))

# Over this distance from the outer edge of the land the ground falls to SHORE_HEIGHT, under the water plane of the scene
SHORE_WIDTH, SHORE_HEIGHT = 11.0, 0.1
# The hills: x, z, height, radius
HILLS = ((-38.0, -21.0, 6.0, 9.0), (34.0, 22.0, 5.5, 10.0), (12.0, -25.0, 3.5, 7.0), (-24.0, 24.0, 2.5, 7.0))
# The flat place of the balls: the scene drops them on it (x, z, the height, the flat radius, where the blend to the land ends)
PAD_X, PAD_Z, PAD_HEIGHT, PAD_RADIUS, PAD_BLEND = 4.0, 16.0, 3.0, 5.0, 10.0

# The road: a wave from the west edge of the land to the east one. Its height is the land's, averaged along the line so that it climbs gently
ROAD_STEP, ROAD_AMPLITUDE, ROAD_WAVE = 4.0, 9.0, 22.0
ROAD_SMOOTHING = 8
ROAD_WIDTH, ROAD_DEPTH, ROAD_SHOULDER = 4.0, 0.15, 3.0
# The sides of the road's model reach this far down and out, past the bed below it
KERB_DROP, KERB_OUT = 0.45, 0.25
# The two maps of the road, texels across and along it; they repeat every ROAD_TEXTURE_METRES of the way
ROAD_TEXTURE_ACROSS, ROAD_TEXTURE_ALONG, ROAD_TEXTURE_METRES = 128, 256, 16.0
# The wet road reflects: both roughnesses are below what a camera takes by default (Camera3DComponent::_screenReflectionMaxRoughness)
WET_ASPHALT_ROUGHNESS, PUDDLE_ROUGHNESS = 0.27, 0.03
# Puddles of one repeat of the maps: metres from the left side and along the way, half the width and half the length
PUDDLES = ((1.1, 2.4, 0.75, 1.5), (3.0, 6.1, 0.55, 1.0), (2.1, 9.4, 1.15, 1.9), (0.8, 13.0, 0.45, 0.8), (3.1, 14.2, 0.6, 1.1))
# How far beyond a tile the points of the road are still listed in its strip
STRIP_MARGIN = 8.0

WEIGHT_TEXTURE = 256
LAYER_TEXTURE = 128
# The colours of a layer, dark and light, and the seed of its grain
LAYERS = {
    "grass": ((76, 112, 44), (116, 146, 64), 3),
    "dirt": ((110, 82, 54), (164, 132, 92), 5),
    "rock": ((92, 90, 88), (158, 152, 142), 7),
    "sand": ((182, 156, 108), (222, 200, 150), 9),
}
# Cells of the noise across a layer, coarse to fine, each with its share. A layer repeats, so every lattice wraps
NOISE_OCTAVES = ((5, 0.18), (13, 0.42), (41, 0.4))


def hills(x: float, z: float) -> float:
    ground = 3.0 + 1.1 * math.sin(x * 0.07 + 1.0) * math.cos(z * 0.09) + 0.6 * math.sin(x * 0.17 + z * 0.13) + 0.12 * math.sin(x * 0.9) * math.sin(z * 0.8)
    for hill_x, hill_z, height, radius in HILLS:
        ground += height * math.exp(-(((x - hill_x) ** 2 + (z - hill_z) ** 2) / radius**2))
    return ground


def land(x: float, z: float) -> float:
    """The height of the ground before the road is cut into it, at (x, z) of the scene."""
    ground = hills(x, z)
    ground += (PAD_HEIGHT - ground) * smoothstep(PAD_BLEND, PAD_RADIUS, math.hypot(x - PAD_X, z - PAD_Z))
    from_edge = min(TILE - abs(x), TILE / 2.0 - abs(z))
    ground = SHORE_HEIGHT + (ground - SHORE_HEIGHT) * smoothstep(0.0, SHORE_WIDTH, from_edge)
    return min(max(ground, MIN_HEIGHT), MAX_HEIGHT)


def road_z(x: float) -> float:
    return ROAD_AMPLITUDE * math.sin(x / ROAD_WAVE)


def road_points() -> list:
    """(x, y, z) of the road's line, west to east, rounded to what the node files hold."""
    points = []
    for step in range(int(2.0 * TILE / ROAD_STEP) + 1):
        x = -TILE + step * ROAD_STEP
        samples = [land(x + offset, road_z(x + offset)) for offset in range(-ROAD_SMOOTHING, ROAD_SMOOTHING + 1)]
        points.append((x, round(sum(samples) / len(samples), 3), round(road_z(x), 3)))
    return points


def height_map(middle: float) -> bytes:
    spacing = TILE / (SIDE - 1)
    data = bytearray()
    for row in range(SIDE):
        z = -TILE / 2.0 + row * spacing
        for column in range(SIDE):
            x = middle - TILE / 2.0 + column * spacing
            share = (land(x, z) - MIN_HEIGHT) / (MAX_HEIGHT - MIN_HEIGHT)
            data += struct.pack("<H", round(share * 65535.0))
    return bytes(data)


def road_distance(points: list, x: float, z: float) -> float:
    nearest = math.inf
    for (x0, _, z0), (x1, _, z1) in zip(points, points[1:]):
        along_x, along_z = x1 - x0, z1 - z0
        share = min(max(((x - x0) * along_x + (z - z0) * along_z) / (along_x**2 + along_z**2), 0.0), 1.0)
        nearest = min(nearest, math.hypot(x - x0 - share * along_x, z - z0 - share * along_z))
    return nearest


def slope(x: float, z: float) -> float:
    step = 0.5
    return math.hypot(land(x + step, z) - land(x - step, z), land(x, z + step) - land(x, z - step)) / (2.0 * step)


def weight_map(points: list, middle: float) -> bytes:
    """Red is dirt, green rock, blue sand; grass takes the rest."""

    def pixel(column: int, row: int) -> tuple:
        x = middle - TILE / 2.0 + TILE * (column + 0.5) / WEIGHT_TEXTURE
        z = -TILE / 2.0 + TILE * (row + 0.5) / WEIGHT_TEXTURE
        ragged = 0.5 * math.sin(x * 1.9 + z * 0.8) + 0.5 * math.sin(x * 0.7 - z * 2.3)
        height = land(x, z)
        sand = max(smoothstep(PAD_BLEND - 1.0, PAD_RADIUS, math.hypot(x - PAD_X, z - PAD_Z) + ragged), smoothstep(1.3, 0.7, height + 0.2 * ragged))
        rock = (1.0 - sand) * max(smoothstep(0.35, 0.6, slope(x, z) + 0.05 * ragged), smoothstep(6.0, 7.5, height + 0.5 * ragged))
        dirt = (1.0 - sand - rock) * smoothstep(ROAD_WIDTH / 2.0 + 2.6, ROAD_WIDTH / 2.0 + 0.6, road_distance(points, x, z) + 0.6 * ragged)
        return (255.0 * dirt, 255.0 * rock, 255.0 * sand)

    return png(WEIGHT_TEXTURE, WEIGHT_TEXTURE, pixel)


def tiling_noise(rng: random.Random, cells: int):
    """A smooth noise of 0 to 1 over (u, v) that repeats at 1."""
    grid = [[rng.random() for _ in range(cells)] for _ in range(cells)]

    def sample(u: float, v: float) -> float:
        x, y = u * cells, v * cells
        column, row = int(x), int(y)
        tx, ty = smoothstep(0.0, 1.0, x - column), smoothstep(0.0, 1.0, y - row)
        first, second = grid[row % cells], grid[(row + 1) % cells]
        top = first[column % cells] + (first[(column + 1) % cells] - first[column % cells]) * tx
        bottom = second[column % cells] + (second[(column + 1) % cells] - second[column % cells]) * tx
        return top + (bottom - top) * ty

    return sample


def grain(seed: int):
    rng = random.Random(seed)
    octaves = [(tiling_noise(rng, cells), share) for cells, share in NOISE_OCTAVES]
    return lambda u, v: sum(noise(u, v) * share for noise, share in octaves)


def layer_texture(dark: tuple, light: tuple, seed: int) -> bytes:
    noise = grain(seed)

    def pixel(x: int, y: int) -> tuple:
        return mix(dark, light, smoothstep(0.2, 0.8, noise(x / LAYER_TEXTURE, y / LAYER_TEXTURE)))

    return png(LAYER_TEXTURE, LAYER_TEXTURE, pixel)


def puddle(noise, u: float, v: float) -> float:
    """0 on the asphalt, 1 in a puddle, at (u, v) of the road's maps."""
    across, along = u * ROAD_WIDTH, v * ROAD_TEXTURE_METRES
    ragged = 0.9 * (noise(u, 4.0 * v) - 0.5)
    share = 0.0
    for centre_across, centre_along, half_width, half_length in PUDDLES:
        step = (along - centre_along + 0.5 * ROAD_TEXTURE_METRES) % ROAD_TEXTURE_METRES - 0.5 * ROAD_TEXTURE_METRES
        distance = math.hypot((across - centre_across) / half_width, step / half_length) + ragged
        share = max(share, smoothstep(1.1, 0.9, distance))
    return share


def road_textures() -> tuple:
    """(base colour, roughness map) of wet asphalt with a line along each side and a broken one in the middle; u is across the road, v along it."""
    grit, shape = grain(11), grain(13)

    def colour(x: int, y: int) -> tuple:
        u, v = (x + 0.5) / ROAD_TEXTURE_ACROSS, (y + 0.5) / ROAD_TEXTURE_ALONG
        asphalt = scale((46, 47, 52), 0.85 + 0.3 * grit(u, 4.0 * v))
        side = 0.04 < min(u, 1.0 - u) < 0.08
        middle = abs(u - 0.5) < 0.018 and (2.0 * v) % 1.0 < 0.5
        surface = (190, 186, 168) if side or middle else asphalt
        return scale(surface, 1.0 - 0.2 * puddle(shape, u, v))

    def roughness(x: int, y: int) -> tuple:
        u, v = (x + 0.5) / ROAD_TEXTURE_ACROSS, (y + 0.5) / ROAD_TEXTURE_ALONG
        wet = WET_ASPHALT_ROUGHNESS + 0.1 * (grit(u, 4.0 * v) - 0.5)
        value = wet + (PUDDLE_ROUGHNESS - wet) * puddle(shape, u, v)
        return (255.0, 255.0 * value, 0.0)

    return png(ROAD_TEXTURE_ACROSS, ROAD_TEXTURE_ALONG, colour), png(ROAD_TEXTURE_ACROSS, ROAD_TEXTURE_ALONG, roughness)


def road_model(points: list) -> bytes:
    """The top of the road at the height of its line, and a kerb down each side. The normals of the top follow the climb: a reflection shows a tilt that lit
    asphalt would hide."""
    sides, along = [], [0.0]
    for index, (x, _, z) in enumerate(points):
        if index:
            along.append(along[-1] + math.hypot(x - points[index - 1][0], z - points[index - 1][2]))
        before, after = points[max(index - 1, 0)], points[min(index + 1, len(points) - 1)]
        dx, dz = after[0] - before[0], after[2] - before[2]
        length = math.hypot(dx, dz)
        sides.append((-dz / length, dx / length))  # to the right of the way east, which is toward +Z

    half = ROAD_WIDTH / 2.0

    def at(index: int, offset: float, drop: float = 0.0) -> tuple:
        x, y, z = points[index]
        return (x + sides[index][0] * offset, y - drop, z + sides[index][1] * offset)

    top_positions, top_normals, top_uvs, top_indices = [], [], [], []
    for index in range(len(points)):
        before, after = points[max(index - 1, 0)], points[min(index + 1, len(points) - 1)]
        normal = unit(cross((sides[index][0], 0.0, sides[index][1]), (after[0] - before[0], after[1] - before[1], after[2] - before[2])))
        for offset, u in ((-half, 0.0), (half, 1.0)):
            top_positions.append(at(index, offset))
            top_normals.append(normal)
            top_uvs.append((u, along[index] / ROAD_TEXTURE_METRES))
    for index in range(len(points) - 1):
        left, right = 2 * index, 2 * index + 1
        top_indices += [left, right, right + 2, left, right + 2, left + 2]

    kerb_positions, kerb_normals, kerb_indices = [], [], []
    for outward in (-1.0, 1.0):
        base = len(kerb_positions)
        for index in range(len(points)):
            length = math.hypot(KERB_DROP, KERB_OUT)
            normal = (sides[index][0] * outward * KERB_DROP / length, KERB_OUT / length, sides[index][1] * outward * KERB_DROP / length)
            kerb_positions += [at(index, outward * half), at(index, outward * (half + KERB_OUT), KERB_DROP)]
            kerb_normals += [normal, normal]
        for index in range(len(points) - 1):
            top = base + 2 * index
            bottom, next_top, next_bottom = top + 1, top + 2, top + 3
            if outward < 0.0:
                kerb_indices += [bottom, top, next_top, bottom, next_top, next_bottom]
            else:
                kerb_indices += [top, bottom, next_bottom, top, next_bottom, next_top]

    colour, roughness = road_textures()
    surface = Primitive(top_positions, top_normals, top_indices, (1.0, 1.0, 1.0, 1.0), top_uvs, colour, roughness=1.0, roughness_map=roughness)
    kerb = Primitive(kerb_positions, kerb_normals, kerb_indices, (0.12, 0.11, 0.1, 1.0), roughness=1.0)
    return glb([surface, kerb], "road", "make_terrain.py")


def content_version() -> str:
    return re.search(r"kContentVersion = (\d+);", CONTENT_VERSION_HEADER.read_text(encoding="utf-8")).group(1)


def tile_node(tile: str, name: str, middle: float, points: list) -> str:
    listed = [point for point in points if abs(point[0] - middle) <= TILE / 2.0 + STRIP_MARGIN]
    strip = "\n".join(f'            <item x="{x - middle:g}" y="{y:g}" z="{z:g}" />' for x, y, z in listed)
    return f"""<?xml version="1.0"?>
<!-- GENERATED by tools/demo/assets/make_terrain.py, which writes the road from the same points: change the script and run it, not this file -->
<node contentVersion="{content_version()}" name="{name}">
  <components>
    <component type="TransformComponent" x="{middle:g}" />
    <component type="TerrainComponent" heightMap="assets/terrain/{tile}.r16" minHeight="{MIN_HEIGHT:g}" maxHeight="{MAX_HEIGHT:g}" chunkCells="64" lodDistance="28">
      <size x="{TILE:g}" y="{TILE:g}" />
      <material materialPath="assets/terrain/{tile}.material.xml" />
      <strips>
        <item width="{ROAD_WIDTH:g}" depth="{ROAD_DEPTH:g}" shoulder="{ROAD_SHOULDER:g}">
          <points>
{strip}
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
    terrain = HERE / "terrain"
    terrain.mkdir(exist_ok=True)
    points = road_points()
    for tile, name, middle in TILES:
        (terrain / f"{tile}.r16").write_bytes(height_map(middle))
        (terrain / f"{tile}_weights.png").write_bytes(weight_map(points, middle))
        (DEMO / "config" / "nodes" / f"{name}.xml").write_text(tile_node(tile, name, middle, points), encoding="utf-8", newline="\n")
    for layer, (dark, light, seed) in LAYERS.items():
        (terrain / f"{layer}.png").write_bytes(layer_texture(dark, light, seed))
    (HERE / "models" / "demo_road.glb").write_bytes(road_model(points))


if __name__ == "__main__":
    main()
