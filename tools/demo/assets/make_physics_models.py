#!/usr/bin/env python3
"""Writes demo_crystal.glb and demo_terrain.glb, the two models of the scene `DemoPhysics3D` (tools/demo/assets/models): the same bytes on every run.

    python3 tools/demo/assets/make_physics_models.py

Both models are the engine's own work, under the engine's licence (LICENSE); nothing in them comes from elsewhere. Standard library only.

The crystal is a closed convex solid about one metre tall: a hexagonal prism with a pointed cap on each end, about the origin. Its three primitives (the
two caps and the sides) carry three colours, so a turn of it can be seen. The scene's hull collider takes its points and its picture draws it.

The terrain is a one-sided heightfield over x and z from -HALF_EXTENT to HALF_EXTENT metres: low hills, and a ramp that climbs along -Z to a flat
shelf. Every triangle faces up (Jolt ignores a mesh triangle seen from behind), so the static mesh collider catches what falls on it.
"""

from __future__ import annotations

import json
import math
import struct
from pathlib import Path

HERE = Path(__file__).resolve().parent

FLOAT, UNSIGNED_SHORT = 5126, 5123
ARRAY_BUFFER, ELEMENT_ARRAY_BUFFER = 34962, 34963

CRYSTAL_SIDES = 6
CRYSTAL_RADIUS = 0.3
CRYSTAL_HALF_BODY = 0.25
CRYSTAL_TIP = 0.5

HALF_EXTENT = 6.0
CELLS = 16
HILL_HEIGHT = 0.25
# The ramp climbs from z = RAMP_START to RAMP_END (toward -Z) and ends on a shelf SHELF_HEIGHT above the plain
RAMP_START, RAMP_END = -1.0, -4.0
SHELF_HEIGHT = 1.4


def glb(primitives: list, name: str) -> bytes:
    """One mesh on one node; each primitive is (positions, normals, indices, colour) with its own material."""
    binary = bytearray()
    views, accessors, materials, meshes = [], [], [], []

    def accessor(kind: str, component: int, rows: list, target: int, bounds: bool) -> int:
        fmt = "<" + ("f" if component == FLOAT else "H") * (3 if kind == "VEC3" else 1)
        data = b"".join(struct.pack(fmt, *row) if kind == "VEC3" else struct.pack(fmt, row) for row in rows)
        binary.extend(bytes(-len(binary) % 4))
        views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(data), "target": target})
        binary.extend(data)
        item = {"bufferView": len(views) - 1, "componentType": component, "count": len(rows), "type": kind}
        if bounds:
            item["min"] = [min(column) for column in zip(*rows)]
            item["max"] = [max(column) for column in zip(*rows)]
        accessors.append(item)
        return len(accessors) - 1

    for positions, normals, indices, color in primitives:
        meshes.append(
            {
                "attributes": {
                    "POSITION": accessor("VEC3", FLOAT, positions, ARRAY_BUFFER, True),
                    "NORMAL": accessor("VEC3", FLOAT, normals, ARRAY_BUFFER, False),
                },
                "indices": accessor("SCALAR", UNSIGNED_SHORT, indices, ELEMENT_ARRAY_BUFFER, False),
                "material": len(materials),
            }
        )
        materials.append({"pbrMetallicRoughness": {"baseColorFactor": list(color), "metallicFactor": 0.0, "roughnessFactor": 0.6}})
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


def flat(triangles: list, color: tuple) -> tuple:
    """A primitive of flat-shaded triangles, each listed counter-clockwise seen from outside."""
    positions, normals, indices = [], [], []
    for a, b, c in triangles:
        normal = unit(cross(subtract(b, a), subtract(c, a)))
        for corner in (a, b, c):
            indices.append(len(positions))
            positions.append(corner)
            normals.append(normal)
    return positions, normals, indices, color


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
    return glb([(positions, normals, indices, (0.5, 0.62, 0.38, 1.0))], "terrain")


def main() -> None:
    folder = HERE / "models"
    (folder / "demo_crystal.glb").write_bytes(crystal())
    (folder / "demo_terrain.glb").write_bytes(terrain())


if __name__ == "__main__":
    main()
