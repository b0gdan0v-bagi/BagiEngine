#!/usr/bin/env python3
"""Writes the plant models of the vegetation scenes (tools/stress/assets/models and the copies in tools/demo/assets/models): the same bytes on every run.

    python3 tools/stress/assets/make_vegetation_models.py

The models are the engine's own work, under the engine's licence (LICENSE); nothing in them comes from elsewhere. Standard library only.

Each stands with its foot at the origin (what bends in the wind is the height above it) and carries its pictures, whose alpha cuts the outline of
the leaves (alpha mode MASK, double-sided). The front of a triangle is the side its normal points to: the lit shader turns the normal for the back.

vegetation_grass.glb is a tuft of blades that lean out from the middle. vegetation_flower.glb is three stems with a blossom each and leaves at the
foot. vegetation_tree.glb is a trunk and a crown of leaf cards, with two coarser levels (`MSFT_lod`, `MSFT_screencoverage`) of fewer and larger
cards and of a trunk with fewer sides, so that the fade from level to level can be seen.

A picture is stored uncompressed and a vertex is rounded before it is written: a compressor and a maths library differ between machines. Random
numbers come from random.Random(seed).random() alone, whose sequence Python keeps.
"""

from __future__ import annotations

import json
import math
import random
import struct
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT_DIRECTORIES = (HERE / "models", HERE.parents[1] / "demo" / "assets" / "models")

FLOAT, UNSIGNED_SHORT = 5126, 5123
ARRAY_BUFFER, ELEMENT_ARRAY_BUFFER = 34962, 34963
GLB_MAGIC, GLB_JSON, GLB_BINARY = 0x46546C67, 0x4E4F534A, 0x004E4942
ALPHA_CUTOFF = 0.5
DECIMALS = 5
UP = (0.0, 1.0, 0.0)

# The tree: screen sizes down to which each of its three levels is drawn (Camera3D::ScreenSize), the last never dropped
TREE_SCREEN_SIZES = [0.4, 0.2, 0.0]
CROWN_CENTRE = (0.0, 2.9, 0.0)
CROWN_RADII = (1.25, 1.15, 1.25)
# Per level: sides of the trunk, cards of the crown, side of a card in metres, share of the crown's radii the cards' centres are placed at
TREE_LEVELS = [(8, 56, 0.8, 0.85), (5, 22, 1.15, 0.72), (4, 9, 1.75, 0.55)]
TRUNK_HEIGHT = 2.5
TRUNK_RADII = (0.17, 0.07)

GRASS_BLADES = 9
BLADE_SEGMENTS = 3
FLOWER_STEMS = 3
PETALS = 8


def add(a: tuple, b: tuple) -> tuple:
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def subtract(a: tuple, b: tuple) -> tuple:
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def scaled(a: tuple, factor: float) -> tuple:
    return (a[0] * factor, a[1] * factor, a[2] * factor)


def dot(a: tuple, b: tuple) -> float:
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def cross(a: tuple, b: tuple) -> tuple:
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def normalized(a: tuple) -> tuple:
    return scaled(a, 1.0 / math.sqrt(dot(a, a)))


def heading(angle: float) -> tuple:
    """The level direction at `angle` radians about +Y."""
    return (math.cos(angle), 0.0, math.sin(angle))


class Primitive:
    """The vertices and triangles of one material of a mesh."""

    def __init__(self, material: int) -> None:
        self.material = material
        self.positions: list = []
        self.normals: list = []
        self.uvs: list = []
        self.indices: list = []

    def vertex(self, position: tuple, normal: tuple, uv: tuple) -> int:
        self.positions.append(tuple(round(value, DECIMALS) for value in position))
        self.normals.append(tuple(round(value, DECIMALS) for value in normalized(normal)))
        self.uvs.append(tuple(round(value, DECIMALS) for value in uv))
        return len(self.positions) - 1

    def triangle(self, a: int, b: int, c: int) -> None:
        """Wound so that its front is the side the normals of its corners point to."""
        face = cross(subtract(self.positions[b], self.positions[a]), subtract(self.positions[c], self.positions[a]))
        towards = add(add(self.normals[a], self.normals[b]), self.normals[c])
        self.indices.extend((a, b, c) if dot(face, towards) >= 0.0 else (a, c, b))

    def quad(self, a: int, b: int, c: int, d: int) -> None:
        """Two triangles of four corners given around the edge."""
        self.triangle(a, b, c)
        self.triangle(a, c, d)


def png(width: int, height: int, pixel) -> bytes:
    """An 8-bit RGBA PNG of `pixel(x, y)` -> (r, g, b, a), 0 to 255 (rounded and clamped here), in one stored block of deflate."""
    rows = bytearray()
    for y in range(height):
        rows.append(0)  # the filter of the row
        for x in range(width):
            rows.extend(min(max(int(round(channel)), 0), 255) for channel in pixel(x, y))

    def chunk(name: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))

    stream = b"\x78\x01\x01" + struct.pack("<HH", len(rows), len(rows) ^ 0xFFFF) + bytes(rows) + struct.pack(">I", zlib.adler32(bytes(rows)))
    header = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", stream) + chunk(b"IEND", b"")


def mix(a: tuple, b: tuple, amount: float) -> tuple:
    return tuple(a[i] + (b[i] - a[i]) * amount for i in range(len(a)))


def cut(colour: tuple, inside: bool) -> tuple:
    """Transparent texels keep the colour, so that a filtered edge has no dark rim."""
    return (*colour, 255 if inside else 0)


def blade_picture() -> bytes:
    """A blade from its foot (the bottom row) to a pointed tip, with a pale middle vein."""
    width, height = 16, 64

    def pixel(x: int, y: int) -> tuple:
        along = 1.0 - (y + 0.5) / height
        across = abs((x + 0.5) / width * 2.0 - 1.0)
        colour = mix((54.0, 92.0, 30.0), (152.0, 188.0, 70.0), along)
        if across < 0.14:
            colour = mix(colour, (190.0, 214.0, 110.0), 0.5)
        return cut(colour, across <= min(1.0, (1.0 - along) / 0.4 + 0.08))

    return png(width, height, pixel)


def flower_picture() -> bytes:
    """Left half: the blossom seen from above, petals about a yellow eye. Right half: a leaf that lies from the bottom row to the top."""
    side = 32

    def pixel(x: int, y: int) -> tuple:
        if x < side:
            u, v = (x + 0.5) / side * 2.0 - 1.0, (y + 0.5) / side * 2.0 - 1.0
            distance = math.hypot(u, v)
            if distance < 0.26:
                return (244, 196, 44, 255)
            petal = abs(math.cos(math.atan2(v, u) * PETALS * 0.5))
            colour = mix((168.0, 62.0, 148.0), (238.0, 154.0, 218.0), min(distance, 1.0))
            return cut(colour, distance <= 0.55 + 0.43 * math.sqrt(petal))
        u, along = (x - side + 0.5) / side * 2.0 - 1.0, 1.0 - (y + 0.5) / side
        colour = mix((62.0, 108.0, 36.0), (112.0, 156.0, 54.0), along)
        if abs(u) < 0.08:
            colour = mix(colour, (170.0, 196.0, 96.0), 0.6)
        return cut(colour, abs(u) <= 0.95 * math.sin(math.pi * min(max(along * 0.92 + 0.04, 0.0), 1.0)))

    return png(side * 2, side, pixel)


def bark_picture() -> bytes:
    width, height = 16, 32
    source = random.Random(31)
    streaks = [source.random() for _ in range(width)]
    grain = [source.random() for _ in range(width * height)]

    def pixel(x: int, y: int) -> tuple:
        shade = 0.7 + 0.35 * streaks[x] + 0.2 * grain[y * width + x]
        return (*scaled((100.0, 76.0, 52.0), shade), 255)

    return png(width, height, pixel)


def leaf_cluster_picture() -> bytes:
    """Many small leaves in a rough disc, the gaps between them transparent."""
    side = 64
    source = random.Random(47)
    tones = [(58.0, 104.0, 34.0), (84.0, 132.0, 42.0), (116.0, 158.0, 56.0)]
    leaves = []
    for i in range(70):
        angle, reach = source.random() * 2.0 * math.pi, math.sqrt(source.random()) * 25.0
        turn = source.random() * math.pi
        leaves.append((32.0 + math.cos(angle) * reach, 32.0 + math.sin(angle) * reach, math.cos(turn), math.sin(turn), tones[i % len(tones)]))

    def pixel(x: int, y: int) -> tuple:
        # The leaf written last lies on top
        for cx, cy, cosine, sine, tone in reversed(leaves):
            dx, dy = x + 0.5 - cx, y + 0.5 - cy
            long, short = dx * cosine + dy * sine, dy * cosine - dx * sine
            if (long / 6.5) ** 2 + (short / 3.5) ** 2 <= 1.0:
                return (*scaled(tone, 1.15 if short > 0.0 else 0.92), 255)
        return (84, 132, 42, 0)

    return png(side, side, pixel)


def grass() -> list:
    source = random.Random(7)
    blades = Primitive(0)
    for blade in range(GRASS_BLADES):
        out = heading((blade + source.random() * 0.7) * 2.0 * math.pi / GRASS_BLADES)
        side = (-out[2], 0.0, out[0])
        foot = scaled(out, 0.02 + 0.09 * source.random())
        height = 0.26 + 0.2 * source.random()
        lean = 0.15 + 0.45 * source.random()
        half = 0.016 + 0.008 * source.random()
        rows = []
        for segment in range(BLADE_SEGMENTS + 1):
            t = segment / BLADE_SEGMENTS
            centre = add(add(foot, scaled(out, lean * height * t * t)), scaled(UP, height * t * (1.0 - 0.25 * lean * t)))
            # Across the tangent of the curve, towards the upper side of the blade
            rise, run = height * (1.0 - 0.5 * lean * t), 2.0 * lean * height * t
            normal = add(scaled(out, -rise), scaled(UP, run))
            width = half * (1.0 - 0.35 * t)
            rows.append(
                (
                    blades.vertex(add(centre, scaled(side, -width)), normal, (0.0, 1.0 - t)),
                    blades.vertex(add(centre, scaled(side, width)), normal, (1.0, 1.0 - t)),
                )
            )
        for (left, right), (next_left, next_right) in zip(rows, rows[1:]):
            blades.quad(left, right, next_right, next_left)
    return [blades]


def card(primitive: Primitive, corners: list, normals: list, uv_box: tuple) -> None:
    """A quad of `corners` given bottom left, bottom right, top right, top left, showing the rectangle (u0, v0, u1, v1) of the picture, v0 at the top."""
    u0, v0, u1, v1 = uv_box
    uvs = [(u0, v1), (u1, v1), (u1, v0), (u0, v0)]
    primitive.quad(*(primitive.vertex(corner, normal, uv) for corner, normal, uv in zip(corners, normals, uvs)))


def flower() -> list:
    source = random.Random(11)
    parts = Primitive(0)
    stem_box = (0.73, 0.4, 0.77, 0.7)  # the middle of the leaf, opaque all over
    for stem in range(FLOWER_STEMS):
        out = heading((stem + 0.3 + source.random() * 0.4) * 2.0 * math.pi / FLOWER_STEMS)
        foot = scaled(out, 0.02)
        height = 0.27 + 0.09 * stem + 0.04 * source.random()
        top = add(add(foot, scaled(out, 0.05 + 0.03 * source.random())), scaled(UP, height))
        for axis in ((1.0, 0.0, 0.0), (0.0, 0.0, 1.0)):
            facing = cross(axis, UP)
            corners = [add(foot, scaled(axis, -0.007)), add(foot, scaled(axis, 0.007)), add(top, scaled(axis, 0.006)), add(top, scaled(axis, -0.006))]
            card(parts, corners, [facing] * 4, stem_box)

        # A shallow cup of petals that leans out, so that it shows from the side too
        tilt = normalized(add(UP, scaled(out, 0.45)))
        along = normalized(cross(tilt, cross(out, tilt)))
        across = cross(tilt, along)
        radius = 0.062 + 0.012 * source.random()
        centre = parts.vertex(top, tilt, (0.25, 0.5))
        rim = []
        for petal in range(PETALS):
            angle = petal * 2.0 * math.pi / PETALS
            direction = add(scaled(along, math.cos(angle)), scaled(across, math.sin(angle)))
            position = add(add(top, scaled(direction, radius)), scaled(tilt, 0.022))
            normal = subtract(tilt, scaled(direction, 0.35))
            rim.append(parts.vertex(position, normal, (0.25 + 0.24 * math.cos(angle), 0.5 + 0.48 * math.sin(angle))))
        for petal in range(PETALS):
            parts.triangle(centre, rim[petal], rim[(petal + 1) % PETALS])

    for leaf in range(5):
        out = heading((leaf + source.random() * 0.6) * 2.0 * math.pi / 5)
        side = (-out[2], 0.0, out[0])
        length = 0.13 + 0.07 * source.random()
        tip = add(scaled(out, length), scaled(UP, length * 0.7))
        normal = add(scaled(out, -0.7), UP)
        corners = [scaled(side, -0.012), scaled(side, 0.012), add(tip, scaled(side, 0.035)), add(tip, scaled(side, -0.035))]
        card(parts, corners, [normal] * 4, (0.5, 0.0, 1.0, 1.0))
    return [parts]


def trunk(primitive: Primitive, sides: int) -> None:
    foot_radius, top_radius = TRUNK_RADII
    ring = []
    for i in range(sides + 1):
        out = heading(i * 2.0 * math.pi / sides)
        u = i / sides
        ring.append(
            (
                primitive.vertex(scaled(out, foot_radius), out, (u, 1.0)),
                primitive.vertex(add(scaled(out, top_radius), scaled(UP, TRUNK_HEIGHT)), out, (u, 0.0)),
            )
        )
    for (low, high), (next_low, next_high) in zip(ring, ring[1:]):
        primitive.quad(low, next_low, next_high, high)


def crown(primitive: Primitive, cards: int, side: float, reach: float) -> None:
    source = random.Random(1000 + cards)
    golden_angle = math.pi * (3.0 - math.sqrt(5.0))
    for i in range(cards):
        # Spread evenly over the sphere (a Fibonacci lattice), then pulled in by a random share
        y = 1.0 - 2.0 * (i + 0.5) / cards
        level = math.sqrt(1.0 - y * y)
        direction = (math.cos(i * golden_angle) * level, y, math.sin(i * golden_angle) * level)
        depth = reach * (0.7 + 0.3 * source.random())
        centre = tuple(CROWN_CENTRE[k] + direction[k] * CROWN_RADII[k] * depth for k in range(3))
        jitter = (source.random() - 0.5, source.random() - 0.5, source.random() - 0.5)
        facing = normalized(add(direction, scaled(jitter, 0.8)))
        first = normalized(cross(facing, UP if abs(facing[1]) < 0.9 else (1.0, 0.0, 0.0)))
        second = cross(facing, first)
        roll = source.random() * 2.0 * math.pi
        right = add(scaled(first, math.cos(roll)), scaled(second, math.sin(roll)))
        up = cross(facing, right)
        half = side * 0.5 * (0.85 + 0.3 * source.random())
        corners = [add(centre, add(scaled(right, x * half), scaled(up, z * half))) for x, z in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
        # Out of the middle of the crown, so that the crown is lit as one round body and not card by card
        normals = [add(normalized(subtract(corner, CROWN_CENTRE)), add(facing, scaled(UP, 0.3))) for corner in corners]
        card(primitive, corners, normals, (0.0, 0.0, 1.0, 1.0))


def tree_level(sides: int, cards: int, side: float, reach: float) -> list:
    bark, foliage = Primitive(0), Primitive(1)
    trunk(bark, sides)
    crown(foliage, cards, side, reach)
    return [bark, foliage]


def material(name: str, texture: int, leaves: bool) -> dict:
    made = {"name": name, "pbrMetallicRoughness": {"baseColorTexture": {"index": texture}, "metallicFactor": 0.0, "roughnessFactor": 1.0}}
    if leaves:
        made.update({"alphaMode": "MASK", "alphaCutoff": ALPHA_CUTOFF, "doubleSided": True})
    return made


def glb(name: str, levels: list, materials: list, pictures: list, screen_sizes: list | None = None) -> bytes:
    """One node and mesh per level, level 0 first; the further ones are named by `MSFT_lod` of the first. Texture i is picture i."""
    binary = bytearray()
    views, accessors, meshes, images = [], [], [], []

    def view(data: bytes, target: int | None) -> int:
        binary.extend(bytes(-len(binary) % 4))
        made = {"buffer": 0, "byteOffset": len(binary), "byteLength": len(data)}
        if target is not None:
            made["target"] = target
        views.append(made)
        binary.extend(data)
        return len(views) - 1

    def accessor(kind: str, component: int, rows: list, target: int, bounds: bool = False) -> int:
        flat = rows if kind == "SCALAR" else [value for row in rows for value in row]
        data = struct.pack(f"<{len(flat)}{'f' if component == FLOAT else 'H'}", *flat)
        made = {"bufferView": view(data, target), "componentType": component, "count": len(rows), "type": kind}
        if bounds:
            made["min"] = [min(column) for column in zip(*rows)]
            made["max"] = [max(column) for column in zip(*rows)]
        accessors.append(made)
        return len(accessors) - 1

    for index, level in enumerate(levels):
        primitives = []
        for primitive in level:
            attributes = {
                "POSITION": accessor("VEC3", FLOAT, primitive.positions, ARRAY_BUFFER, True),
                "NORMAL": accessor("VEC3", FLOAT, primitive.normals, ARRAY_BUFFER),
                "TEXCOORD_0": accessor("VEC2", FLOAT, primitive.uvs, ARRAY_BUFFER),
            }
            indices = accessor("SCALAR", UNSIGNED_SHORT, primitive.indices, ELEMENT_ARRAY_BUFFER)
            primitives.append({"attributes": attributes, "indices": indices, "material": primitive.material})
        meshes.append({"name": f"{name}_{index}", "primitives": primitives})
    for picture in pictures:
        images.append({"bufferView": view(picture, None), "mimeType": "image/png"})

    nodes = [{"name": mesh["name"], "mesh": index} for index, mesh in enumerate(meshes)]
    document = {
        "asset": {"version": "2.0", "generator": "make_vegetation_models.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": nodes,
        "meshes": meshes,
        "materials": materials,
        "images": images,
        "textures": [{"source": index} for index in range(len(images))],
        "accessors": accessors,
        "bufferViews": views,
        "buffers": [{"byteLength": 0}],
    }
    if len(levels) > 1:
        document["extensionsUsed"] = ["MSFT_lod"]
        nodes[0]["extensions"] = {"MSFT_lod": {"ids": list(range(1, len(levels)))}}
        nodes[0]["extras"] = {"MSFT_screencoverage": screen_sizes}

    binary.extend(bytes(-len(binary) % 4))
    document["buffers"][0]["byteLength"] = len(binary)
    text = json.dumps(document, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    body = struct.pack("<II", len(text), GLB_JSON) + text + struct.pack("<II", len(binary), GLB_BINARY) + bytes(binary)
    return struct.pack("<III", GLB_MAGIC, 2, 12 + len(body)) + body


def models() -> dict:
    return {
        "vegetation_grass.glb": glb("grass", [grass()], [material("blades", 0, True)], [blade_picture()]),
        "vegetation_flower.glb": glb("flower", [flower()], [material("flower", 0, True)], [flower_picture()]),
        "vegetation_tree.glb": glb(
            "tree",
            [tree_level(*level) for level in TREE_LEVELS],
            [material("bark", 0, False), material("leaves", 1, True)],
            [bark_picture(), leaf_cluster_picture()],
            TREE_SCREEN_SIZES,
        ),
    }


def main() -> None:
    for name, data in models().items():
        for directory in OUT_DIRECTORIES:
            (directory / name).write_bytes(data)
            print(f"wrote {directory / name} ({len(data)} bytes)")


if __name__ == "__main__":
    main()
