#!/usr/bin/env python3
"""Writes physics_gem.glb and physics_floor.glb, the two models of the scene `StressPhysics3D` (tools/stress/assets/models): the same bytes on every run.

    python3 tools/stress/assets/make_physics_models.py

Both models are the engine's own work, under the engine's licence (LICENSE); nothing in them comes from elsewhere. Standard library only.

The gem is a closed octahedron one unit across (a reach of 0.5 on each axis) about the origin, the convex hull of a body: not a cube, so a turn
changes which of its faces and edges touch. The scene scales it to the size of an object.

The floor is a one-sided terrain over the inside of the box of BallField3D.h (24 by 24 metres, x and z from -12 to 12): a grid of 12 by 12 cells whose
height is a gentle wave that lies between FLOOR_LOW and FLOOR_HIGH metres above the plane y = 0, every triangle facing up. FLOOR_HIGH is
kFloorRise3D of BallField3D.h: the scene lays the objects that high above the box's floor, so none starts under the terrain.
"""

from __future__ import annotations

import json
import math
import struct
from pathlib import Path

HERE = Path(__file__).resolve().parent

FLOAT, UNSIGNED_SHORT = 5126, 5123
ARRAY_BUFFER, ELEMENT_ARRAY_BUFFER = 34962, 34963

GEM_REACH = 0.5
HALF_EXTENT = 12.0
CELLS = 12
FLOOR_LOW, FLOOR_HIGH = 0.12, 0.6
# The wave: one period over 12 metres along X and over 8 along Z
WAVE_X, WAVE_Z = 12.0, 8.0


def glb(positions: list, normals: list, indices: list, color: tuple, name: str) -> bytes:
    """One mesh of one primitive with one material, on one node."""
    binary = bytearray()
    views, accessors = [], []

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

    primitive = {
        "attributes": {
            "POSITION": accessor("VEC3", FLOAT, positions, ARRAY_BUFFER, True),
            "NORMAL": accessor("VEC3", FLOAT, normals, ARRAY_BUFFER, False),
        },
        "indices": accessor("SCALAR", UNSIGNED_SHORT, indices, ELEMENT_ARRAY_BUFFER, False),
        "material": 0,
    }
    document = {
        "asset": {"version": "2.0", "generator": "BagiEngine make_physics_models.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"name": name, "mesh": 0}],
        "meshes": [{"name": name, "primitives": [primitive]}],
        "materials": [{"pbrMetallicRoughness": {"baseColorFactor": list(color), "metallicFactor": 0.0, "roughnessFactor": 0.7}}],
        "bufferViews": views,
        "accessors": accessors,
        "buffers": [{"byteLength": len(binary)}],
    }
    text = json.dumps(document, separators=(",", ":")).encode("ascii")
    chunks = [(0x4E4F534A, text + b" " * (-len(text) % 4)), (0x004E4942, bytes(binary) + bytes(-len(binary) % 4))]
    body = b"".join(struct.pack("<II", len(data), kind) + data for kind, data in chunks)
    return struct.pack("<III", 0x46546C67, 2, 12 + len(body)) + body


def gem() -> bytes:
    """Eight triangles, flat shaded, counter-clockwise seen from outside."""
    positions, normals, indices = [], [], []
    for sx in (1, -1):
        for sy in (1, -1):
            for sz in (1, -1):
                x, y, z = (sx * GEM_REACH, 0.0, 0.0), (0.0, sy * GEM_REACH, 0.0), (0.0, 0.0, sz * GEM_REACH)
                # The signs multiply to +1: x, y, z runs counter-clockwise seen from outside; to -1: the other way round
                face = (x, y, z) if sx * sy * sz > 0 else (x, z, y)
                length = math.sqrt(3.0)
                normal = (sx / length, sy / length, sz / length)
                for corner in face:
                    indices.append(len(positions))
                    positions.append(corner)
                    normals.append(normal)
    return glb(positions, normals, indices, (0.35, 0.8, 0.9, 1.0), "gem")


def height(x: float, z: float) -> float:
    wave = 0.5 + 0.5 * math.sin(2.0 * math.pi * x / WAVE_X) * math.cos(2.0 * math.pi * z / WAVE_Z)
    return FLOOR_LOW + (FLOOR_HIGH - FLOOR_LOW) * wave


def slope(x: float, z: float) -> tuple:
    """The normal of the surface at a point, from the gradient of height()."""
    scale = FLOOR_HIGH - FLOOR_LOW
    ax, az = 2.0 * math.pi / WAVE_X, 2.0 * math.pi / WAVE_Z
    dx = scale * 0.5 * ax * math.cos(ax * x) * math.cos(az * z)
    dz = -scale * 0.5 * az * math.sin(ax * x) * math.sin(az * z)
    length = math.sqrt(dx * dx + 1.0 + dz * dz)
    return (-dx / length, 1.0 / length, -dz / length)


def floor() -> bytes:
    side = CELLS + 1
    step = 2.0 * HALF_EXTENT / CELLS
    positions, normals, indices = [], [], []
    for row in range(side):
        for column in range(side):
            x, z = -HALF_EXTENT + column * step, -HALF_EXTENT + row * step
            positions.append((x, height(x, z), z))
            normals.append(slope(x, z))
    for row in range(CELLS):
        for column in range(CELLS):
            a = row * side + column
            b, d = a + 1, a + side
            c = d + 1
            # Corners a (x0, z0), b (x1, z0), c (x1, z1), d (x0, z1): the triangles a d c and a c b face up
            indices += [a, d, c, a, c, b]
    return glb(positions, normals, indices, (0.55, 0.62, 0.45, 1.0), "floor")


def main() -> None:
    folder = HERE / "models"
    (folder / "physics_gem.glb").write_bytes(gem())
    (folder / "physics_floor.glb").write_bytes(floor())


if __name__ == "__main__":
    main()
