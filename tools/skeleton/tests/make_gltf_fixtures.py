"""Builds the `.glb` files of the importer's tests. The models are the engine's own work; nothing in them comes from elsewhere."""

import json
import struct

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
