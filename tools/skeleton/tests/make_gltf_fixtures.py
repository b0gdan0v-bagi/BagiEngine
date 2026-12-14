#!/usr/bin/env python3
"""Builds the `.glb` files of the importer's tests and writes the committed fixtures, the same bytes on every run.

    python3 tools/skeleton/tests/make_gltf_fixtures.py

The models are the engine's own work, under the engine's licence (LICENSE); nothing in them comes from elsewhere. Nothing here uses the
importer's maths, so the numbers a test works out hold the importer to a second opinion.
"""

import json
import math
import struct
import zlib
from pathlib import Path

FIXTURES_DIR = Path(__file__).resolve().parent / "fixtures"

BYTE, UNSIGNED_BYTE, SHORT, UNSIGNED_SHORT, UNSIGNED_INT, FLOAT = 5120, 5121, 5122, 5123, 5125, 5126
COMPONENT_FORMATS = {BYTE: "b", UNSIGNED_BYTE: "B", SHORT: "h", UNSIGNED_SHORT: "H", UNSIGNED_INT: "I", FLOAT: "f"}
TYPE_SIZES = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
JSON_CHUNK, BINARY_CHUNK = 0x4E4F534A, 0x004E4942


class Glb:
    """The document and the binary chunk of one file."""

    def __init__(self):
        self.binary = bytearray()
        self.document: dict = {"asset": {"version": "2.0"}}

    def add(self, key: str, item: dict) -> int:
        items = self.document.setdefault(key, [])
        items.append(item)
        return len(items) - 1

    def view(self, data: bytes, stride: int | None = None) -> int:
        self.binary += bytes(-len(self.binary) % 4)
        view = {"buffer": 0, "byteOffset": len(self.binary), "byteLength": len(data)}
        if stride is not None:
            view["byteStride"] = stride
        self.binary += data
        return self.add("bufferViews", view)

    def accessor(self, kind: str, component: int, rows: list, *, normalized: bool = False, stride: int | None = None) -> int:
        """An accessor over a view of its own; a row is a tuple of the components of one element, a number for SCALAR."""
        element = struct.Struct("<" + COMPONENT_FORMATS[component] * TYPE_SIZES[kind])
        padding = bytes(stride - element.size) if stride is not None else b""
        data = b"".join(element.pack(*(row if isinstance(row, (tuple, list)) else (row,))) + padding for row in rows)
        accessor = {"bufferView": self.view(data, stride), "componentType": component, "count": len(rows), "type": kind}
        if normalized:
            accessor["normalized"] = True
        return self.add("accessors", accessor)

    def bytes(self) -> bytes:
        document = dict(self.document)
        if self.binary:
            document.setdefault("buffers", [{"byteLength": len(self.binary)}])
        return pack(json.dumps(document, separators=(",", ":")).encode("ascii"), bytes(self.binary))


def pack(document: bytes, binary: bytes = b"") -> bytes:
    """A `.glb` of the text of its JSON chunk and its binary chunk."""
    chunks = [(JSON_CHUNK, document + b" " * (-len(document) % 4))]
    if binary:
        chunks.append((BINARY_CHUNK, binary + bytes(-len(binary) % 4)))
    body = b"".join(struct.pack("<II", len(data), kind) + data for kind, data in chunks)
    return struct.pack("<4sII", b"glTF", 2, 12 + len(body)) + body


def png() -> bytes:
    """A white pixel, the same bytes with any zlib: its deflate stream is one stored block written by hand."""

    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    row = b"\x00\xff\xff\xff\xff"
    stream = b"\x78\x01\x01" + struct.pack("<HH", len(row), len(row) ^ 0xFFFF) + row + struct.pack(">I", zlib.adler32(row))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 6, 0, 0, 0)) + chunk(b"IDAT", stream) + chunk(b"IEND", b"")


def textured(glb: Glb, image: str, factor: tuple) -> int:
    """A material of an embedded picture named `image` and a base colour factor."""
    source = glb.add("images", {"name": image, "mimeType": "image/png", "bufferView": glb.view(png())})
    surface = {"baseColorTexture": {"index": glb.add("textures", {"source": source})}, "baseColorFactor": list(factor)}
    return glb.add("materials", {"pbrMetallicRoughness": surface})


def rectangle(glb: Glb, half_x: float, half_y: float) -> dict:
    """A flat unskinned quad about the origin of its node, the whole of a sprite."""
    corners = [(-half_x, -half_y, 0.0), (half_x, -half_y, 0.0), (half_x, half_y, 0.0), (-half_x, half_y, 0.0)]
    return primitive(glb, corners, [(0.0, 1.0), (1.0, 1.0), (1.0, 0.0), (0.0, 0.0)], [0, 1, 2, 0, 2, 3])


def turned_point(quaternion: tuple, point: tuple) -> tuple:
    return tuple(sum(row[k] * value for k, value in enumerate(point)) for row in matrix(rotation=quaternion)[:3])


# Node values go into the JSON as text: rounded, so that a last-bit difference of a platform's sine changes no byte
JSON_DECIMALS = 9


def about(axis: int, degrees: float) -> tuple:
    """The quaternion (x, y, z, w) of a turn about one axis (0 X, 1 Y, 2 Z)."""
    half = math.radians(degrees) / 2.0
    return (*(math.sin(half) if at == axis else 0.0 for at in range(3)), math.cos(half))


def turned(*quaternions: tuple) -> tuple:
    """The product of quaternions: the last one turns first."""
    x, y, z, w = 0.0, 0.0, 0.0, 1.0
    for a, b, c, d in quaternions:
        x, y, z, w = w * a + x * d + y * c - z * b, w * b - x * c + y * d + z * a, w * c + x * b - y * a + z * d, w * d - x * a - y * b - z * c
    return (x, y, z, w)


def conjugate(quaternion: tuple) -> tuple:
    x, y, z, w = quaternion
    return (-x, -y, -z, w)


def matrix(translation=(0.0, 0.0, 0.0), rotation=(0.0, 0.0, 0.0, 1.0), scale=(1.0, 1.0, 1.0)) -> list:
    """The rows of the 4x4 transform of a translation, rotation and scale."""
    x, y, z, w = rotation
    turn = (
        (1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)),
        (2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)),
        (2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)),
    )
    return [[turn[row][column] * scale[column] for column in range(3)] + [translation[row]] for row in range(3)] + [[0.0, 0.0, 0.0, 1.0]]


def product(*matrices: list) -> list:
    result = matrix()
    for other in matrices:
        result = [[sum(result[row][k] * other[k][column] for k in range(4)) for column in range(4)] for row in range(4)]
    return result


def columns(value: list) -> tuple:
    """A matrix as glTF writes it."""
    return tuple(value[row][column] for column in range(4) for row in range(4))


def node(name: str, translation=None, rotation=None, scale=None, **members) -> dict:
    values = {"translation": translation, "rotation": rotation, "scale": scale}
    return {"name": name} | {key: [round(number, JSON_DECIMALS) for number in value] for key, value in values.items() if value is not None} | members


def primitive(glb: Glb, positions: list, uvs: list, indices: list, joints: list | None = None, weights: list | None = None) -> dict:
    attributes = {
        "POSITION": glb.accessor("VEC3", FLOAT, positions),
        "NORMAL": glb.accessor("VEC3", FLOAT, [(0.0, 0.0, 1.0)] * len(positions)),
        "TEXCOORD_0": glb.accessor("VEC2", FLOAT, uvs),
    }
    if joints is not None:
        attributes["JOINTS_0"] = glb.accessor("VEC4", UNSIGNED_BYTE, joints)
        attributes["WEIGHTS_0"] = glb.accessor("VEC4", FLOAT, weights)
    return {"attributes": attributes, "indices": glb.accessor("SCALAR", UNSIGNED_SHORT, indices)}


# `gltf_rig`: an armature turned, scaled and lifted out of the plane; a chain of three bones, each rolled about its own axis; a strip
# skinned to it and a quad parented to its last bone. Around them: a second skin of the strip, a hidden alternative of the quad on another
# bone and a quad that lies behind the strip though the file lists it later. Angles are degrees about Z, counter-clockwise, 0 along +Y.
ARMATURE_TRANSLATION, ARMATURE_TURN, ARMATURE_SCALE = (0.2, 0.4, 0.1), 30.0, 0.5
ROOT_HEAD = (0.3, 0.2, 0.0)  # in the armature
# name: (heading in the armature at bind, roll, length)
BONES = {"root": (10.0, 35.0, 1.0), "mid": (40.0, 120.0, 0.8), "tip": (-15.0, -70.0, 0.6)}
# At rest `mid` is turned further and stretched along its axis
REST_TURN, REST_STRETCH = 25.0, 1.5
HALF_STRIP = 0.2
HAND_HALF = (0.2, 0.1)
# A material factor is linear; as sRGB it is (188, 124, 255, 204) of 255
HAND_FACTOR = (0.5, 0.2, 1.0, 0.8)


def along(heading: float, distance: float, side: float = 0.0) -> tuple:
    """The vector `distance` along a heading and `side` to its left."""
    angle = math.radians(heading)
    return (-distance * math.sin(angle) - side * math.cos(angle), distance * math.cos(angle) - side * math.sin(angle), 0.0)


def rig_heads() -> dict:
    """Where each bone of `gltf_rig` starts at bind, in the armature."""
    heads, at = {}, ROOT_HEAD
    for name, (heading, _, length) in BONES.items():
        heads[name] = at
        at = tuple(a + b for a, b in zip(at, along(heading, length)))
    return heads


def in_the_mesh(point: tuple) -> tuple:
    """A point of the armature in the space of the skinned mesh: that of the world at bind."""
    armature = matrix(ARMATURE_TRANSLATION, about(2, ARMATURE_TURN), (ARMATURE_SCALE,) * 3)
    return tuple(sum(row[k] * value for k, value in enumerate((*point, 1.0))) for row in armature[:3])


def rig() -> bytes:
    glb = Glb()
    heads = rig_heads()
    orientation = {name: turned(about(2, heading), about(1, roll)) for name, (heading, roll, _) in BONES.items()}

    # From the mesh to the joint: the inverse of armature * head * orientation
    scale = (1.0 / ARMATURE_SCALE,) * 3
    unarmature = product(matrix(scale=scale), matrix(rotation=about(2, -ARMATURE_TURN)), matrix(tuple(-value for value in ARMATURE_TRANSLATION)))
    inverse_bind = {
        name: product(matrix(rotation=conjugate(orientation[name])), matrix(tuple(-value for value in heads[name])), unarmature) for name in BONES
    }

    # The strip: two vertices across the root's head, two across mid's, two across tip's
    positions, uvs = [], []
    for row, (heading, head) in enumerate((BONES[name][0], heads[name]) for name in ("root", "mid", "tip")):
        for u, side in enumerate((HALF_STRIP, -HALF_STRIP)):
            positions.append(in_the_mesh(tuple(a + b for a, b in zip(head, along(heading, 0.0, side)))))
            uvs.append((float(u), 1.0 - row / 2.0))
    # The joints of the skin are not in parents-first order: 0 tip, 1 root, 2 mid
    joints = [(1, 0, 0, 0)] * 2 + [(1, 2, 0, 0)] * 2 + [(2, 0, 0, 0)] * 2
    weights = [(1.0, 0.0, 0.0, 0.0)] * 2 + [(0.25, 0.75, 0.0, 0.0)] * 4
    strip = primitive(glb, positions, uvs, [0, 1, 3, 0, 3, 2, 2, 3, 5, 2, 5, 4], joints, weights)

    hand_quad = rectangle(glb, *HAND_HALF) | {"material": textured(glb, "glove", HAND_FACTOR)}
    body_mesh = glb.add("meshes", {"name": "body", "primitives": [strip]})
    hand_mesh = glb.add("meshes", {"name": "hand", "primitives": [hand_quad]})
    badge_mesh = glb.add("meshes", {"name": "badge", "primitives": [rectangle(glb, 0.1, 0.1)]})
    fist_mesh = glb.add("meshes", {"name": "fist", "primitives": [rectangle(glb, 0.15, 0.15)]})

    def bind_local(name: str, parent: str) -> tuple:
        return turned(conjugate(orientation[parent]), orientation[name])

    # mid at rest: turned about the armature's Z from its bind orientation
    mid_rest = turned(conjugate(orientation["root"]), about(2, REST_TURN), orientation["mid"])

    def on_bone(name: str, bone: str, offset: tuple, turn: float, **members) -> dict:
        """A node under a bone that lies flat in the armature: `offset` is along the bone's heading, its roll taken back."""
        unroll = conjugate(about(1, BONES[bone][1]))
        return node(name, turned_point(unroll, offset), turned(unroll, about(2, turn)), **members)

    # Children before parents in the file; the mesh nodes come after the bones and the armature
    body_node, hand_node, badge_node, fist_node, red_node = 4, 5, 6, 7, 8
    tip = glb.add("nodes", node("tip", (0.0, BONES["mid"][2], 0.0), bind_local("tip", "mid"), children=[hand_node]))
    mid = glb.add("nodes", node("mid", (0.0, BONES["root"][2], 0.0), mid_rest, (1.0, REST_STRETCH, 1.0), children=[tip, fist_node]))
    root = glb.add("nodes", node("root", ROOT_HEAD, orientation["root"], children=[mid, badge_node]))
    armature = glb.add(
        "nodes", node("armature", ARMATURE_TRANSLATION, about(2, ARMATURE_TURN), (ARMATURE_SCALE,) * 3, children=[root, body_node, red_node])
    )
    # The transform of a skinned mesh's own node moves nothing
    glb.add("nodes", node("body", (3.0, -2.0, 0.0), mesh=body_mesh, skin=0))
    glb.add("nodes", on_bone("hand", "tip", (0.1, 0.3, 0.0), 20.0, mesh=hand_mesh))
    # Behind the strip: its depth is below that of the armature's plane
    glb.add("nodes", on_bone("badge", "root", (0.0, 0.5, -0.4), 0.0, mesh=badge_mesh))
    glb.add("nodes", on_bone("fist", "mid", (0.1, 0.4, 0.0), -10.0, mesh=fist_mesh, extras={"slot": "hand", "hidden": True}))
    variant = {"slot": "body", "attachment": "body", "skin": "red", "sprite": "body_red"}
    glb.add("nodes", node("body-red", mesh=body_mesh, skin=0, extras=variant))
    glb.document["scenes"] = [{"nodes": [armature]}]
    glb.document["scene"] = 0

    order = ("tip", "root", "mid")
    matrices = glb.accessor("MAT4", FLOAT, [columns(inverse_bind[name]) for name in order])
    glb.add("skins", {"joints": [tip, root, mid], "inverseBindMatrices": matrices})
    return glb.bytes()


def animate(glb: Glb, channels: list, **members) -> int:
    """An animation of channels `(node, path, key times, values)`, with an interpolation as a fifth item when it is not the linear one."""
    animation: dict = {"channels": [], "samplers": []}
    for target, path, times, values, *interpolation in channels:
        kind = "VEC4" if path == "rotation" else "VEC3"
        sampler = {"input": glb.accessor("SCALAR", FLOAT, times), "output": glb.accessor(kind, FLOAT, values)}
        if interpolation:
            sampler["interpolation"] = interpolation[0]
        animation["channels"].append({"sampler": len(animation["samplers"]), "target": {"node": target, "path": path}})
        animation["samplers"].append(sampler)
    return glb.add("animations", animation | members)


# `gltf_clips`: an empty above a chain of three bones bound as they rest, a node between the last two that is no bone, a strip skinned to
# the bones and a quad on each
CLIP_JOINT_HEIGHTS = (0.0, 1.0, 2.0)  # root, arm, hand; all on the Y axis
HAND_TURN = 45.0
CLIP_EVENTS = [{"time": 0.5, "name": "step", "int": 3, "float": 0.25, "string": "left"}, {"time": 1.5, "name": "step"}]


def clips() -> bytes:
    glb = Glb()
    positions = [(side, height, 0.0) for height in CLIP_JOINT_HEIGHTS for side in (-HALF_STRIP, HALF_STRIP)]
    uvs = [(u, 1.0 - row / 2.0) for row in range(3) for u in (0.0, 1.0)]
    joints = [(0, 0, 0, 0)] * 2 + [(0, 1, 0, 0)] * 2 + [(1, 2, 0, 0)] * 2
    weights = [(1.0, 0.0, 0.0, 0.0)] * 2 + [(0.5, 0.5, 0.0, 0.0)] * 4
    body_mesh = glb.add("meshes", {"name": "body", "primitives": [primitive(glb, positions, uvs, [0, 1, 3, 0, 3, 2, 2, 3, 5, 2, 5, 4], joints, weights)]})
    quads = [glb.add("meshes", {"name": name, "primitives": [rectangle(glb, 0.1, 0.1)]}) for name in ("on_root", "on_arm", "on_hand")]

    mover, root, arm, squash, hand, body, on_root, on_arm, on_hand = range(9)
    glb.add("nodes", node("mover", children=[root, body]))
    glb.add("nodes", node("root", children=[arm, on_root]))
    glb.add("nodes", node("arm", (0.0, 1.0, 0.0), children=[squash, on_arm]))
    glb.add("nodes", node("squash", (0.0, 0.5, 0.0), children=[hand]))
    glb.add("nodes", node("hand", (0.0, 0.5, 0.0), about(2, HAND_TURN), children=[on_hand]))
    glb.add("nodes", node("body", mesh=body_mesh, skin=0))
    glb.add("nodes", node("on_root", (0.5, 0.3, 0.0), mesh=quads[0]))
    glb.add("nodes", node("on_arm", (0.5, 0.2, 0.0), mesh=quads[1]))
    glb.add("nodes", node("on_hand", (0.0, 0.5, 0.0), mesh=quads[2]))
    glb.document["scenes"] = [{"nodes": [mover]}]
    glb.document["scene"] = 0

    turns = (0.0, 0.0, HAND_TURN)
    inverse_binds = [product(matrix(rotation=about(2, -turn)), matrix((0.0, -height, 0.0))) for height, turn in zip(CLIP_JOINT_HEIGHTS, turns)]
    matrices = glb.accessor("MAT4", FLOAT, [columns(value) for value in inverse_binds])
    glb.add("skins", {"joints": [root, arm, hand], "inverseBindMatrices": matrices})

    # A cubic spline has three values a key: the tangent in, the value, the tangent out
    still = (0.0, 0.0, 0.0, 0.0)
    swing = [still, about(2, HAND_TURN), (0.0, 0.0, 0.5, 0.0), still, about(2, HAND_TURN + 90.0), still, still, about(2, HAND_TURN), still]
    animate(
        glb,
        [
            (mover, "translation", [0.0, 1.0, 2.0], [(0.0, 0.0, 0.0), (0.5, 0.2, 0.0), (0.0, 0.0, 0.0)]),
            # The bone heads past a half turn of the engine's angle on its way
            (root, "rotation", [0.0, 1.0, 2.0], [about(2, 60.0), about(2, 120.0), about(2, 60.0)]),
            (arm, "scale", [0.0, 0.5, 1.5], [(1.0, 1.0, 1.0), (1.0, 1.5, 1.0), (1.0, 1.0, 1.0)], "STEP"),
            # An uneven scale above a turned bone shears it
            (squash, "scale", [0.0, 2.0], [(1.0, 1.0, 1.0), (2.0, 1.0, 1.0)]),
            (hand, "rotation", [0.0, 1.0, 2.0], swing, "CUBICSPLINE"),
        ],
        name="move",
        extras={"events": CLIP_EVENTS},
    )
    # No name, and the events as the text Blender's property editor can hold
    animate(glb, [(hand, "rotation", [0.0, 1.0], [about(2, HAND_TURN), about(2, 90.0)])], extras={"events": '[{"time": 0.25, "name": "wave"}]'})
    return glb.bytes()


# The committed fixtures, by the name of the file
FIXTURES = {"gltf_rig": rig, "gltf_clips": clips}


def main() -> None:
    for name, build in FIXTURES.items():
        (FIXTURES_DIR / f"{name}.glb").write_bytes(build())


if __name__ == "__main__":
    main()
