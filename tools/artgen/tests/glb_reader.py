"""A small `.glb` reader for the tests of the Blender cleanup: what the file holds, read from its JSON and BIN chunks. Standard library
only; it checks nothing the engine checks (that is the engine's verdict, artgen_model.check_model)."""

import json
import struct
from pathlib import Path

MAGIC = b"glTF"
JSON_CHUNK = 0x4E4F534A
BIN_CHUNK = 0x004E4942
TRIANGLES = 4
TRIANGLE_STRIP = 5
TRIANGLE_FAN = 6
# The material's texture slots, as the file names them: (path in the material, name used here)
TEXTURE_SLOTS = (
    (("pbrMetallicRoughness", "baseColorTexture"), "baseColor"),
    (("pbrMetallicRoughness", "metallicRoughnessTexture"), "metallicRoughness"),
    (("normalTexture",), "normal"),
    (("occlusionTexture",), "occlusion"),
    (("emissiveTexture",), "emissive"),
)
COMPONENT_BYTES = {5121: 1, 5123: 2, 5125: 4}


class Glb:
    def __init__(self, path):
        data = Path(path).read_bytes()
        magic, _version, length = struct.unpack_from("<4sII", data, 0)
        if magic != MAGIC or length != len(data):
            raise ValueError(f"{path} is not a glb")
        self.json = {}
        self.chunks = 0
        self.bin = b""
        offset = 12
        while offset < len(data):
            size, kind = struct.unpack_from("<II", data, offset)
            body = data[offset + 8 : offset + 8 + size]
            if kind == JSON_CHUNK:
                self.json = json.loads(body.rstrip(b" \x00"))
            elif kind == BIN_CHUNK:
                self.bin = body
            self.chunks += 1
            offset += 8 + size

    @property
    def buffers(self):
        return self.json.get("buffers", [])

    @property
    def images(self):
        return self.json.get("images", [])

    @property
    def images_embedded(self):
        """True when every image lives in the binary chunk (a `bufferView`, no `uri`)."""
        return all("bufferView" in image and "uri" not in image for image in self.images)

    def image_bytes(self, index):
        view = self.json["bufferViews"][self.images[index]["bufferView"]]
        start = view.get("byteOffset", 0)
        return self.bin[start : start + view["byteLength"]]

    def image_size(self, index):
        """(width, height) of an embedded PNG or JPEG."""
        data = self.image_bytes(index)
        if data[:8] == b"\x89PNG\r\n\x1a\n":
            return struct.unpack(">II", data[16:24])
        position = 2
        while position < len(data):
            marker = data[position + 1]
            (length,) = struct.unpack(">H", data[position + 2 : position + 4])
            if marker in (0xC0, 0xC1, 0xC2):
                height, width = struct.unpack(">HH", data[position + 5 : position + 9])
                return width, height
            position += 2 + length
        raise ValueError("no size in the image")

    def material_slots(self):
        """For each material, the texture slots it names (`baseColor`, `metallicRoughness`, `normal`, `occlusion`, `emissive`)."""
        result = []
        for material in self.json.get("materials", []):
            slots = set()
            for path, name in TEXTURE_SLOTS:
                node = material
                for key in path:
                    node = node.get(key) if isinstance(node, dict) else None
                if isinstance(node, dict) and "index" in node:
                    slots.add(name)
            result.append(slots)
        return result

    def _accessor(self, index):
        accessor = self.json["accessors"][index]
        view = self.json["bufferViews"][accessor["bufferView"]]
        return accessor, view.get("byteOffset", 0) + accessor.get("byteOffset", 0), view.get("byteStride")

    def _read(self, index):
        """The elements of an accessor as tuples (floats or integers)."""
        accessor, start, stride = self._accessor(index)
        components = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[accessor["type"]]
        formats = {5120: "b", 5121: "B", 5122: "h", 5123: "H", 5125: "I", 5126: "f"}
        code = formats[accessor["componentType"]]
        width = struct.calcsize(code)
        stride = stride or width * components
        rows = []
        for item in range(accessor["count"]):
            rows.append(struct.unpack_from("<" + code * components, self.bin, start + item * stride))
        return rows

    def triangles(self):
        """The triangles of every drawn primitive that is a triangle list, strip or fan (indexed or not): a mesh of a collision part
        (a `UCX_` node) is not drawn."""
        total = 0
        parts = {node["mesh"] for node in self.json.get("nodes", []) if node.get("name", "").startswith("UCX_") and "mesh" in node}
        for index, mesh in enumerate(self.json.get("meshes", [])):
            if index in parts:
                continue
            for primitive in mesh.get("primitives", []):
                mode = primitive.get("mode", TRIANGLES)
                if "indices" in primitive:
                    count = self.json["accessors"][primitive["indices"]]["count"]
                else:
                    count = self.json["accessors"][primitive["attributes"]["POSITION"]]["count"]
                total += count // 3 if mode == TRIANGLES else max(0, count - 2) if mode in (TRIANGLE_STRIP, TRIANGLE_FAN) else 0
        return total

    def skins(self):
        return self.json.get("skins", [])

    def joints(self):
        """The joint count of every skin."""
        return [len(skin.get("joints", [])) for skin in self.skins()]

    def animated_nodes(self):
        """The node indices every animation channel targets, per animation."""
        return [
            [channel["target"]["node"] for channel in animation.get("channels", []) if "node" in channel["target"]]
            for animation in self.json.get("animations", [])
        ]

    def vertex_influences(self):
        """For every primitive with skin attributes: (influences per vertex in set 0, its largest weight sum error, sets present)."""
        result = []
        for mesh in self.json.get("meshes", []):
            for primitive in mesh.get("primitives", []):
                attributes = primitive["attributes"]
                if "WEIGHTS_0" not in attributes:
                    continue
                weights = self._read(attributes["WEIGHTS_0"])
                nonzero = max((sum(1 for w in row if w > 0.0) for row in weights), default=0)
                error = max((abs(sum(row) - 1.0) for row in weights), default=0.0)
                sets = [name for name in attributes if name.startswith("JOINTS_")]
                result.append((nonzero, error, sets))
        return result
