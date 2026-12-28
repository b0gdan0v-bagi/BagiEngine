#!/usr/bin/env python3
"""Writes sample_rig.glb, the animated model of the engine's tests, the seeds of tests/Fuzz/corpus/glb and crowd_figure.glb, the character of
BagiStress's crowd (tools/stress/assets/models), with crowd_figure_lod.glb, the same with levels of detail: the same bytes on every run.

    python3 tests/BECore/ModelData/make_sample_glb.py

The models are the engine's own work, under the engine's licence (LICENSE); nothing in them comes from elsewhere.

A square bar 2 units high stands at the origin, skinned to the joints `root` (y 0) and `tip` (y 1) under the node `armature`, its middle half
blended between them. The node `base` is a plate under it that no joint moves. The clip `bend` turns `tip` by 90 degrees about Z in 1 s;
`sway` moves `root` in steps and `tip` along a cubic spline.

The figure is 1.84 units high, stands on the origin and faces +Z: 20 joints, a box on every joint but `root`, one primitive and one material,
and the looping clips `idle`, `walk` (on the spot) and `wave` (the right arm and the head only, for a layer over another clip). Standard
library only.
"""

from __future__ import annotations

import json
import math
import struct
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent

BYTE, UNSIGNED_BYTE, SHORT, UNSIGNED_SHORT, UNSIGNED_INT, FLOAT = 5120, 5121, 5122, 5123, 5125, 5126
COMPONENT_FORMATS = {BYTE: "b", UNSIGNED_BYTE: "B", SHORT: "h", UNSIGNED_SHORT: "H", UNSIGNED_INT: "I", FLOAT: "f"}
TYPE_SIZES = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
ARRAY_BUFFER, ELEMENT_ARRAY_BUFFER = 34962, 34963

HALF_WIDTH = 0.125
HEIGHT = 2.0
SEGMENTS = 8
JOINT_HEIGHT = 1.0
# The heights between which a vertex of the bar passes from `root` to `tip`
BLEND_FROM, BLEND_TO = 0.5, 1.5
PLATE_HALF_WIDTH = 0.5


class Glb:
    """The document and the binary chunk of one file."""

    def __init__(self) -> None:
        self.binary = bytearray()
        self.document: dict = {"asset": {"version": "2.0", "generator": "BagiEngine make_sample_glb.py"}}

    def add(self, key: str, item: dict) -> int:
        items = self.document.setdefault(key, [])
        items.append(item)
        return len(items) - 1

    def view(self, data: bytes, target: int | None = None, stride: int | None = None) -> int:
        self.binary += bytes(-len(self.binary) % 4)
        view = {"buffer": 0, "byteOffset": len(self.binary), "byteLength": len(data)}
        if target is not None:
            view["target"] = target
        if stride is not None:
            view["byteStride"] = stride
        self.binary += data
        return self.add("bufferViews", view)

    def accessor(self, kind: str, component: int, rows: list, target: int | None = None, bounds: bool = False, normalized: bool = False) -> int:
        """An accessor over a view of its own; a row is a tuple of the components of one element, a number for SCALAR."""
        elements = [row if isinstance(row, (tuple, list)) else (row,) for row in rows]
        element = struct.Struct("<" + COMPONENT_FORMATS[component] * TYPE_SIZES[kind])
        # A vertex attribute is aligned to 4 bytes per element
        padding = bytes(-element.size % 4) if target == ARRAY_BUFFER else b""
        data = b"".join(element.pack(*values) + padding for values in elements)
        view = self.view(data, target, element.size + len(padding) if padding else None)
        accessor = {"bufferView": view, "componentType": component, "count": len(elements), "type": kind}
        if normalized:
            accessor["normalized"] = True
        if bounds:
            accessor["min"] = [min(column) for column in zip(*elements)]
            accessor["max"] = [max(column) for column in zip(*elements)]
        return self.add("accessors", accessor)

    def bytes(self) -> bytes:
        document = dict(self.document)
        if self.binary:
            document["buffers"] = [{"byteLength": len(self.binary)}]
        text = json.dumps(document, separators=(",", ":")).encode("ascii")
        chunks = [(0x4E4F534A, text + b" " * (-len(text) % 4))]
        if self.binary:
            chunks.append((0x004E4942, bytes(self.binary) + bytes(-len(self.binary) % 4)))
        body = b"".join(struct.pack("<II", len(data), kind) + data for kind, data in chunks)
        return struct.pack("<III", 0x46546C67, 2, 12 + len(body)) + body


def png(width: int, height: int, pixel) -> bytes:
    """An RGB image of pixel(x, y). Stored, not compressed: the output of a compressor differs between versions of zlib."""

    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    rows = b"".join(b"\0" + bytes(value for x in range(width) for value in pixel(x, y)) for y in range(height))
    # One final stored block of deflate between the header and the checksum of a zlib stream
    stream = b"\x78\x01\x01" + struct.pack("<HH", len(rows), len(rows) ^ 0xFFFF) + rows + struct.pack(">I", zlib.adler32(rows))
    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", stream) + chunk(b"IEND", b"")


def base_color(x: int, y: int) -> tuple:
    return (226, 124, 44) if (x // 4 + y) % 2 == 0 else (40, 62, 104)


def normal_map(x: int, y: int) -> tuple:
    # Vertical grooves: the normal leans one way, then the other
    return {1: (96, 128, 244), 2: (160, 128, 244)}.get(x % 4, (128, 128, 255))


class Vertices:
    def __init__(self) -> None:
        self.positions: list = []
        self.normals: list = []
        self.uvs: list = []
        self.indices: list = []

    def add(self, position: tuple, normal: tuple, uv: tuple) -> int:
        self.positions.append(position)
        self.normals.append(normal)
        self.uvs.append(uv)
        return len(self.positions) - 1

    def quad(self, a: int, b: int, c: int, d: int) -> None:
        """The corners counter-clockwise seen from the front."""
        self.indices += [a, b, c, a, c, d]


def bar() -> Vertices:
    vertices = Vertices()
    h = HALF_WIDTH
    for normal in ((0.0, 0.0, 1.0), (1.0, 0.0, 0.0), (0.0, 0.0, -1.0), (-1.0, 0.0, 0.0)):
        right = (normal[2], 0.0, -normal[0])
        rings = []
        for ring in range(SEGMENTS + 1):
            y = HEIGHT * ring / SEGMENTS
            v = 1.0 - ring / SEGMENTS
            left_corner = (h * (normal[0] - right[0]), y, h * (normal[2] - right[2]))
            right_corner = (h * (normal[0] + right[0]), y, h * (normal[2] + right[2]))
            rings.append((vertices.add(left_corner, normal, (0.0, v)), vertices.add(right_corner, normal, (1.0, v))))
        for low, high in zip(rings, rings[1:]):
            vertices.quad(low[0], low[1], high[1], high[0])
    uvs = ((0.0, 1.0), (1.0, 1.0), (1.0, 0.0), (0.0, 0.0))
    top = ((-h, HEIGHT, h), (h, HEIGHT, h), (h, HEIGHT, -h), (-h, HEIGHT, -h))
    bottom = ((-h, 0.0, -h), (h, 0.0, -h), (h, 0.0, h), (-h, 0.0, h))
    for corners, normal in ((top, (0.0, 1.0, 0.0)), (bottom, (0.0, -1.0, 0.0))):
        vertices.quad(*(vertices.add(position, normal, uv) for position, uv in zip(corners, uvs)))
    return vertices


def plate() -> Vertices:
    vertices = Vertices()
    h = PLATE_HALF_WIDTH
    corners = ((-h, 0.0, h), (h, 0.0, h), (h, 0.0, -h), (-h, 0.0, -h))
    uvs = ((0.0, 1.0), (1.0, 1.0), (1.0, 0.0), (0.0, 0.0))
    vertices.quad(*(vertices.add(position, (0.0, 1.0, 0.0), uv) for position, uv in zip(corners, uvs)))
    return vertices


def influence(y: float) -> tuple:
    """(joints, weights) of a vertex of the bar at height y; an unused slot names joint 0."""
    tip = min(max((y - BLEND_FROM) / (BLEND_TO - BLEND_FROM), 0.0), 1.0)
    if tip == 0.0:
        return (0, 0, 0, 0), (1.0, 0.0, 0.0, 0.0)
    if tip == 1.0:
        return (1, 0, 0, 0), (1.0, 0.0, 0.0, 0.0)
    return (0, 1, 0, 0), (1.0 - tip, tip, 0.0, 0.0)


def primitive(glb: Glb, vertices: Vertices, material: int) -> dict:
    return {
        "attributes": {
            "POSITION": glb.accessor("VEC3", FLOAT, vertices.positions, ARRAY_BUFFER, bounds=True),
            "NORMAL": glb.accessor("VEC3", FLOAT, vertices.normals, ARRAY_BUFFER),
            "TEXCOORD_0": glb.accessor("VEC2", FLOAT, vertices.uvs, ARRAY_BUFFER),
        },
        "indices": glb.accessor("SCALAR", UNSIGNED_SHORT, vertices.indices, ELEMENT_ARRAY_BUFFER),
        "material": material,
    }


def about_z(degrees: float) -> tuple:
    half = math.radians(degrees) / 2.0
    return (0.0, 0.0, math.sin(half), math.cos(half))


def animation(glb: Glb, name: str, channels: list) -> None:
    """A channel is (node, path, interpolation, times, values)."""
    samplers = []
    targets = []
    for node, path, interpolation, times, values in channels:
        kind = "VEC4" if path == "rotation" else "VEC3"
        samplers.append({"input": glb.accessor("SCALAR", FLOAT, times, bounds=True), "output": glb.accessor(kind, FLOAT, values), "interpolation": interpolation})
        targets.append({"sampler": len(samplers) - 1, "target": {"node": node, "path": path}})
    glb.add("animations", {"name": name, "samplers": samplers, "channels": targets})


def sample_rig() -> bytes:
    glb = Glb()
    for pixel in (base_color, normal_map):
        image = glb.add("images", {"bufferView": glb.view(png(8, 8, pixel)), "mimeType": "image/png"})
        glb.add("textures", {"source": image})
    skin_material = glb.add("materials", {"name": "bar", "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "metallicFactor": 0.0}, "normalTexture": {"index": 1}})
    plate_material = glb.add("materials", {"name": "plate", "pbrMetallicRoughness": {"baseColorFactor": [0.25, 0.25, 0.25, 1.0], "metallicFactor": 0.0}})

    vertices = bar()
    skinned = primitive(glb, vertices, skin_material)
    influences = [influence(position[1]) for position in vertices.positions]
    skinned["attributes"]["JOINTS_0"] = glb.accessor("VEC4", UNSIGNED_BYTE, [joints for joints, _ in influences], ARRAY_BUFFER)
    skinned["attributes"]["WEIGHTS_0"] = glb.accessor("VEC4", FLOAT, [weights for _, weights in influences], ARRAY_BUFFER)
    bar_mesh = glb.add("meshes", {"name": "bar", "primitives": [skinned]})
    plate_mesh = glb.add("meshes", {"name": "plate", "primitives": [primitive(glb, plate(), plate_material)]})

    armature, root, tip, bar_node, base = range(5)
    glb.add("nodes", {"name": "armature", "children": [root]})
    glb.add("nodes", {"name": "root", "children": [tip]})
    glb.add("nodes", {"name": "tip", "translation": [0.0, JOINT_HEIGHT, 0.0]})
    glb.add("nodes", {"name": "bar", "mesh": bar_mesh, "skin": 0})
    glb.add("nodes", {"name": "base", "mesh": plate_mesh})
    glb.document["scenes"] = [{"nodes": [armature, bar_node, base]}]
    glb.document["scene"] = 0

    # Column by column; the bind pose is the rest pose, so a matrix only takes the joint's own place away
    inverse_binds = [(1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, -height, 0.0, 1.0) for height in (0.0, JOINT_HEIGHT)]
    glb.add("skins", {"joints": [root, tip], "inverseBindMatrices": glb.accessor("MAT4", FLOAT, inverse_binds), "skeleton": root})

    animation(glb, "bend", [(tip, "rotation", "LINEAR", [0.0, 1.0], [about_z(0.0), about_z(90.0)])])
    still = (0.0, 0.0, 0.0, 0.0)
    spline = [value for angle in (0.0, -30.0, 0.0) for value in (still, about_z(angle), still)]
    hops = [(0.0, 0.0, 0.0), (0.0, 0.25, 0.0), (0.0, 0.0, 0.0)]
    animation(glb, "sway", [(root, "translation", "STEP", [0.0, 1.0, 2.0], hops), (tip, "rotation", "CUBICSPLINE", [0.0, 1.0, 2.0], spline)])
    return glb.bytes()


def triangle() -> bytes:
    """No normals and no indices: the importer makes both."""
    glb = Glb()
    positions = glb.accessor("VEC3", FLOAT, [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)])
    glb.add("meshes", {"primitives": [{"attributes": {"POSITION": positions}}]})
    glb.add("nodes", {"mesh": 0})
    return glb.bytes()


def interleaved() -> bytes:
    """One strided view with small normalized components, a child listed before its parent, a node given by a matrix, a skin without inverse
    bind matrices and a mesh that a node without a skin shows too."""
    glb = Glb()
    vertex = struct.Struct("<3f2H4B4B")
    corners = (((0.0, 0.0, 0.0), (0, 0)), ((1.0, 0.0, 0.0), (65535, 0)), ((0.0, 1.0, 0.0), (0, 65535)))
    view = glb.view(b"".join(vertex.pack(*position, *uv, 0, 1, 7, 7, 128, 127, 0, 0) for position, uv in corners), ARRAY_BUFFER, vertex.size)

    def member(offset: int, component: int, kind: str, normalized: bool) -> int:
        return glb.add("accessors", {"bufferView": view, "byteOffset": offset, "componentType": component, "count": len(corners), "type": kind, "normalized": normalized})

    attributes = {
        "POSITION": member(0, FLOAT, "VEC3", False),
        "TEXCOORD_0": member(12, UNSIGNED_SHORT, "VEC2", True),
        "JOINTS_0": member(16, UNSIGNED_BYTE, "VEC4", False),
        "WEIGHTS_0": member(20, UNSIGNED_BYTE, "VEC4", True),
    }
    indices = glb.accessor("SCALAR", UNSIGNED_BYTE, [0, 1, 2], ELEMENT_ARRAY_BUFFER)
    glb.add("meshes", {"primitives": [{"attributes": attributes, "indices": indices}, {"attributes": attributes, "mode": 1}]})
    glb.add("nodes", {"name": "child", "translation": [0.0, 1.0, 0.0], "rotation": [0.0, 0.0, 1.0, 1.0], "scale": [2.0, 2.0, 2.0]})
    glb.add("nodes", {"name": "parent", "children": [0]})
    glb.add("nodes", {"mesh": 0, "skin": 0, "matrix": [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 3.0, 0.0, 0.0, 1.0]})
    glb.add("nodes", {"mesh": 0})
    glb.add("skins", {"joints": [1, 0]})
    return glb.bytes()


def clips() -> bytes:
    """Every interpolation, a rotation in normalized shorts, an animation without a name and the channels that are skipped."""
    glb = Glb()
    glb.add("nodes", {"name": "a", "children": [1]})
    glb.add("nodes", {"name": "b"})
    times = glb.accessor("SCALAR", FLOAT, [0.25, 0.5], bounds=True)
    turns = glb.accessor("VEC4", SHORT, [(0, 0, 0, 32767), (0, 23170, 0, 23170)], normalized=True)
    steps = glb.accessor("VEC3", FLOAT, [(0.0, 0.0, 0.0), (1.0, 2.0, 3.0)])
    spline = glb.accessor("VEC3", FLOAT, [(1.0, 1.0, 1.0), (1.0, 1.0, 1.0), (4.0, 0.0, 0.0), (0.0, 4.0, 0.0), (2.0, 2.0, 2.0), (1.0, 1.0, 1.0)])
    samplers = [
        {"input": times, "output": turns},
        {"input": times, "output": steps, "interpolation": "STEP"},
        {"input": times, "output": spline, "interpolation": "CUBICSPLINE"},
    ]
    channels = [
        {"sampler": 0, "target": {"node": 1, "path": "rotation"}},
        {"sampler": 1, "target": {"node": 0, "path": "translation"}},
        {"sampler": 2, "target": {"node": 1, "path": "scale"}},
        {"sampler": 0, "target": {"node": 0, "path": "weights"}},
        {"sampler": 0, "target": {"path": "rotation"}},
    ]
    glb.add("animations", {"samplers": samplers, "channels": channels})
    glb.add("animations", {"name": "empty", "samplers": [], "channels": []})
    return glb.bytes()


def materials() -> bytes:
    """Textures that share an image, an image by uri, one of another format, and every member of a material."""
    glb = Glb()
    glb.add("images", {"bufferView": glb.view(png(2, 2, base_color))})
    glb.add("images", {"uri": "elsewhere.png"})
    glb.add("images", {"bufferView": glb.view(b"neither a PNG nor a JPEG")})
    glb.add("images", {"bufferView": glb.view(b"\xff\xd8\xff\xe0 the start of a JPEG")})
    for source in (0, 0, 1, 2, 3):
        glb.add("textures", {"source": source})
    glb.add("textures", {})
    glb.add("materials", {
        "pbrMetallicRoughness": {"baseColorFactor": [0.5, 2.0, -1.0, 0.5], "baseColorTexture": {"index": 0, "texCoord": 1}},
        "normalTexture": {"index": 1, "scale": 0.5},
        "alphaMode": "MASK",
        "alphaCutoff": 0.25,
        "doubleSided": True,
    })
    for texture in (2, 3, 4, 5):
        glb.add("materials", {"pbrMetallicRoughness": {"baseColorTexture": {"index": texture}}, "alphaMode": "BLEND"})
    return glb.bytes()


def fix_extension_name() -> bytes:
    """A required extension whose name is long and has line breaks: the refusal repeats it."""
    glb = Glb()
    glb.document["extensionsRequired"] = ["EXT\n[Error] not a line of the engine\t\u00e9" + "x" * 300]
    return glb.bytes()


def lod() -> bytes:
    """Levels of detail: listed with and without screen sizes, everything the reader only warns about, and `MSFT_lod` on a material."""
    glb = Glb()
    glb.document["extensionsUsed"] = ["MSFT_lod"]
    glb.document["extensionsRequired"] = ["MSFT_lod"]
    positions = glb.accessor("VEC3", FLOAT, [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)], ARRAY_BUFFER, bounds=True)
    mesh = glb.add("meshes", {"primitives": [{"attributes": {"POSITION": positions}}]})
    glb.add("materials", {"extensions": {"MSFT_lod": {"ids": [0]}}})

    def levels(ids: list) -> dict:
        return {"MSFT_lod": {"ids": ids}}

    glb.add("nodes", {"mesh": mesh, "extensions": levels([1, 2]), "extras": {"MSFT_screencoverage": [0.5, 0.2, 0.01]}})
    glb.add("nodes", {"mesh": mesh})
    glb.add("nodes", {"mesh": mesh, "children": [3]})
    glb.add("nodes", {})
    # A node without a mesh, then a list that does not descend over a level with a transform of its own, then no list
    glb.add("nodes", {"extensions": levels([5])})
    glb.add("nodes", {"mesh": mesh})
    glb.add("nodes", {"mesh": mesh, "extensions": levels([7]), "extras": {"MSFT_screencoverage": [0.1, 0.2]}})
    glb.add("nodes", {"mesh": mesh, "translation": [1.0, 0.0, 0.0]})
    glb.add("nodes", {"mesh": mesh, "extensions": levels([1]), "extras": "not an object"})
    return glb.bytes()


def shared_mesh() -> bytes:
    """Many clips and many nodes naming one mesh, in few bytes: what is counted or sampled node by node and clip by clip is far more than the
    file holds. Levels of detail and a collision part share that mesh too."""
    glb = Glb()
    glb.document["extensionsUsed"] = ["MSFT_lod"]
    attributes = {
        "POSITION": glb.accessor("VEC3", FLOAT, [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)], ARRAY_BUFFER, bounds=True),
        "JOINTS_0": glb.accessor("VEC4", UNSIGNED_BYTE, [(0, 0, 0, 0)] * 3, ARRAY_BUFFER),
        "WEIGHTS_0": glb.accessor("VEC4", FLOAT, [(1.0, 0.0, 0.0, 0.0)] * 3, ARRAY_BUFFER),
    }
    mesh = glb.add("meshes", {"primitives": [{"attributes": attributes}]})
    glb.add("nodes", {"name": "joint"})
    glb.add("nodes", {"name": "levels", "mesh": mesh, "skin": 0, "extensions": {"MSFT_lod": {"ids": [2]}}})
    glb.add("nodes", {"name": "far", "mesh": mesh, "skin": 0})
    glb.add("nodes", {"name": "UCX_part", "mesh": mesh})
    for _ in range(48):
        glb.add("nodes", {"mesh": mesh, "skin": 0})
    glb.add("skins", {"joints": [0]})
    times = glb.accessor("SCALAR", FLOAT, [0.0, 1.0], bounds=True)
    moves = glb.accessor("VEC3", FLOAT, [(0.0, 0.0, 0.0), (0.0, 1.0, 0.0)])
    for _ in range(24):
        samplers = [{"input": times, "output": moves}]
        glb.add("animations", {"samplers": samplers, "channels": [{"sampler": 0, "target": {"node": 0, "path": "translation"}}]})
    return glb.bytes()


# (name, parent, place in the model at rest); a parent stands before its children
FIGURE_JOINTS = [
    ("root", None, (0.0, 0.0, 0.0)),
    ("hips", "root", (0.0, 0.95, 0.0)),
    ("spine", "hips", (0.0, 1.1, 0.0)),
    ("chest", "spine", (0.0, 1.3, 0.0)),
    ("neck", "chest", (0.0, 1.52, 0.0)),
    ("head", "neck", (0.0, 1.6, 0.0)),
] + [
    joint
    for side, x in (("L", 1.0), ("R", -1.0))
    for joint in (
        (f"shoulder.{side}", "chest", (0.12 * x, 1.45, 0.0)),
        (f"upperarm.{side}", f"shoulder.{side}", (0.22 * x, 1.45, 0.0)),
        (f"forearm.{side}", f"upperarm.{side}", (0.22 * x, 1.18, 0.0)),
        (f"hand.{side}", f"forearm.{side}", (0.22 * x, 0.92, 0.0)),
    )
] + [
    joint
    for side, x in (("L", 1.0), ("R", -1.0))
    for joint in (
        (f"thigh.{side}", "hips", (0.095 * x, 0.9, 0.0)),
        (f"shin.{side}", f"thigh.{side}", (0.095 * x, 0.48, 0.0)),
        (f"foot.{side}", f"shin.{side}", (0.095 * x, 0.08, 0.0)),
    )
]
# The columns of the figure's texture, each two pixels wide
SKIN, SHIRT, TROUSERS, SHOES = range(4)
FIGURE_COLORS = ((224, 172, 128), (196, 72, 56), (54, 70, 112), (36, 32, 30))


def figure_boxes() -> list:
    """(joint, low corner, high corner, colour)"""
    boxes = [
        ("hips", (-0.15, 0.88, -0.09), (0.15, 1.08, 0.09), TROUSERS),
        ("spine", (-0.14, 1.08, -0.085), (0.14, 1.28, 0.085), SHIRT),
        ("chest", (-0.17, 1.28, -0.1), (0.17, 1.5, 0.1), SHIRT),
        ("neck", (-0.04, 1.5, -0.04), (0.04, 1.6, 0.04), SKIN),
        ("head", (-0.11, 1.6, -0.11), (0.11, 1.84, 0.11), SKIN),
    ]
    places = {name: place for name, _, place in FIGURE_JOINTS}

    def limb(joint: str, half: float, low: float, high: float, color: int, back: float | None = None, front: float | None = None) -> None:
        x = places[joint][0]
        boxes.append((joint, (x - half, low, -half if back is None else back), (x + half, high, half if front is None else front), color))

    for side, x in (("L", 1.0), ("R", -1.0)):
        low, high = sorted((0.13 * x, 0.23 * x))
        boxes.append((f"shoulder.{side}", (low, 1.41, -0.05), (high, 1.49, 0.05), SHIRT))
        limb(f"upperarm.{side}", 0.05, 1.18, 1.46, SHIRT)
        limb(f"forearm.{side}", 0.042, 0.92, 1.18, SKIN)
        limb(f"hand.{side}", 0.04, 0.8, 0.92, SKIN)
        limb(f"thigh.{side}", 0.07, 0.48, 0.92, TROUSERS)
        limb(f"shin.{side}", 0.055, 0.08, 0.48, TROUSERS)
        limb(f"foot.{side}", 0.06, 0.0, 0.08, SHOES, back=-0.07, front=0.17)
    return boxes


def add_box(vertices: Vertices, low: tuple, high: tuple, uv: tuple) -> None:
    corner = [(high[0] if i & 1 else low[0], high[1] if i & 2 else low[1], high[2] if i & 4 else low[2]) for i in range(8)]
    # Each face counter-clockwise seen from outside
    faces = (
        ((4, 5, 7, 6), (0.0, 0.0, 1.0)),
        ((1, 0, 2, 3), (0.0, 0.0, -1.0)),
        ((5, 1, 3, 7), (1.0, 0.0, 0.0)),
        ((0, 4, 6, 2), (-1.0, 0.0, 0.0)),
        ((6, 7, 3, 2), (0.0, 1.0, 0.0)),
        ((0, 1, 5, 4), (0.0, -1.0, 0.0)),
    )
    for indices, normal in faces:
        vertices.quad(*(vertices.add(corner[i], normal, uv) for i in indices))


def turn(axis: int, degrees: float) -> tuple:
    """The quaternion of a turn about one axis (0 is X)."""
    half = math.radians(degrees) / 2.0
    rotation = [0.0, 0.0, 0.0, math.cos(half)]
    rotation[axis] = math.sin(half)
    return tuple(rotation)


def looping(glb: Glb, name: str, seconds: float, joints: dict, turns: dict, moves: dict | None = None) -> None:
    """A clip of `turns` (joint: (axis, degrees at evenly spaced keys)) and `moves` (joint: (offsets from the rest place at such keys)).
    The first key is repeated at the end, so the clip loops without a jump."""
    channels = []

    def times(keys: int) -> list:
        return [seconds * key / keys for key in range(keys + 1)]

    for joint, (axis, degrees) in turns.items():
        channels.append((joints[joint][0], "rotation", "LINEAR", times(len(degrees)), [turn(axis, angle) for angle in (*degrees, degrees[0])]))
    for joint, offsets in (moves or {}).items():
        node, rest = joints[joint]
        values = [tuple(a + b for a, b in zip(rest, offset)) for offset in (*offsets, offsets[0])]
        channels.append((node, "translation", "LINEAR", times(len(offsets)), values))
    animation(glb, name, channels)


def figure_mid_boxes() -> list:
    """The boxes of the figure's second level of detail: the torso, the head and two boxes a limb."""
    places = {name: place for name, _, place in FIGURE_JOINTS}
    boxes = [("spine", (-0.16, 0.88, -0.095), (0.16, 1.5, 0.095), SHIRT), ("head", (-0.11, 1.54, -0.11), (0.11, 1.84, 0.11), SKIN)]

    def limb(joint: str, half: float, low: float, high: float, color: int) -> None:
        x = places[joint][0]
        boxes.append((joint, (x - half, low, -half), (x + half, high, half), color))

    for side in ("L", "R"):
        limb(f"upperarm.{side}", 0.05, 1.18, 1.47, SHIRT)
        limb(f"forearm.{side}", 0.042, 0.8, 1.18, SKIN)
        limb(f"thigh.{side}", 0.07, 0.48, 0.92, TROUSERS)
        limb(f"shin.{side}", 0.058, 0.0, 0.48, TROUSERS)
    return boxes


def figure_far_boxes() -> list:
    """The boxes of the figure's last level of detail: one above the hips and one below."""
    return [("spine", (-0.18, 0.92, -0.1), (0.18, 1.84, 0.1), SHIRT), ("hips", (-0.14, 0.0, -0.08), (0.14, 0.92, 0.08), TROUSERS)]


# The screen sizes of the figure's levels: at the count of the crowd's benchmarks the near rows show the whole figure and the far ones the
# last level; the last value is 0, so no character is ever dropped
FIGURE_SCREEN_SIZES = (0.016, 0.012, 0.0)


def crowd_figure(levels: bool = False) -> bytes:
    """The character; with `levels`, two lower levels of detail of its body (`MSFT_lod`) on the same skin."""
    glb = Glb()
    image = glb.add("images", {"bufferView": glb.view(png(8, 8, lambda x, y: FIGURE_COLORS[x // 2])), "mimeType": "image/png"})
    glb.add("textures", {"source": image})
    material = glb.add("materials", {"name": "figure", "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "metallicFactor": 0.0}})

    indices_of = {name: index for index, (name, _, _) in enumerate(FIGURE_JOINTS)}

    def body_mesh(name: str, boxes: list) -> int:
        vertices = Vertices()
        influences = []
        for joint, low, high, color in boxes:
            before = len(vertices.positions)
            add_box(vertices, low, high, ((2 * color + 1) / 8.0, 0.5))
            influences += [(indices_of[joint], 0, 0, 0)] * (len(vertices.positions) - before)
        body = primitive(glb, vertices, material)
        body["attributes"]["JOINTS_0"] = glb.accessor("VEC4", UNSIGNED_BYTE, influences, ARRAY_BUFFER)
        body["attributes"]["WEIGHTS_0"] = glb.accessor("VEC4", FLOAT, [(1.0, 0.0, 0.0, 0.0)] * len(influences), ARRAY_BUFFER)
        return glb.add("meshes", {"name": name, "primitives": [body]})

    mesh = body_mesh("body", figure_boxes())

    places = {name: place for name, _, place in FIGURE_JOINTS}
    joints = {}  # name: (node, translation at rest)
    for name, parent, place in FIGURE_JOINTS:
        offset = tuple(a - b for a, b in zip(place, places[parent])) if parent else place
        node = glb.add("nodes", {"name": name, "translation": list(offset)})
        joints[name] = (node, offset)
        if parent:
            glb.document["nodes"][joints[parent][0]].setdefault("children", []).append(node)
    body_node = glb.add("nodes", {"name": "body", "mesh": mesh, "skin": 0})
    if levels:
        lower = [glb.add("nodes", {"name": name, "mesh": body_mesh(name, boxes), "skin": 0}) for name, boxes in (("body_mid", figure_mid_boxes()), ("body_far", figure_far_boxes()))]
        glb.document["extensionsUsed"] = ["MSFT_lod"]
        glb.document["nodes"][body_node].update({"extensions": {"MSFT_lod": {"ids": lower}}, "extras": {"MSFT_screencoverage": list(FIGURE_SCREEN_SIZES)}})
    glb.document["scenes"] = [{"nodes": [joints["root"][0], body_node]}]
    glb.document["scene"] = 0

    inverse_binds = [(1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, -x, -y, -z, 1.0) for _, _, (x, y, z) in FIGURE_JOINTS]
    glb.add("skins", {"joints": [joints[name][0] for name, _, _ in FIGURE_JOINTS], "inverseBindMatrices": glb.accessor("MAT4", FLOAT, inverse_binds), "skeleton": joints["root"][0]})

    x, y, z = 0, 1, 2
    looping(glb, "idle", 2.0, joints, {
        "spine": (x, (0.0, 3.0, 0.0, -1.0)),
        "head": (y, (0.0, 18.0, 0.0, -18.0)),
        "upperarm.L": (z, (4.0, 9.0, 4.0, 3.0)),
        "upperarm.R": (z, (-4.0, -9.0, -4.0, -3.0)),
        "forearm.L": (x, (-8.0, -16.0, -8.0, -4.0)),
        "forearm.R": (x, (-8.0, -16.0, -8.0, -4.0)),
    }, {"chest": ((0.0, 0.0, 0.0), (0.0, 0.012, 0.0), (0.0, 0.0, 0.0), (0.0, -0.006, 0.0))})
    # A turn about X below zero swings what hangs forward
    looping(glb, "walk", 1.0, joints, {
        "thigh.L": (x, (-32.0, 0.0, 28.0, 0.0)),
        "thigh.R": (x, (28.0, 0.0, -32.0, 0.0)),
        "shin.L": (x, (4.0, 8.0, 14.0, 56.0)),
        "shin.R": (x, (14.0, 56.0, 4.0, 8.0)),
        "upperarm.L": (x, (28.0, 0.0, -28.0, 0.0)),
        "upperarm.R": (x, (-28.0, 0.0, 28.0, 0.0)),
        "forearm.L": (x, (-10.0, -18.0, -34.0, -18.0)),
        "forearm.R": (x, (-34.0, -18.0, -10.0, -18.0)),
        "spine": (y, (7.0, 0.0, -7.0, 0.0)),
    }, {"hips": ((0.0, -0.02, 0.0), (0.0, 0.02, 0.0), (0.0, -0.02, 0.0), (0.0, 0.02, 0.0))})
    looping(glb, "wave", 1.0, joints, {
        "upperarm.R": (z, (-122.0, -128.0, -122.0, -116.0)),
        "forearm.R": (z, (-58.0, -28.0, -58.0, -88.0)),
        "head": (z, (8.0, 12.0, 8.0, 4.0)),
    })
    return glb.bytes()


SEEDS = {
    "sample_rig": sample_rig,
    "triangle": triangle,
    "interleaved": interleaved,
    "clips": clips,
    "materials": materials,
    "fix-extension-name": fix_extension_name,
    "lod": lod,
    "shared-mesh": shared_mesh,
}


def main() -> None:
    (HERE / "sample_rig.glb").write_bytes(sample_rig())
    models = HERE.parents[2] / "tools" / "stress" / "assets" / "models"
    models.mkdir(parents=True, exist_ok=True)
    (models / "crowd_figure.glb").write_bytes(crowd_figure())
    (models / "crowd_figure_lod.glb").write_bytes(crowd_figure(levels=True))
    corpus = HERE.parents[1] / "Fuzz" / "corpus" / "glb"
    corpus.mkdir(parents=True, exist_ok=True)
    for name, make in SEEDS.items():
        (corpus / f"{name}.glb").write_bytes(make())


if __name__ == "__main__":
    main()
