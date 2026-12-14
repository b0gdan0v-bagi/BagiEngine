"""Checked reads of a binary glTF 2.0 file (`.glb`): its nodes, skins, meshes, materials, animations and the accessors behind them.

Written from the Khronos glTF 2.0 specification only. The file is untrusted: every index, offset and count is checked before it is used, and
what cannot be read is a `SkeletonError` of one place and one sentence. Only what the file itself holds is read. Standard library only, Python 3.10+.
"""

import json
import math
import re
import struct
from dataclasses import dataclass

from json_reads import array, as_object, member, string, to_number, whole
from skeleton_xml import SkeletonError, quote

GLB_MAGIC = b"glTF"
GLB_VERSION = 2
JSON_CHUNK = 0x4E4F534A
BINARY_CHUNK = 0x004E4942
HEADER = struct.Struct("<4sII")  # magic, version, length of the file
CHUNK_HEADER = struct.Struct("<II")  # length, type

# componentType: its struct code and, for an integer that may be normalized, the number that stands for 1
COMPONENTS = {5120: ("b", 127), 5121: ("B", 255), 5122: ("h", 32767), 5123: ("H", 65535), 5125: ("I", None), 5126: ("f", None)}
UNSIGNED_CODES = ("B", "H", "I")
TYPE_SIZES = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
MAX_BYTE_STRIDE = 252
# Accessors can share their bytes, so the size of a file does not bound what they decode into
MAX_DECODED_NUMBERS = 1 << 24

TRIANGLES = 4
INTERPOLATIONS = ("LINEAR", "STEP", "CUBICSPLINE")


@dataclass
class Node:
    name: str
    matrix: tuple[float, ...] | None  # column by column, as glTF writes it; with one, translation, rotation and scale are not used
    translation: tuple[float, ...]
    rotation: tuple[float, ...]  # a quaternion (x, y, z, w), as the file holds it: not normalised
    scale: tuple[float, ...]
    children: list[int]
    mesh: int | None
    skin: int | None
    extras: object
    parent: int | None = None


@dataclass
class Primitive:
    attributes: dict[str, object]  # accessor indices by name, checked when the accessor is read
    indices: object  # an accessor index, None for sequential vertices
    material: int | None
    mode: int
    has_targets: bool


@dataclass
class Mesh:
    name: str
    primitives: list[Primitive]


@dataclass
class Material:
    image_name: str  # of the image the base colour texture shows, "" when there is none
    base_color: tuple[float, ...]  # RGBA, linear, 0 to 1


@dataclass
class Skin:
    joints: list[int]  # node indices, in the order the influences of a vertex count them
    inverse_binds: list[tuple[float, ...]] | None  # per joint, column by column; None stands for identities


@dataclass
class Channel:
    node: int | None  # None for a channel that targets no node
    path: str
    interpolation: str
    input: object  # accessor indices: the key times and the values
    output: object


@dataclass
class Animation:
    name: str
    channels: list[Channel]
    extras: object


class GltfFile:
    def __init__(self, content: bytes):
        document, self._binary = _split(content)
        self._check_document(document)
        self._views = _objects(document, "bufferViews", "file")
        self._accessors = _objects(document, "accessors", "file")
        self._buffer_length = self._read_buffer(document)
        self._decoded: dict[tuple[int, bool], list[tuple]] = {}
        self._decoded_numbers = 0

        meshes = _objects(document, "meshes", "file")
        skins = _objects(document, "skins", "file")
        nodes = _objects(document, "nodes", "file")
        self.nodes = [_node(data, f"node {index}", len(nodes), len(meshes), len(skins)) for index, data in enumerate(nodes)]
        self.order = _parents_first(self.nodes)  # node indices, every parent before its children
        self.skins = [self._skin(data, f"skin {index}") for index, data in enumerate(skins)]
        self.materials = _materials(document)
        self.meshes = [_mesh(data, f"mesh {index}", len(self.materials)) for index, data in enumerate(meshes)]
        self.animations = [_animation(data, f"animation {index}", len(self.nodes)) for index, data in enumerate(_objects(document, "animations", "file"))]

    def floats(self, accessor: object, kind: str, where: str, limit: int | None = None) -> list[tuple[float, ...]]:
        """The elements of an accessor of the type `kind` that holds floats or normalized integers, `limit` elements at most."""
        index = _index(accessor, len(self._accessors), where)
        if (index, True) not in self._decoded:
            code, one, rows = self._decode(index, kind, limit)
            if code == "f":
                if not all(math.isfinite(value) for row in rows for value in row):
                    raise SkeletonError(f"accessor {index}", "a number is not finite")
            elif one is None:
                raise SkeletonError(f"accessor {index}", "floats or normalized integers are expected")
            else:
                rows = [tuple(max(value / one, -1.0) for value in row) for row in rows]
            self._decoded[(index, True)] = rows
        return self._checked(index, True, kind, limit)

    def uints(self, accessor: object, kind: str, where: str, limit: int | None = None) -> list[tuple[int, ...]]:
        """The elements of an accessor of the type `kind` that holds unsigned integers, `limit` elements at most."""
        index = _index(accessor, len(self._accessors), where)
        if (index, False) not in self._decoded:
            code, one, rows = self._decode(index, kind, limit)
            if code not in UNSIGNED_CODES or one is not None:
                raise SkeletonError(f"accessor {index}", "unsigned integers are expected")
            self._decoded[(index, False)] = rows
        return self._checked(index, False, kind, limit)

    def _checked(self, index: int, as_floats: bool, kind: str, limit: int | None) -> list[tuple]:
        """An accessor decoded before, held to what this reader of it asks."""
        rows = self._decoded[(index, as_floats)]
        _check_type(self._accessors[index], kind, f"accessor {index}")
        if limit is not None and len(rows) > limit:
            raise SkeletonError(f"accessor {index}", f"{len(rows)} elements, the limit here is {limit}")
        return rows

    def _decode(self, index: int, kind: str, limit: int | None) -> tuple[str, int | None, list[tuple]]:
        """The struct code, what stands for 1 when normalized (else None) and the raw elements; nothing is built before the bytes are checked."""
        where = f"accessor {index}"
        data = self._accessors[index]
        if "sparse" in data:
            raise SkeletonError(where, "sparse accessors are not supported")
        _check_type(data, kind, where)
        component = whole(data.get("componentType"), f"{where} componentType")
        if component not in COMPONENTS:
            raise SkeletonError(where, "an unknown componentType")
        code, one = COMPONENTS[component]
        normalized = data.get("normalized", False)
        if not isinstance(normalized, bool):
            raise SkeletonError(f"{where} normalized", "expected true or false")
        if normalized and one is None:
            raise SkeletonError(where, "floats and 32-bit integers cannot be normalized")
        count = whole(data.get("count"), f"{where} count")
        if count < 1:
            raise SkeletonError(where, "no elements")
        if limit is not None and count > limit:
            raise SkeletonError(where, f"{count} elements, the limit here is {limit}")
        if "bufferView" not in data:
            raise SkeletonError(where, "an accessor without a bufferView is not supported")
        start, length, stride = self._view(_index(data["bufferView"], len(self._views), f"{where} bufferView"))

        element = struct.Struct("<" + code * TYPE_SIZES[kind])
        stride = element.size if stride is None else stride
        if stride < element.size:
            raise SkeletonError(where, f"a byteStride of {stride} for elements of {element.size} bytes")
        offset = _size(data, "byteOffset", 0, where)
        if offset + (count - 1) * stride + element.size > length:
            raise SkeletonError(where, f"{count} elements at offset {offset} do not fit the {length} bytes of the bufferView")
        self._decoded_numbers += count * TYPE_SIZES[kind]
        if self._decoded_numbers > MAX_DECODED_NUMBERS:
            raise SkeletonError(where, f"the accessors hold more than {MAX_DECODED_NUMBERS} numbers")
        rows = [element.unpack_from(self._binary, start + offset + at * stride) for at in range(count)]
        return code, one if normalized else None, rows

    def _view(self, index: int) -> tuple[int, int, int | None]:
        """Start in the binary chunk, length and byteStride of a bufferView."""
        where = f"bufferView {index}"
        data = self._views[index]
        if self._buffer_length is None:
            raise SkeletonError(where, "the file has no buffer")
        _index(data.get("buffer"), 1, f"{where} buffer")
        start = _size(data, "byteOffset", 0, where)
        length = _size(data, "byteLength", None, where)
        if start + length > self._buffer_length:
            raise SkeletonError(where, f"it runs past the {self._buffer_length} bytes of the buffer")
        stride = None
        if "byteStride" in data:
            stride = whole(data["byteStride"], f"{where} byteStride")
            if not 0 < stride <= MAX_BYTE_STRIDE:
                raise SkeletonError(where, f"a byteStride of {stride}")
        return start, length, stride

    def _check_document(self, document: dict) -> None:
        version = string(member(document, "asset", "file"), "version", "", "asset")
        if not re.fullmatch(r"2\.\d+", version):
            raise SkeletonError("asset", f"glTF version {quote(version)} is not supported, only 2.x")
        required = array(document, "extensionsRequired", "file")
        if required:
            raise SkeletonError("file", f"it requires the extension {quote(str(required[0]))}, which is not supported")

    def _read_buffer(self, document: dict) -> int | None:
        """The length of the one buffer, which is the binary chunk; None without one."""
        buffers = _objects(document, "buffers", "file")
        if not buffers:
            return None
        if len(buffers) > 1:
            raise SkeletonError("buffers", "more than one buffer: only the binary chunk of the file is read")
        if "uri" in buffers[0]:
            raise SkeletonError("buffer 0", "it has a uri: only the binary chunk is read, export a .glb")
        length = _size(buffers[0], "byteLength", None, "buffer 0")
        if length > len(self._binary):
            raise SkeletonError("buffer 0", f"{length} bytes and the binary chunk has {len(self._binary)}")
        return length

    def _skin(self, data: dict, where: str) -> Skin:
        joints = [_index(value, len(self.nodes), f"{where} joint") for value in array(data, "joints", where)]
        if not joints:
            raise SkeletonError(where, "it has no joints")
        matrices = None
        if "inverseBindMatrices" in data:
            matrices = self.floats(data["inverseBindMatrices"], "MAT4", f"{where} inverseBindMatrices")
            if len(matrices) < len(joints):
                raise SkeletonError(where, f"{len(matrices)} inverse bind matrices for {len(joints)} joints")
        return Skin(joints, matrices)


def _split(content: bytes) -> tuple[dict, bytes]:
    """The document of the JSON chunk and the bytes of the BIN chunk."""
    if len(content) < HEADER.size:
        raise SkeletonError("file", "it is shorter than a glb header")
    magic, version, length = HEADER.unpack_from(content)
    if magic != GLB_MAGIC:
        raise SkeletonError("file", "not a .glb file: it does not start with 'glTF'")
    if version != GLB_VERSION:
        raise SkeletonError("file", f"glb version {version} is not supported, only {GLB_VERSION}")
    if not HEADER.size <= length <= len(content):
        raise SkeletonError("file", f"the header says {length} bytes and the file has {len(content)}")

    chunks: list[tuple[int, bytes]] = []
    at = HEADER.size
    while at < length:
        if length - at < CHUNK_HEADER.size:
            raise SkeletonError("file", "a chunk header is cut off")
        size, kind = CHUNK_HEADER.unpack_from(content, at)
        at += CHUNK_HEADER.size
        if size > length - at:
            raise SkeletonError("file", "a chunk runs past the end of the file")
        chunks.append((kind, content[at : at + size]))
        at += size
    if not chunks or chunks[0][0] != JSON_CHUNK:
        raise SkeletonError("file", "the first chunk is not JSON")
    kinds = [kind for kind, _ in chunks]
    if kinds.count(JSON_CHUNK) > 1 or kinds.count(BINARY_CHUNK) > 1:
        raise SkeletonError("file", "a second JSON or BIN chunk")
    try:
        document = json.loads(chunks[0][1].decode("utf-8"))
    except (UnicodeDecodeError, ValueError, RecursionError) as error:
        raise SkeletonError("JSON chunk", f"it does not parse: {error}") from None
    return as_object(document, "JSON chunk"), next((data for kind, data in chunks if kind == BINARY_CHUNK), b"")


def _check_type(accessor: dict, kind: str, where: str) -> None:
    if accessor.get("type") != kind:
        raise SkeletonError(where, f"the type is not {kind}")


def _objects(owner: dict, key: str, where: str) -> list[dict]:
    return [as_object(value, f"{key}[{index}]") for index, value in enumerate(array(owner, key, where))]


def _index(value: object, count: int, where: str) -> int:
    result = whole(value, where)
    if not 0 <= result < count:  # a negative one would count from the end of a list
        raise SkeletonError(where, f"index {result} is out of range, there are {count}")
    return result


def _optional_index(owner: dict, key: str, count: int, where: str) -> int | None:
    return _index(owner[key], count, f"{where} {key}") if key in owner else None


def _size(owner: dict, key: str, default: int | None, where: str) -> int:
    """A byte offset or length; with no default the member is required."""
    result = whole(owner.get(key, default), f"{where} {key}")
    if result < 0:
        raise SkeletonError(f"{where} {key}", "a negative number")
    return result


def _vector(owner: dict, key: str, default: tuple[float, ...], where: str) -> tuple[float, ...]:
    if key not in owner:
        return default
    values = tuple(to_number(value, f"{where} {key}") for value in array(owner, key, where))
    if len(values) != len(default) or not all(math.isfinite(value) for value in values):
        raise SkeletonError(f"{where} {key}", f"expected {len(default)} finite numbers")
    return values


def _node(data: dict, where: str, nodes: int, meshes: int, skins: int) -> Node:
    identity = (1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0)
    return Node(
        name=string(data, "name", "", where),
        matrix=_vector(data, "matrix", identity, where) if "matrix" in data else None,
        translation=_vector(data, "translation", (0.0, 0.0, 0.0), where),
        rotation=_vector(data, "rotation", (0.0, 0.0, 0.0, 1.0), where),
        scale=_vector(data, "scale", (1.0, 1.0, 1.0), where),
        children=[_index(value, nodes, f"{where} child") for value in array(data, "children", where)],
        mesh=_optional_index(data, "mesh", meshes, where),
        skin=_optional_index(data, "skin", skins, where),
        extras=data.get("extras"),
    )


def _parents_first(nodes: list[Node]) -> list[int]:
    """Sets every node's parent and returns the walk from the roots: without recursion, a file may chain any number of nodes."""
    for index, node in enumerate(nodes):
        for child in node.children:
            if nodes[child].parent is not None:
                raise SkeletonError(f"node {child}", "it has two parents")
            nodes[child].parent = index
    order = [index for index, node in enumerate(nodes) if node.parent is None]
    at = 0
    while at < len(order):
        order.extend(nodes[order[at]].children)
        at += 1
    if len(order) != len(nodes):  # with one parent at most, what no root reaches is a cycle or hangs from one
        raise SkeletonError("nodes", "they form a cycle")
    return order


def _materials(document: dict) -> list[Material]:
    textures = _objects(document, "textures", "file")
    images = _objects(document, "images", "file")
    materials = []
    for index, data in enumerate(_objects(document, "materials", "file")):
        where = f"material {index}"
        name = ""
        surface = member(data, "pbrMetallicRoughness", where)
        if "baseColorTexture" in surface:
            texture = _index(member(surface, "baseColorTexture", where).get("index"), len(textures), f"{where} baseColorTexture")
            source = _optional_index(textures[texture], "source", len(images), f"texture {texture}")
            if source is not None:
                name = string(images[source], "name", "", f"image {source}")
        factor = _vector(surface, "baseColorFactor", (1.0, 1.0, 1.0, 1.0), where)
        if not all(0.0 <= channel <= 1.0 for channel in factor):
            raise SkeletonError(f"{where} baseColorFactor", "expected numbers 0 to 1")
        materials.append(Material(name, factor))
    return materials


def _mesh(data: dict, where: str, materials: int) -> Mesh:
    primitives = []
    for index, value in enumerate(array(data, "primitives", where)):
        place = f"{where} primitive {index}"
        primitive = as_object(value, place)
        primitives.append(
            Primitive(
                attributes=member(primitive, "attributes", place),
                indices=primitive.get("indices"),
                material=_optional_index(primitive, "material", materials, place),
                mode=whole(primitive.get("mode", TRIANGLES), f"{place} mode"),
                has_targets=bool(primitive.get("targets")),
            )
        )
    return Mesh(string(data, "name", "", where), primitives)


def _animation(data: dict, where: str, nodes: int) -> Animation:
    samplers = _objects(data, "samplers", where)
    channels = []
    for index, value in enumerate(array(data, "channels", where)):
        place = f"{where} channel {index}"
        channel = as_object(value, place)
        sampler = samplers[_index(channel.get("sampler"), len(samplers), f"{place} sampler")]
        target = member(channel, "target", place)
        interpolation = string(sampler, "interpolation", "LINEAR", place)
        if interpolation not in INTERPOLATIONS:
            raise SkeletonError(place, f"unknown interpolation {quote(interpolation)}")
        channels.append(
            Channel(
                node=_optional_index(target, "node", nodes, place),
                path=string(target, "path", "", place),
                interpolation=interpolation,
                input=sampler.get("input"),
                output=sampler.get("output"),
            )
        )
    return Animation(string(data, "name", "", where), channels, data.get("extras"))
