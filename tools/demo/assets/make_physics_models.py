#!/usr/bin/env python3
"""Writes demo_crystal.glb, demo_terrain.glb, demo_ball.glb and demo_pill.glb, the models of the scene `DemoPhysics3D` (tools/demo/assets/models):
the same bytes on every run.

    python3 tools/demo/assets/make_physics_models.py

The models are the engine's own work, under the engine's licence (LICENSE); nothing in them comes from elsewhere. Standard library only.

The crystal is a closed convex solid about one metre tall: a hexagonal prism with a pointed cap on each end, about the origin. Its three primitives (the
two caps and the sides) carry three colours, so a turn of it can be seen. The scene's hull collider takes its points and its picture draws it.

The terrain is a one-sided heightfield over x and z from -HALF_EXTENT to HALF_EXTENT metres: low hills, and a ramp that climbs along -Z to a flat
shelf. Every triangle faces up (Jolt ignores a mesh triangle seen from behind), so the static mesh collider catches what falls on it.

The ball is a UV sphere and the pill a capsule along Y (two hemispheres joined by a cylinder), both about the origin with smooth normals and texture
coordinates. The engine has no sphere or capsule shape to draw, so these are the pictures of the scene's sphere and capsule colliders, whose sizes
BALL_RADIUS, PILL_RADIUS and PILL_LENGTH repeat (nodes/DemoBall3D.xml, DemoPill3D.xml).
"""

from __future__ import annotations

import json
import math
import struct
from pathlib import Path
from typing import NamedTuple

HERE = Path(__file__).resolve().parent

FLOAT, UNSIGNED_SHORT = 5126, 5123
ARRAY_BUFFER, ELEMENT_ARRAY_BUFFER = 34962, 34963

CRYSTAL_SIDES = 6
CRYSTAL_RADIUS = 0.3
CRYSTAL_HALF_BODY = 0.25
CRYSTAL_TIP = 0.5

# A UV sphere of the radius of the ball's SphereColliderComponent, in BALL_RINGS bands of BALL_SEGMENTS quads
BALL_RADIUS = 0.35
BALL_SEGMENTS, BALL_RINGS = 24, 16

# A capsule along Y of the size of the pill's CapsuleColliderComponent: PILL_LENGTH from end to end, so the cylinder is the length less two radii.
# Each hemisphere has PILL_RINGS bands of PILL_SEGMENTS quads
PILL_RADIUS, PILL_LENGTH = 0.25, 1.0
PILL_SEGMENTS, PILL_RINGS = 24, 6
BALL_COLOUR = (1.0, 0.55, 0.15, 1.0)
PILL_COLOUR = (0.35, 0.85, 0.45, 1.0)
# Below this squared cross product a triangle has no area
DEGENERATE_AREA = 1e-18

HALF_EXTENT = 6.0
CELLS = 16
HILL_HEIGHT = 0.25
# The ramp climbs from z = RAMP_START to RAMP_END (toward -Z) and ends on a shelf SHELF_HEIGHT above the plain
RAMP_START, RAMP_END = -1.0, -4.0
SHELF_HEIGHT = 1.4


class Primitive(NamedTuple):
    """One mesh primitive with its own material; `uvs` (one (u, v) per vertex, (0, 0) at the top left of a texture) are written only when given."""

    positions: list
    normals: list
    indices: list
    colour: tuple
    uvs: list | None = None


ACCESSOR_WIDTH = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}


def glb(primitives: list, name: str) -> bytes:
    """One mesh on one node, one primitive per material."""
    binary = bytearray()
    views, accessors, materials, meshes = [], [], [], []

    def accessor(kind: str, component: int, rows: list, target: int, bounds: bool) -> int:
        width = ACCESSOR_WIDTH[kind]
        fmt = "<" + ("f" if component == FLOAT else "H") * width
        data = b"".join(struct.pack(fmt, *row) if width > 1 else struct.pack(fmt, row) for row in rows)
        binary.extend(bytes(-len(binary) % 4))
        views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(data), "target": target})
        binary.extend(data)
        item = {"bufferView": len(views) - 1, "componentType": component, "count": len(rows), "type": kind}
        if bounds:
            item["min"] = [min(column) for column in zip(*rows)]
            item["max"] = [max(column) for column in zip(*rows)]
        accessors.append(item)
        return len(accessors) - 1

    for primitive in primitives:
        attributes = {
            "POSITION": accessor("VEC3", FLOAT, primitive.positions, ARRAY_BUFFER, True),
            "NORMAL": accessor("VEC3", FLOAT, primitive.normals, ARRAY_BUFFER, False),
        }
        if primitive.uvs is not None:
            attributes["TEXCOORD_0"] = accessor("VEC2", FLOAT, primitive.uvs, ARRAY_BUFFER, False)
        meshes.append(
            {
                "attributes": attributes,
                "indices": accessor("SCALAR", UNSIGNED_SHORT, primitive.indices, ELEMENT_ARRAY_BUFFER, False),
                "material": len(materials),
            }
        )
        materials.append({"pbrMetallicRoughness": {"baseColorFactor": list(primitive.colour), "metallicFactor": 0.0, "roughnessFactor": 0.6}})
    document = {
        "asset": {"version": "2.0", "generator": "BagiEngine make_physics_models.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"name": name, "mesh": 0}],
        "meshes": [{"name": name, "primitives": meshes}],
        "materials": materials,
        "bufferViews": views,
        "accessors": accessors,
        "buffers": [{"byteLength": len(binary)}],
    }
    text = json.dumps(document, separators=(",", ":")).encode("ascii")
    chunks = [(0x4E4F534A, text + b" " * (-len(text) % 4)), (0x004E4942, bytes(binary) + bytes(-len(binary) % 4))]
    body = b"".join(struct.pack("<II", len(data), kind) + data for kind, data in chunks)
    return struct.pack("<III", 0x46546C67, 2, 12 + len(body)) + body


def subtract(a: tuple, b: tuple) -> tuple:
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def cross(a: tuple, b: tuple) -> tuple:
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def unit(v: tuple) -> tuple:
    length = math.sqrt(sum(c * c for c in v))
    return (v[0] / length, v[1] / length, v[2] / length)


def flat(triangles: list, color: tuple) -> Primitive:
    """A primitive of flat-shaded triangles, each listed counter-clockwise seen from outside."""
    positions, normals, indices = [], [], []
    for a, b, c in triangles:
        normal = unit(cross(subtract(b, a), subtract(c, a)))
        for corner in (a, b, c):
            indices.append(len(positions))
            positions.append(corner)
            normals.append(normal)
    return Primitive(positions, normals, indices, color)


def crystal() -> bytes:
    ring = []
    for index in range(CRYSTAL_SIDES):
        angle = 2.0 * math.pi * index / CRYSTAL_SIDES
        ring.append((CRYSTAL_RADIUS * math.cos(angle), CRYSTAL_RADIUS * math.sin(angle)))
    top, bottom = (0.0, CRYSTAL_TIP, 0.0), (0.0, -CRYSTAL_TIP, 0.0)
    sides, upper, lower = [], [], []
    for index in range(CRYSTAL_SIDES):
        (x0, z0), (x1, z1) = ring[index], ring[(index + 1) % CRYSTAL_SIDES]
        a, b = (x0, CRYSTAL_HALF_BODY, z0), (x1, CRYSTAL_HALF_BODY, z1)
        c, d = (x1, -CRYSTAL_HALF_BODY, z1), (x0, -CRYSTAL_HALF_BODY, z0)
        sides += [(a, b, c), (a, c, d)]
        upper.append((top, b, a))
        lower.append((bottom, d, c))
    return glb([flat(upper, (0.9, 0.35, 0.55, 1.0)), flat(sides, (0.45, 0.35, 0.9, 1.0)), flat(lower, (0.3, 0.8, 0.85, 1.0))], "crystal")


def ring_grid(rings: list, radius: float, segments: int) -> list:
    """Rows of vertices (position, normal, uv) of a surface of revolution around Y, one row per ring of (polar angle, height, v).

    The normal is that of the sphere of `radius` at the polar angle, whatever the height, so a ring pushed up or down
    (the halves of a capsule) leaves the surface smooth. A row has `segments + 1` vertices: the seam is listed twice for its two u.
    """
    rows = []
    for polar, height_of_ring, v in rings:
        row = []
        for column in range(segments + 1):
            turn = 2.0 * math.pi * column / segments
            normal = (math.sin(polar) * math.cos(turn), math.cos(polar), math.sin(polar) * math.sin(turn))
            position = (radius * normal[0], radius * normal[1] + height_of_ring, radius * normal[2])
            row.append((position, normal, (column / segments, v)))
        rows.append(row)
    return rows


def surface(rows: list, first: int, last: int, colour: tuple) -> Primitive:
    """The band of `rows[first]` to `rows[last]` as one primitive, every triangle counter-clockwise seen from outside.

    A ring of radius 0 (a pole) makes one of the two triangles of its quads a point, which is left out.
    """
    positions, normals, uvs, indices = [], [], [], []
    for row in rows[first : last + 1]:
        for position, normal, uv in row:
            positions.append(position)
            normals.append(normal)
            uvs.append(uv)
    width = len(rows[0])
    for ring in range(last - first):
        for column in range(width - 1):
            a = ring * width + column
            b, d = a + 1, a + width
            c = d + 1
            for triangle in ((a, b, c), (a, c, d)):
                corners = [positions[index] for index in triangle]
                if sum(value * value for value in cross(subtract(corners[1], corners[0]), subtract(corners[2], corners[0]))) > DEGENERATE_AREA:
                    indices += triangle
    return Primitive(positions, normals, indices, colour, uvs)


def ball() -> bytes:
    rings = [(math.pi * index / BALL_RINGS, 0.0, index / BALL_RINGS) for index in range(BALL_RINGS + 1)]
    rows = ring_grid(rings, BALL_RADIUS, BALL_SEGMENTS)
    return glb([surface(rows, 0, BALL_RINGS, BALL_COLOUR)], "ball")


def pill_rows() -> list:
    """The capsule's rings from the top pole to the bottom one: the equator of each hemisphere is a ring of its own, the cylinder is the band between."""
    half_cylinder = PILL_LENGTH / 2.0 - PILL_RADIUS
    arc = math.pi / 2.0 * PILL_RADIUS
    total = 2.0 * arc + 2.0 * half_cylinder
    quarter = [math.pi / 2.0 * index / PILL_RINGS for index in range(PILL_RINGS + 1)]
    upper = [(polar, half_cylinder, polar / (math.pi / 2.0) * arc / total) for polar in quarter]
    lower = [(math.pi / 2.0 + polar, -half_cylinder, (arc + 2.0 * half_cylinder + polar / (math.pi / 2.0) * arc) / total) for polar in quarter]
    return ring_grid(upper + lower, PILL_RADIUS, PILL_SEGMENTS)


def pill() -> bytes:
    rows = pill_rows()
    return glb([surface(rows, 0, len(rows) - 1, PILL_COLOUR)], "pill")


def smoothstep(edge0: float, edge1: float, value: float) -> float:
    t = min(max((value - edge0) / (edge1 - edge0), 0.0), 1.0)
    return t * t * (3.0 - 2.0 * t)


def height(x: float, z: float) -> float:
    hills = HILL_HEIGHT * (0.5 + 0.5 * math.sin(x * 0.9) * math.cos(z * 1.1))
    return hills + SHELF_HEIGHT * smoothstep(RAMP_START, RAMP_END, z)


def normal_at(x: float, z: float) -> tuple:
    step = 0.01
    dx = (height(x + step, z) - height(x - step, z)) / (2.0 * step)
    dz = (height(x, z + step) - height(x, z - step)) / (2.0 * step)
    return unit((-dx, 1.0, -dz))


def terrain() -> bytes:
    side = CELLS + 1
    cell = 2.0 * HALF_EXTENT / CELLS
    positions, normals, indices = [], [], []
    for row in range(side):
        for column in range(side):
            x, z = -HALF_EXTENT + column * cell, -HALF_EXTENT + row * cell
            positions.append((x, height(x, z), z))
            normals.append(normal_at(x, z))
    for row in range(CELLS):
        for column in range(CELLS):
            a = row * side + column
            b, d = a + 1, a + side
            c = d + 1
            # Corners a (x0, z0), b (x1, z0), c (x1, z1), d (x0, z1): the triangles a d c and a c b face up
            indices += [a, d, c, a, c, b]
    return glb([Primitive(positions, normals, indices, (0.5, 0.62, 0.38, 1.0))], "terrain")


def main() -> None:
    folder = HERE / "models"
    (folder / "demo_crystal.glb").write_bytes(crystal())
    (folder / "demo_terrain.glb").write_bytes(terrain())
    (folder / "demo_ball.glb").write_bytes(ball())
    (folder / "demo_pill.glb").write_bytes(pill())


if __name__ == "__main__":
    main()
