#!/usr/bin/env python3
"""Writes the models of the scene `DemoShowcase` (tools/demo/assets/models): the same bytes on every run.

    python3 tools/demo/assets/make_showcase_models.py

The models are the engine's own work, under the engine's licence (LICENSE); nothing in them comes from elsewhere. Standard library only; the file
writer and the helpers are those of make_physics_models.py.

All are low-poly and flat-shaded but for the grass of the island, whose normals follow the hills. Each stands on y = 0 (the island's middle is at
y = 0, the hills and the sides are around it), so the scene places them by position alone. A triangle of a convex piece is listed facing away
from the inside of the piece (`outwards`), so no winding is written by hand there.

showcase_island: a round plinth ISLAND_RADIUS across to the rim, a hilled green top with its own picture (the path and a bare clearing), two bands of
earth and stone under it. showcase_pine and showcase_rock are instanced by the scene.
"""

from __future__ import annotations

import math
from pathlib import Path

import make_physics_models as base
from make_physics_models import Primitive, cross, flat, glb, mix, mottle, png, scale, smoothstep, subtract, unit

HERE = Path(__file__).resolve().parent

# The island: the top reaches ISLAND_RADIUS and its middle is at y = 0 (a flat clearing of CLEARING_RADIUS, hills from there to the rim); the sides
# go down in two bands, soil to SOIL_BOTTOM and stone to STONE_BOTTOM, narrowing as they go
ISLAND_RADIUS = 7.0
ISLAND_RINGS, ISLAND_SEGMENTS = 12, 36
CLEARING_RADIUS, HILLS_FULL_RADIUS = 2.6, 5.0
HILL_AMPLITUDE = 0.3
SOIL_BOTTOM, STONE_BOTTOM = -0.7, -1.6
SOIL_BOTTOM_RADIUS, STONE_BOTTOM_RADIUS = 6.75, 6.2
SOIL_COLOUR, STONE_COLOUR = (0.2, 0.12, 0.07, 1.0), (0.3, 0.29, 0.28, 1.0)
SIDE_ROUGHNESS = 0.95

# The picture of the top covers the square of side 2 * ISLAND_RADIUS once; the path winds from the clearing to the rim along +Z
ISLAND_TEXTURE = 512
MEADOW, MEADOW_DARK, MEADOW_RIM = (104, 150, 70), (74, 120, 52), (52, 92, 44)
PATH_EARTH, PATH_DUST = (170, 140, 98), (196, 170, 128)
PATH_WIDTH, PATH_SWING, PATH_WAVE, PATH_START = 0.5, 1.3, 0.45, 1.0
RIM_DARKENING_WIDTH = 1.2

# The pine: a trunk and three stacked cones, TRUNK_HEIGHT + the last cone's rise is about 3 m
PINE_SIDES = 8
TRUNK_SIDES, TRUNK_RADIUS, TRUNK_HEIGHT = 6, 0.12, 0.8
# (base radius, base height, rise) of each cone from the lowest
PINE_CONES = ((1.0, 0.5, 1.3), (0.8, 1.2, 1.2), (0.55, 1.9, 1.1))
BARK, NEEDLES = (0.17, 0.09, 0.045, 1.0), (0.04, 0.17, 0.08, 1.0)
PINE_ROUGHNESS = 0.9

# The rock: an icosahedron squashed in Y; each vertex has a factor of its own so no two sides alike (no random numbers). The lowest point is
# ROCK_SINK below y = 0 so that a rock on a hill sits in it
ROCK_RADIUS, ROCK_SQUASH, ROCK_SINK = 0.45, 0.65, 0.08
ROCK_FACTORS = (1.0, 0.82, 0.93, 1.12, 0.88, 1.05, 0.79, 1.0, 0.9, 1.15, 0.85, 0.97)
ROCK_COLOUR = (0.2, 0.19, 0.18, 1.0)
ROCK_ROUGHNESS = 0.9


def island_height(x: float, z: float) -> float:
    """The height of the island's top at (x, z): 0 in the clearing, hills of HILL_AMPLITUDE round it."""
    radius = math.hypot(x, z)
    hills = math.sin(x * 0.55) * math.cos(z * 0.7) + 0.5 * math.sin(x * 1.3 + z * 0.9 + 1.0)
    return HILL_AMPLITUDE * hills * smoothstep(CLEARING_RADIUS, HILLS_FULL_RADIUS, radius)


def island_normal(x: float, z: float) -> tuple:
    step = 0.01
    dx = (island_height(x + step, z) - island_height(x - step, z)) / (2.0 * step)
    dz = (island_height(x, z + step) - island_height(x, z - step)) / (2.0 * step)
    return unit((-dx, 1.0, -dz))


def island_texture() -> bytes:
    """The top seen from above: pixel (0, 0) is the corner (-ISLAND_RADIUS, -ISLAND_RADIUS)."""
    def pixel(column: int, row: int) -> tuple:
        x = -ISLAND_RADIUS + 2.0 * ISLAND_RADIUS * (column + 0.5) / ISLAND_TEXTURE
        z = -ISLAND_RADIUS + 2.0 * ISLAND_RADIUS * (row + 0.5) / ISLAND_TEXTURE
        radius = math.hypot(x, z)
        pattern = mottle(x, z) + 0.25 * math.sin(x * 7.1 + z * 5.3)
        meadow = scale(mix(MEADOW_DARK, MEADOW, 0.5 + 0.5 * pattern), 1.0 + 0.3 * island_height(x, z))
        meadow = mix(meadow, MEADOW_RIM, smoothstep(ISLAND_RADIUS - RIM_DARKENING_WIDTH, ISLAND_RADIUS, radius))
        path_centre = PATH_SWING * math.sin(z * PATH_WAVE)
        on_path = (1.0 - smoothstep(PATH_WIDTH * 0.6, PATH_WIDTH, abs(x - path_centre))) * smoothstep(PATH_START - 0.3, PATH_START, z)
        clearing = 1.0 - smoothstep(CLEARING_RADIUS * 0.45, CLEARING_RADIUS * 0.7, radius)
        ground = mix(PATH_EARTH, PATH_DUST, 0.5 + 0.5 * pattern)
        return mix(meadow, ground, max(on_path, 0.8 * clearing))

    return png(ISLAND_TEXTURE, ISLAND_TEXTURE, pixel)


def island_top() -> Primitive:
    """Rings of vertices from the middle to the rim, a UV over the square of the picture; every triangle faces up."""
    positions, normals, uvs = [], [], []
    for ring in range(ISLAND_RINGS + 1):
        radius = ISLAND_RADIUS * ring / ISLAND_RINGS
        for column in range(ISLAND_SEGMENTS):
            turn = 2.0 * math.pi * column / ISLAND_SEGMENTS
            x, z = radius * math.cos(turn), radius * math.sin(turn)
            positions.append((x, island_height(x, z), z))
            normals.append(island_normal(x, z))
            uvs.append(((x + ISLAND_RADIUS) / (2.0 * ISLAND_RADIUS), (z + ISLAND_RADIUS) / (2.0 * ISLAND_RADIUS)))
    indices = []
    for ring in range(ISLAND_RINGS):
        for column in range(ISLAND_SEGMENTS):
            next_column = (column + 1) % ISLAND_SEGMENTS
            a, b = ring * ISLAND_SEGMENTS + column, ring * ISLAND_SEGMENTS + next_column
            d, c = a + ISLAND_SEGMENTS, b + ISLAND_SEGMENTS
            if ring == 0:
                # The middle ring is one point listed ISLAND_SEGMENTS times: its quads are single triangles
                indices += [a, c, d]
            else:
                indices += [a, c, d, a, b, c]
    return Primitive(positions, normals, indices, base.WHITE, uvs, island_texture(), roughness=0.9)


def ring_point(radius: float, turn: float, y: float) -> tuple:
    return (radius * math.cos(turn), y, radius * math.sin(turn))


def outwards(triangles: list, inside: tuple) -> list:
    """The triangles with each one turned to face away from the point `inside` (the inside of a convex piece, or the axis of a round one)."""
    result = []
    for a, b, c in triangles:
        normal = cross(subtract(b, a), subtract(c, a))
        centre = tuple((a[i] + b[i] + c[i]) / 3.0 - inside[i] for i in range(3))
        result.append((a, b, c) if sum(normal[i] * centre[i] for i in range(3)) > 0.0 else (a, c, b))
    return result


def island_sides(bottom_y: float, bottom_radius: float, rim_radius: float, rim_y_of_turn, colour: tuple) -> Primitive:
    """A band of the island's side from the ring at `rim_radius` (heights from `rim_y_of_turn`) to a flat ring at `bottom_y`."""
    triangles = []
    for column in range(ISLAND_SEGMENTS):
        turns = [2.0 * math.pi * (column + step) / ISLAND_SEGMENTS for step in (0, 1)]
        upper = [ring_point(rim_radius, turn, rim_y_of_turn(turn)) for turn in turns]
        lower = [ring_point(bottom_radius, turn, bottom_y) for turn in turns]
        triangles += [(upper[0], upper[1], lower[1]), (upper[0], lower[1], lower[0])]
    return flat(outwards(triangles, (0.0, bottom_y / 2.0, 0.0)), colour)._replace(roughness=SIDE_ROUGHNESS)


def island() -> bytes:
    def rim_height(turn: float) -> float:
        return island_height(ISLAND_RADIUS * math.cos(turn), ISLAND_RADIUS * math.sin(turn))

    soil = island_sides(SOIL_BOTTOM, SOIL_BOTTOM_RADIUS, ISLAND_RADIUS, rim_height, SOIL_COLOUR)
    stone = island_sides(STONE_BOTTOM, STONE_BOTTOM_RADIUS, SOIL_BOTTOM_RADIUS, lambda turn: SOIL_BOTTOM, STONE_COLOUR)
    return glb([island_top(), soil, stone], "island")


def frustum(sides: int, bottom_radius: float, top_radius: float, bottom_y: float, top_y: float, turn_offset: float = 0.0, capped: bool = True) -> list:
    """The triangles of a solid with `sides` sides about Y; a top radius of 0 is a cone. The caps are left out with `capped` false."""
    triangles = []
    inside = (0.0, (bottom_y + top_y) / 2.0, 0.0)
    for side in range(sides):
        turns = [turn_offset + 2.0 * math.pi * (side + step) / sides for step in (0, 1)]
        lower = [ring_point(bottom_radius, turn, bottom_y) for turn in turns]
        upper = [ring_point(top_radius, turn, top_y) for turn in turns]
        if top_radius > 0.0:
            triangles += [(lower[0], lower[1], upper[1]), (lower[0], upper[1], upper[0])]
        else:
            triangles.append((lower[0], lower[1], upper[0]))
        if capped:
            triangles.append(((0.0, bottom_y, 0.0), lower[0], lower[1]))
            if top_radius > 0.0:
                triangles.append(((0.0, top_y, 0.0), upper[0], upper[1]))
    return outwards(triangles, inside)


def box(low: tuple, high: tuple) -> list:
    """The twelve triangles of an axis-aligned box."""
    corners = [(x, y, z) for x in (low[0], high[0]) for y in (low[1], high[1]) for z in (low[2], high[2])]
    faces = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
    triangles = []
    for a, b, c, d in faces:
        triangles += [(corners[a], corners[b], corners[c]), (corners[a], corners[c], corners[d])]
    return outwards(triangles, tuple((low[i] + high[i]) / 2.0 for i in range(3)))


def pine() -> bytes:
    trunk = frustum(TRUNK_SIDES, TRUNK_RADIUS, TRUNK_RADIUS, 0.0, TRUNK_HEIGHT, capped=False)
    needles = []
    for radius, bottom, rise in PINE_CONES:
        needles += frustum(PINE_SIDES, radius, 0.0, bottom, bottom + rise)
    return glb([flat(trunk, BARK)._replace(roughness=PINE_ROUGHNESS), flat(needles, NEEDLES)._replace(roughness=PINE_ROUGHNESS)], "pine")


# The twelve points of an icosahedron (the golden ratio's rectangles) and its twenty faces
GOLDEN = (1.0 + math.sqrt(5.0)) / 2.0
ICOSAHEDRON = [
    (-1, GOLDEN, 0), (1, GOLDEN, 0), (-1, -GOLDEN, 0), (1, -GOLDEN, 0), (0, -1, GOLDEN), (0, 1, GOLDEN),
    (0, -1, -GOLDEN), (0, 1, -GOLDEN), (GOLDEN, 0, -1), (GOLDEN, 0, 1), (-GOLDEN, 0, -1), (-GOLDEN, 0, 1),
]  # fmt: skip
ICOSAHEDRON_FACES = [
    (0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6), (7, 1, 8),
    (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1),
]  # fmt: skip


def rock() -> bytes:
    points = []
    for point, factor in zip(ICOSAHEDRON, ROCK_FACTORS):
        x, y, z = unit(point)
        points.append((ROCK_RADIUS * factor * x, ROCK_RADIUS * factor * y * ROCK_SQUASH, ROCK_RADIUS * factor * z))
    lowest = min(point[1] for point in points)
    points = [(x, y - lowest - ROCK_SINK, z) for x, y, z in points]
    centre = (0.0, ROCK_RADIUS * ROCK_SQUASH - lowest - ROCK_SINK, 0.0)
    triangles = outwards([(points[a], points[b], points[c]) for a, b, c in ICOSAHEDRON_FACES], centre)
    return glb([flat(triangles, ROCK_COLOUR)._replace(roughness=ROCK_ROUGHNESS)], "rock")


def main() -> None:
    folder = HERE / "models"
    for name, model in (
        ("showcase_island", island),
        ("showcase_pine", pine),
        ("showcase_rock", rock),
    ):
        (folder / f"{name}.glb").write_bytes(model())


if __name__ == "__main__":
    main()
