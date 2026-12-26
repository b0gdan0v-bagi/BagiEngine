"""A `.glb` in Blender at its full level of detail alone. Blender's importer does not know `MSFT_lod` and brings the node of every
level in as an object of its own, on top of level 0, so the pipeline's scripts import through here."""

import json
import struct
import tempfile
from pathlib import Path

import bpy

LEVELS_EXTENSION = "MSFT_lod"
COVERAGE_EXTRA = "MSFT_screencoverage"
# An extra of a node, which the importer makes a property of its object
LOWER_LEVEL = "bagiLowerLevel"
MAGIC = b"glTF"
JSON_CHUNK = 0x4E4F534A
# The file header and the header of its first chunk
JSON_AT = 20


def import_gltf(path):
    """`bpy.ops.import_scene.gltf` of `path` without the objects of its lower levels of detail; returns the operator's answer."""
    data = _marked(Path(path).read_bytes())
    if data is None:
        return bpy.ops.import_scene.gltf(filepath=str(path))
    existing = set(bpy.data.objects)
    with tempfile.TemporaryDirectory() as folder:
        # Under the same name, so that whatever the importer takes from it stays
        marked = Path(folder) / Path(path).name
        marked.write_bytes(data)
        answer = bpy.ops.import_scene.gltf(filepath=str(marked))
    for obj in [obj for obj in bpy.data.objects if obj not in existing and obj.get(LOWER_LEVEL)]:
        bpy.data.objects.remove(obj)
    return answer


def _marked(data):
    """The `.glb` with the nodes of its lower levels emptied and marked; None for a file that has none or cannot be read here, which
    is imported as it is, so that Blender says what is wrong with it."""
    if len(data) < JSON_AT or data[:4] != MAGIC:
        return None
    length, kind = struct.unpack_from("<II", data, 12)
    if kind != JSON_CHUNK:
        return None
    try:
        document = json.loads(data[JSON_AT : JSON_AT + length].rstrip(b" \x00"))
        if not _empty_lower_levels(document):
            return None
    except (ValueError, TypeError, AttributeError, KeyError, RecursionError):
        return None
    chunk = json.dumps(document, separators=(",", ":")).encode()
    chunk += b" " * (-len(chunk) % 4)
    rest = data[JSON_AT + length :]
    header = struct.pack("<4sII", MAGIC, 2, JSON_AT + len(chunk) + len(rest)) + struct.pack("<II", len(chunk), JSON_CHUNK)
    return header + chunk + rest


def _empty_lower_levels(document):
    """Takes the meshes off every node a level list names, and off what is below it; whether there was any."""
    nodes = document.get("nodes", [])
    listed = []
    for node in nodes:
        levels = node.get("extensions", {}).pop(LEVELS_EXTENSION, None)
        if levels is None:
            continue
        listed += levels.get("ids", [])
        # Sizes without their list would come back in an export
        if isinstance(node.get("extras"), dict):
            node["extras"].pop(COVERAGE_EXTRA, None)
    marked = set()
    while listed:
        index = listed.pop()
        if index in marked or not 0 <= index < len(nodes):
            continue
        marked.add(index)
        node = nodes[index]
        listed += node.get("children", [])
        for member in ("mesh", "skin", "camera"):
            node.pop(member, None)
        node["extras"] = {LOWER_LEVEL: 1}
    if "extensionsRequired" in document:
        required = [name for name in document.pop("extensionsRequired") if name != LEVELS_EXTENSION]
        if required:
            document["extensionsRequired"] = required
    return bool(marked)
