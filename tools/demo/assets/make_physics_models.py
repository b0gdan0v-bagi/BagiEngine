#!/usr/bin/env python3
"""Writes the models and textures of the scene `DemoPhysics3D` (tools/demo/assets/models, tools/demo/assets/textures): the same bytes on every run.

    python3 tools/demo/assets/make_physics_models.py

The models are the engine's own work, under the engine's licence (LICENSE); nothing in them comes from elsewhere. Standard library only.

The crystal is a closed convex solid about one metre tall: a hexagonal prism with a pointed cap on each end, about the origin. Its three primitives (the
two caps and the sides) carry three colours, so a turn of it can be seen. The scene's hull collider takes its points and its picture draws it.

The terrain is a one-sided heightfield over x and z from -HALF_EXTENT to HALF_EXTENT metres: low hills, and a ramp that climbs along -Z to a flat
shelf. Every triangle faces up (Jolt ignores a mesh triangle seen from behind), so the static mesh collider catches what falls on it. It carries its
picture, drawn from height(): grass on the plain, bare earth from the ramp up, a pale band at the ramp's two edges; the texture coordinates cover the
whole field once and its sampler clamps, so no line of the opposite edge shows at a border; the PNG is embedded in the .glb.

The ball is a UV sphere and the pill a capsule along Y (two hemispheres joined by a cylinder), both about the origin with smooth normals and texture
coordinates. These are the pictures of the scene's sphere and capsule colliders (the engine has no capsule shape to draw), whose sizes
BALL_RADIUS, PILL_RADIUS and PILL_LENGTH repeat (nodes/DemoBall3D.xml, DemoPill3D.xml). The ball's four panels are an embedded texture, the pill's
body and caps are two flat materials.

demo_crate.png and demo_wall.png are plain PNGs for the Box meshes of the crate and the four walls (textures/); a Box has one texture square per face. A
PNG here is written by png() from the standard library, so it is small and repeats byte for byte on a machine with the same zlib.
"""

from __future__ import annotations

import json
import math
import struct
import zlib
from pathlib import Path
from typing import NamedTuple

HERE = Path(__file__).resolve().parent

FLOAT, UNSIGNED_SHORT = 5126, 5123
ARRAY_BUFFER, ELEMENT_ARRAY_BUFFER = 34962, 34963
CLAMP_TO_EDGE = 33071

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
PILL_BODY_COLOUR = (0.25, 0.75, 0.4, 1.0)
PILL_CAP_COLOUR = (0.93, 0.93, 0.97, 1.0)
WHITE = (1.0, 1.0, 1.0, 1.0)

# Colours of the textures are 0 to 255; a texture's size is in pixels
BALL_PANELS = 4
BALL_TEXTURE = (256, 128)
BALL_ORANGE, BALL_CREAM, BALL_SEAM, BALL_POLE = (240, 128, 40), (248, 234, 205), (120, 56, 24), (176, 80, 28)
BALL_SEAM_WIDTH, BALL_POLE_CAP = 0.012, 0.07

TERRAIN_TEXTURE = 512
# A fine grain over the mottle (its strength, then radians per metre along x and z), how much the grass lightens per metre of height, the
# grain of the earth and how far the ramp's edge band goes toward its colour
TERRAIN_GRAIN_STRENGTH, TERRAIN_GRAIN_X, TERRAIN_GRAIN_Z = 0.25, 7.1, 5.3
GRASS_HEIGHT_LIGHT = 0.35
EARTH_GRAIN_STRENGTH = 0.05
EDGE_BAND_STRENGTH = 0.6
GRASS, GRASS_DARK = (98, 142, 72), (70, 112, 54)
EARTH, EARTH_DARK, EARTH_EDGE = (152, 114, 78), (122, 90, 60), (200, 172, 130)

CRATE_TEXTURE = 128
CRATE_PLANKS = 4
CRATE_FRAME = 14
CRATE_WOOD, CRATE_WOOD_DARK, CRATE_FRAME_WOOD, CRATE_GAP = (176, 128, 78), (150, 106, 62), (128, 88, 52), (82, 54, 30)
CRATE_GAP_WIDTH = 1.5
# The planks take their tones from this row of block_tone(), spread this far between the two woods
CRATE_TONE_ROW, CRATE_TONE_SPREAD = 7, 0.35
# Wood grain: a wave along the board (radians per pixel) that a slower wave across bends (radians per pixel, then by how many radians). Each
# plank shifts its bend and has a second, finer ripple of its own
CRATE_FRAME_GRAIN, CRATE_FRAME_BEND, CRATE_FRAME_BEND_BY = 0.45, 0.15, 2.0
CRATE_PLANK_GRAIN, CRATE_PLANK_BEND, CRATE_PLANK_BEND_BY = 0.35, 0.11, 2.5
CRATE_PLANK_SHIFT = 2.0
CRATE_PLANK_RIPPLE, CRATE_PLANK_RIPPLE_STRENGTH = 0.9, 0.5
CRATE_FRAME_CONTRAST, CRATE_PLANK_CONTRAST = 0.05, 0.04

# One face of a wall is 13 by 4 m, so a block of 64 by 20 pixels is 3.25 by 1 m
WALL_TEXTURE = (256, 80)
WALL_BLOCK = (64, 20)
WALL_SLATE, WALL_JOINT = (92, 102, 136), (72, 80, 110)
WALL_TONE_SPREAD = 0.07
# Uneven stone inside a block: how strong, and how much mottle() is stretched over the pixels
WALL_MOTTLE_STRENGTH, WALL_MOTTLE_SCALE = 0.03, 0.1

# Below this squared cross product a triangle has no area
DEGENERATE_AREA = 1e-18

HALF_EXTENT = 6.0
CELLS = 16
HILL_HEIGHT = 0.25
# The ramp climbs from z = RAMP_START to RAMP_END (toward -Z) and ends on a shelf SHELF_HEIGHT above the plain
RAMP_START, RAMP_END = -1.0, -4.0
SHELF_HEIGHT = 1.4
# The earth takes over between these two z (metres), and a pale band of this half width runs along each edge of the ramp
EARTH_FROM, EARTH_TO = RAMP_START + 0.5, RAMP_START - 1.0
EDGE_BAND = 0.18


class Primitive(NamedTuple):
    """One mesh primitive with its own material; `uvs` (one (u, v) per vertex, (0, 0) at the top left of a texture) and a PNG `image` that the
    material shows as its base colour (times `colour`) are written only when given. `emissive` (r, g, b, 0 to 1) is the colour the surface gives off, also
    written only when given; `metallic` and `roughness` are the material's factors, which a PNG `roughness_map` (roughness in green, metalness in blue)
    multiplies texel by texel. A `clamped` image does not repeat past its edges, which a glTF texture does unless its sampler says otherwise."""

    positions: list
    normals: list
    indices: list
    colour: tuple
    uvs: list | None = None
    image: bytes | None = None
    metallic: float = 0.0
    roughness: float = 0.6
    emissive: tuple | None = None
    clamped: bool = False
    roughness_map: bytes | None = None


def png(width: int, height: int, pixel, channels: int = 3) -> bytes:
    """An 8-bit PNG of `pixel(x, y)` -> (r, g, b), or (r, g, b, a) with `channels` 4, 0 to 255 (rounded and clamped here).

    Each row takes the filter of the three simple ones (none, sub, up) that leaves the smallest bytes; the level of zlib is fixed.
    """
    rows = []
    for y in range(height):
        rows.append(bytes(min(max(int(round(channel)), 0), 255) for x in range(width) for channel in pixel(x, y)))

    def signed_sum(row: bytes) -> int:
        return sum(abs(value - 256 if value > 127 else value) for value in row)

    raw = bytearray()
    previous = bytes(width * channels)
    for row in rows:
        sub = bytes((row[i] - (row[i - channels] if i >= channels else 0)) & 255 for i in range(len(row)))
        up = bytes((row[i] - previous[i]) & 255 for i in range(len(row)))
        kind, best = min(((0, row), (1, sub), (2, up)), key=lambda candidate: signed_sum(candidate[1]))
        raw.append(kind)
        raw.extend(best)
        previous = row

    def chunk(name: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))

    header = struct.pack(">IIBBBBB", width, height, 8, 2 if channels == 3 else 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")


def mix(a: tuple, b: tuple, amount: float) -> tuple:
    return tuple(a[i] + (b[i] - a[i]) * amount for i in range(3))


def scale(colour: tuple, factor: float) -> tuple:
    return tuple(channel * factor for channel in colour)


def mottle(x: float, y: float) -> float:
    """A smooth pattern between -1 and 1 that never repeats within a few metres, from three sines of different frequency and direction."""
    return 0.5 * math.sin(x * 1.3 + y * 0.7) + 0.3 * math.sin(x * 2.9 - y * 2.1 + 1.3) + 0.2 * math.sin(x * 5.3 + y * 4.1 + 2.0)


def block_tone(column: int, row: int) -> float:
    """A fixed pseudo-random number between -1 and 1 for a block, from integers alone (no random module)."""
    return ((column * 73856093 ^ row * 19349663) % 1000) / 500.0 - 1.0


ACCESSOR_WIDTH = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}


def glb(primitives: list, name: str, script: str = "make_physics_models.py") -> bytes:
    """One mesh on one node, one primitive per material."""
    binary = bytearray()
    views, accessors, materials, meshes, textures, images, samplers = [], [], [], [], [], [], []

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

    def texture(image: bytes, clamped: bool) -> dict:
        binary.extend(bytes(-len(binary) % 4))
        views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(image)})
        binary.extend(image)
        images.append({"bufferView": len(views) - 1, "mimeType": "image/png"})
        item = {"source": len(images) - 1}
        if clamped:
            item["sampler"] = len(samplers)
            samplers.append({"wrapS": CLAMP_TO_EDGE, "wrapT": CLAMP_TO_EDGE})
        textures.append(item)
        return {"index": len(textures) - 1}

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
        pbr = {"baseColorFactor": list(primitive.colour), "metallicFactor": primitive.metallic, "roughnessFactor": primitive.roughness}
        if primitive.image is not None:
            pbr["baseColorTexture"] = texture(primitive.image, primitive.clamped)
        if primitive.roughness_map is not None:
            pbr["metallicRoughnessTexture"] = texture(primitive.roughness_map, primitive.clamped)
        material = {"pbrMetallicRoughness": pbr}
        if primitive.emissive is not None:
            material["emissiveFactor"] = list(primitive.emissive)
        materials.append(material)
    document = {
        "asset": {"version": "2.0", "generator": f"BagiEngine {script}"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"name": name, "mesh": 0}],
        "meshes": [{"name": name, "primitives": meshes}],
        "materials": materials,
        "bufferViews": views,
        "accessors": accessors,
        "buffers": [{"byteLength": len(binary)}],
    }
    if images:
        document["images"], document["textures"] = images, textures
    if samplers:
        document["samplers"] = samplers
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


def surface(rows: list, ranges: list, colour: tuple, image: bytes | None = None) -> Primitive:
    """The bands of `rows` for each (first, last) of `ranges` as one primitive, every triangle counter-clockwise seen from outside.

    A ring of radius 0 (a pole) makes one of the two triangles of its quads a point, which is left out.
    """
    positions, normals, uvs, indices = [], [], [], []
    width = len(rows[0])
    for first, last in ranges:
        base = len(positions)
        for row in rows[first : last + 1]:
            for position, normal, uv in row:
                positions.append(position)
                normals.append(normal)
                uvs.append(uv)
        for ring in range(last - first):
            for column in range(width - 1):
                a = base + ring * width + column
                b, d = a + 1, a + width
                c = d + 1
                for triangle in ((a, b, c), (a, c, d)):
                    corners = [positions[index] for index in triangle]
                    if sum(value * value for value in cross(subtract(corners[1], corners[0]), subtract(corners[2], corners[0]))) > DEGENERATE_AREA:
                        indices += triangle
    return Primitive(positions, normals, indices, colour, uvs, image)


def ball_texture() -> bytes:
    """Four panels of orange and cream in longitude, thin seams between them, a darker cap on each pole: a roll can be followed by the eye."""
    width, height = BALL_TEXTURE
    panel = 1.0 / BALL_PANELS

    def pixel(x: int, y: int) -> tuple:
        u, v = (x + 0.5) / width, (y + 0.5) / height
        if min(v, 1.0 - v) < BALL_POLE_CAP:
            return BALL_POLE
        distance_to_seam = abs((u + panel / 2.0) % panel - panel / 2.0)
        if distance_to_seam < BALL_SEAM_WIDTH:
            return BALL_SEAM
        return BALL_ORANGE if int(u / panel) % 2 == 0 else BALL_CREAM

    return png(width, height, pixel)


def ball() -> bytes:
    rings = [(math.pi * index / BALL_RINGS, 0.0, index / BALL_RINGS) for index in range(BALL_RINGS + 1)]
    rows = ring_grid(rings, BALL_RADIUS, BALL_SEGMENTS)
    return glb([surface(rows, [(0, BALL_RINGS)], WHITE, ball_texture())], "ball")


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
    body = surface(rows, [(PILL_RINGS, PILL_RINGS + 1)], PILL_BODY_COLOUR)
    caps = surface(rows, [(0, PILL_RINGS), (PILL_RINGS + 1, len(rows) - 1)], PILL_CAP_COLOUR)
    return glb([body, caps], "pill")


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


def terrain_texture() -> bytes:
    """The terrain seen from above over x and z from -HALF_EXTENT to HALF_EXTENT: pixel (0, 0) is the corner (-HALF_EXTENT, -HALF_EXTENT)."""
    def pixel(column: int, row: int) -> tuple:
        x = -HALF_EXTENT + 2.0 * HALF_EXTENT * (column + 0.5) / TERRAIN_TEXTURE
        z = -HALF_EXTENT + 2.0 * HALF_EXTENT * (row + 0.5) / TERRAIN_TEXTURE
        pattern = mottle(x, z) + TERRAIN_GRAIN_STRENGTH * math.sin(x * TERRAIN_GRAIN_X + z * TERRAIN_GRAIN_Z)
        grass = scale(mix(GRASS_DARK, GRASS, 0.5 + 0.5 * pattern), 1.0 + GRASS_HEIGHT_LIGHT * (height(x, z) - 0.5 * HILL_HEIGHT))
        earth = scale(mix(EARTH_DARK, EARTH, 0.5 + 0.5 * pattern), 1.0 + EARTH_GRAIN_STRENGTH * pattern)
        ground = mix(grass, earth, smoothstep(EARTH_FROM, EARTH_TO, z))
        band = math.exp(-(((z - RAMP_START) / EDGE_BAND) ** 2)) + math.exp(-(((z - RAMP_END) / EDGE_BAND) ** 2))
        return mix(ground, EARTH_EDGE, EDGE_BAND_STRENGTH * min(band, 1.0))

    return png(TERRAIN_TEXTURE, TERRAIN_TEXTURE, pixel)


def terrain() -> bytes:
    side = CELLS + 1
    cell = 2.0 * HALF_EXTENT / CELLS
    positions, normals, indices, uvs = [], [], [], []
    for row in range(side):
        for column in range(side):
            x, z = -HALF_EXTENT + column * cell, -HALF_EXTENT + row * cell
            positions.append((x, height(x, z), z))
            normals.append(normal_at(x, z))
            uvs.append(((x + HALF_EXTENT) / (2.0 * HALF_EXTENT), (z + HALF_EXTENT) / (2.0 * HALF_EXTENT)))
    for row in range(CELLS):
        for column in range(CELLS):
            a = row * side + column
            b, d = a + 1, a + side
            c = d + 1
            # Corners a (x0, z0), b (x1, z0), c (x1, z1), d (x0, z1): the triangles a d c and a c b face up
            indices += [a, d, c, a, c, b]
    return glb([Primitive(positions, normals, indices, WHITE, uvs, terrain_texture(), clamped=True)], "terrain")


def crate_texture() -> bytes:
    """Horizontal planks inside a darker frame, a dark gap between planks, a grain along them."""
    size = CRATE_TEXTURE
    plank = (size - 2 * CRATE_FRAME) / CRATE_PLANKS

    def pixel(x: int, y: int) -> tuple:
        if min(x, y, size - 1 - x, size - 1 - y) < CRATE_FRAME:
            along, across = (y, x) if min(x, size - 1 - x) < CRATE_FRAME else (x, y)
            grain = math.sin(along * CRATE_FRAME_GRAIN + math.sin(across * CRATE_FRAME_BEND) * CRATE_FRAME_BEND_BY)
            return scale(CRATE_FRAME_WOOD, 1.0 + CRATE_FRAME_CONTRAST * grain)
        inside = y - CRATE_FRAME
        if inside % plank < CRATE_GAP_WIDTH:
            return CRATE_GAP
        index = int(inside // plank)
        bend = math.sin(x * CRATE_PLANK_BEND + index * CRATE_PLANK_SHIFT) * CRATE_PLANK_BEND_BY
        grain = math.sin(y * CRATE_PLANK_GRAIN + bend) + CRATE_PLANK_RIPPLE_STRENGTH * math.sin(y * CRATE_PLANK_RIPPLE + index)
        tone = 0.5 + CRATE_TONE_SPREAD * block_tone(index, CRATE_TONE_ROW)
        return scale(mix(CRATE_WOOD_DARK, CRATE_WOOD, tone), 1.0 + CRATE_PLANK_CONTRAST * grain)

    return png(size, size, pixel)


def wall_texture() -> bytes:
    """Courses of slate blocks, every other course shifted by half a block, a faint joint between them and a tone of its own for each block."""
    width, height = WALL_TEXTURE
    block_width, block_height = WALL_BLOCK

    def pixel(x: int, y: int) -> tuple:
        course = y // block_height
        shifted = x + (block_width // 2 if course % 2 else 0)
        column = shifted // block_width
        if y % block_height == 0 or shifted % block_width == 0:
            return WALL_JOINT
        tone = 1.0 + WALL_TONE_SPREAD * block_tone(column, course) + WALL_MOTTLE_STRENGTH * mottle(x * WALL_MOTTLE_SCALE, y * WALL_MOTTLE_SCALE)
        return scale(WALL_SLATE, tone)

    return png(width, height, pixel)


def main() -> None:
    textures = HERE / "textures"
    (textures / "demo_crate.png").write_bytes(crate_texture())
    (textures / "demo_wall.png").write_bytes(wall_texture())
    folder = HERE / "models"
    (folder / "demo_crystal.glb").write_bytes(crystal())
    (folder / "demo_terrain.glb").write_bytes(terrain())
    (folder / "demo_ball.glb").write_bytes(ball())
    (folder / "demo_pill.glb").write_bytes(pill())


if __name__ == "__main__":
    main()
