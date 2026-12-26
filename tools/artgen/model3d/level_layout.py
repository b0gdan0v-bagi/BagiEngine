"""
The layout file of a level (tools/artgen/model3d/CLAUDE.md, "Level layout"): Blender's export of the scene without what a layout does not
hold, and with the model each piece names. No `bpy`: blender_level.py exports. Standard library only.
"""

import json
import struct

MODELS_FOLDER = "assets/models"
LAYOUTS_FOLDER = "assets/layouts"
# The member of a node's `extras` the engine takes a piece's model from
MODEL_KEY = "model"

GLB_MAGIC = b"glTF"
GLB_VERSION = 2
JSON_CHUNK = 0x4E4F534A
HEADER = struct.Struct("<4sII")
CHUNK_HEADER = struct.Struct("<II")

LIGHTS_EXTENSION = "KHR_lights_punctual"
# Members of the document and of a node that only draw or move a mesh
DRAWING_MEMBERS = ("accessors", "animations", "bufferViews", "buffers", "images", "materials", "meshes", "samplers", "skins", "textures")
DRAWING_NODE_MEMBERS = ("extras", "mesh", "skin", "weights")

# Characters no file system of the engine's platforms takes in a name, and the device names of Windows
FORBIDDEN_CHARACTERS = frozenset('<>:"/\\|?*')
DEVICE_NAMES = frozenset(("con", "prn", "aux", "nul", *(f"{port}{number}" for port in ("com", "lpt") for number in range(1, 10))))


class LayoutError(Exception):
    """Why a layout cannot be written, in one sentence."""


def name_problem(name):
    """Why `name` cannot be the stem of a file of an app on every platform; None when it can."""
    if not name or name.startswith(".") or name != name.strip() or name.endswith("."):
        return "a file name may not be empty, start with a dot or end with one, or have a space at either end"
    if any(character in FORBIDDEN_CHARACTERS or not character.isprintable() for character in name):
        return "a file name may hold no path separator, control character or one of < > : \" | ? *"
    if name.split(".")[0].casefold() in DEVICE_NAMES:
        return "Windows keeps that name for a device"
    return None


def _read_document(data):
    if len(data) < HEADER.size + CHUNK_HEADER.size:
        raise LayoutError("the export is not a glb")
    magic, version, _ = HEADER.unpack_from(data, 0)
    size, kind = CHUNK_HEADER.unpack_from(data, HEADER.size)
    if magic != GLB_MAGIC or version != GLB_VERSION or kind != JSON_CHUNK:
        raise LayoutError("the export is not a glb")
    start = HEADER.size + CHUNK_HEADER.size
    return json.loads(data[start : start + size])


def _write_document(document):
    text = json.dumps(document, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    text += b" " * (-len(text) % 4)
    body = CHUNK_HEADER.pack(len(text), JSON_CHUNK) + text
    return HEADER.pack(GLB_MAGIC, GLB_VERSION, HEADER.size + len(body)) + body


def strip_layout(data, models):
    """The `.glb` `data` as a layout: no mesh, material, image or animation, and `extras.model` on every node whose name `models` maps to a
    model. Cameras, lights, names and transforms stay. A layout is updated by name, so two nodes of one name raise LayoutError."""
    document = _read_document(data)
    for member in DRAWING_MEMBERS:
        document.pop(member, None)
    lights = document.pop("extensions", {}).get(LIGHTS_EXTENSION)
    # Required by nothing: the engine's model import refuses a file that requires an extension it does not draw, and a layout has to
    # load as a model too
    document.pop("extensionsRequired", None)
    document.pop("extensionsUsed", None)
    if lights:
        document["extensions"] = {LIGHTS_EXTENSION: lights}
        document["extensionsUsed"] = [LIGHTS_EXTENSION]
    seen = set()
    for node in document.get("nodes", []):
        name = node.get("name", "")
        if name in seen:
            raise LayoutError(f"two nodes of the layout are named '{name}': an object, a bone or a linked object has the name of another")
        seen.add(name)
        for member in DRAWING_NODE_MEMBERS:
            node.pop(member, None)
        extensions = node.pop("extensions", {})
        if LIGHTS_EXTENSION in extensions:
            node["extensions"] = {LIGHTS_EXTENSION: extensions[LIGHTS_EXTENSION]}
        if name in models:
            node["extras"] = {MODEL_KEY: models[name]}
    return _write_document(document)
