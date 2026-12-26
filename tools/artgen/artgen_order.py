"""
An order: what an app hands the engine's pipeline as one text (tools/artgen/ci/order/CLAUDE.md, the contract). `parse_order` holds the
text to it and `materialise` lays the order out as an app's `artgen/` in an empty folder, where its presets are checked as any app's
are. An order is data from outside: whoever may file a todo entry writes it, and it runs on the machine that has ComfyUI. Standard
library only.
"""

import base64
import json
import math
import re
import struct
import unicodedata
from dataclasses import dataclass
from pathlib import Path

import artgen_ci
import artgen_comfyui
import artgen_preset
import artgen_reference
import artgen_service
import artgen_store

# The first line of the order's own text; what is above it is the title of the todo entry it travelled in
MARKER = re.compile(r"artgen-order:[ \t]*([0-9]+)")
VERSION = 1
ORDER_KEYS = ("app", "preset", "subject", "subjects", "seed", "presets", "workflows", "files")
OBJECT_KEYS = ("name", "text", "preset")
WORKFLOW_KEYS = ("graph", "inputs")
MAX_PRESETS = 32
MAX_WORKFLOWS = 16
MAX_FILES = 64
# Of objects and arrays inside one another; far above what a preset or a graph needs, far below what overflows a later reader
MAX_DEPTH = 16
# A side of a picture and of a preset's `size`
MAX_SIDE = 4096
MAX_PATH = 200
# A folder or a file name of a carried picture: plain ASCII, no dot first, no dot or space last (Windows drops them)
SEGMENT = re.compile(r"[A-Za-z0-9_-](?:[A-Za-z0-9 _.()+-]{0,98}[A-Za-z0-9_()+-])?")
PICTURE_SUFFIXES = (".png", ".jpg", ".jpeg")
# What `materialise` writes itself, which no carried file may sit in
OWN_FOLDERS = (("artgen", "presets"), ("artgen", "workflows"))
# The node types a graph of an order may have, beside those of the engine's own workflows
EXTRA_NODE_TYPES = ("LoraLoader", "LoraLoaderModelOnly")
# The two inputs of those nodes that name a file of the ComfyUI machine: where a result is saved, and which picture is loaded
PREFIX_INPUT = "filename_prefix"
LOADER_TYPE = "LoadImage"
LOADER_INPUT = "image"
PREFIX = re.compile(r"[A-Za-z0-9_-]{1,64}")

PNG_MAGIC = b"\x89PNG\r\n\x1a\n"
PNG_IHDR_BYTES = 13
PNG_CHUNK_OVERHEAD = 12  # length, type and checksum
JPEG_MAGIC = b"\xff\xd8"
JPEG_SCAN = 0xDA
JPEG_END = 0xD9
# Markers that carry no length: TEM and the restarts
JPEG_BARE = frozenset((0x01, *range(0xD0, 0xD8)))
# The frame headers, which hold the size: C0 to CF without the Huffman table, the reserved and the arithmetic table marker
JPEG_FRAMES = frozenset(range(0xC0, 0xD0)) - {0xC4, 0xC8, 0xCC}


class OrderError(Exception):
    """Why an order is refused, a sentence for the person."""


@dataclass(frozen=True)
class Order:
    app: str  # "" when the order names none
    preset: str
    items: tuple  # of artgen_ci.Item; a single subject is one item with no name
    presets: dict  # name -> preset JSON
    workflows: dict  # name -> (graph, inputs)
    files: dict  # path -> bytes
    seed: "int | None" = None  # the first seed of the run when the run is given none


def _lines(text):
    """(the lines of the text, the index of the marker line or None)."""
    lines = text.split("\n")
    return lines, next((index for index, line in enumerate(lines) if MARKER.fullmatch(line.strip())), None)


def is_order(text):
    """True when the text holds the marker line: it is then an order, broken or not, and never a subject."""
    return _lines(text)[1] is not None


def _object(value, what, keys=None):
    """`value` as a JSON object, with no key beside `keys` when they are given."""
    if not isinstance(value, dict):
        raise OrderError(f"{what} must be a JSON object")
    unknown = [key for key in value if keys is not None and key not in keys]
    if unknown:
        raise OrderError(f"{what} has no key {unknown[0]!r} (it has: {', '.join(keys)})")
    return value


def _check_values(value):
    """No nesting that overflows a later reader, no text that cannot be written as UTF-8 or be a path, no number that JSON has no
    word for."""
    stack = [(value, 0)]
    while stack:
        value, depth = stack.pop()
        if isinstance(value, (dict, list)):
            if depth >= MAX_DEPTH:
                raise OrderError(f"the order is nested more than {MAX_DEPTH} deep")
            children = [*value.keys(), *value.values()] if isinstance(value, dict) else value
            stack.extend((child, depth + 1) for child in children)
        elif isinstance(value, str):
            if any(char == "\0" or unicodedata.category(char) == "Cs" for char in value):
                raise OrderError("a text of the order holds a NUL or half of a surrogate pair")
        elif isinstance(value, float) and not math.isfinite(value):
            raise OrderError("the order holds a number that is not finite")


def _name(value, what):
    """A preset or workflow name of an order: it becomes a file name, so it is also no path and no device."""
    if not isinstance(value, str) or not artgen_preset.PRESET_NAME.fullmatch(value) or artgen_store.is_device_name(value):
        raise OrderError(f"{what} must be a name of 1 to 64 of A-Z a-z 0-9 _ - that is no Windows device, not {value!r}")
    return value


def _named(data, key, most):
    """The object `data[key]` of named things ({} when absent), at most `most`, the names fit for files beside one another."""
    found = _object(data.get(key, {}), f"\"{key}\"")
    if len(found) > most:
        raise OrderError(f"\"{key}\" holds {len(found)} entries, at most {most}")
    seen = set()
    for name in found:
        _name(name, f"a name of \"{key}\"")
        if name.casefold() in seen:
            raise OrderError(f"\"{key}\" holds two names that differ only in case, '{name}' among them")
        seen.add(name.casefold())
    return found


def _words(value, what):
    """A subject text as one line."""
    if not isinstance(value, str):
        raise OrderError(f"{what} must be text")
    words = " ".join(value.split())
    if not words or any(unicodedata.category(char) == "Cc" for char in words):
        raise OrderError(f"{what} must be a text that is not empty and has no control characters")
    return words


def _items(data):
    if ("subject" in data) == ("subjects" in data):
        raise OrderError("an order has exactly one of \"subject\" and \"subjects\"")
    if "subject" in data:
        words = _words(data["subject"], "\"subject\"")
        if len(words) > artgen_ci.MAX_FILE_SUBJECT:
            raise OrderError(f"\"subject\" is {len(words)} characters, at most {artgen_ci.MAX_FILE_SUBJECT}")
        return (artgen_ci.Item("", "", words),)
    listed = data["subjects"]
    if not isinstance(listed, list) or not listed:
        raise OrderError("\"subjects\" must be a list of at least one object")
    items, seen = [], set()
    for entry in listed:
        _object(entry, "an object of \"subjects\"", OBJECT_KEYS)
        name = entry.get("name")
        if not isinstance(name, str) or not re.fullmatch(artgen_ci.OBJECT_NAME, name):
            raise OrderError(f"the \"name\" of an object must be 1 to 48 of A-Z a-z 0-9 _ -, not {name!r}")
        words = _words(entry.get("text"), f"the \"text\" of '{name}'")
        preset = _name(entry["preset"], f"the \"preset\" of '{name}'") if "preset" in entry else ""
        try:
            artgen_ci.add_item(items, seen, name, preset, words)
        except ValueError as error:
            raise OrderError(str(error)) from error
    return tuple(items)


def picture_size(data):
    """(width, height) of a PNG or a JPEG, None for anything else and for a file that states a size more than once: a later
    decoder may take the other one."""
    size = None
    if data.startswith(PNG_MAGIC):
        offset = len(PNG_MAGIC)
        while offset + 8 <= len(data):
            length, kind = struct.unpack_from(">I4s", data, offset)
            if kind == b"IHDR":
                if size is not None or offset != len(PNG_MAGIC) or length != PNG_IHDR_BYTES or len(data) < offset + 16:
                    return None
                size = struct.unpack_from(">II", data, offset + 8)
            elif size is None:
                return None
            elif kind == b"IDAT":
                return size
            offset += PNG_CHUNK_OVERHEAD + length
        return None
    if data.startswith(JPEG_MAGIC):
        offset = len(JPEG_MAGIC)
        while offset + 2 <= len(data) and data[offset] == 0xFF:
            marker = data[offset + 1]
            if marker == 0xFF:  # a fill byte before the marker
                offset += 1
                continue
            if marker == JPEG_SCAN:
                return size
            if marker == JPEG_END:
                return None
            if marker in JPEG_BARE:
                offset += 2
                continue
            if marker in JPEG_FRAMES:
                if size is not None or len(data) < offset + 9:
                    return None
                height, width = struct.unpack_from(">HH", data, offset + 5)
                size = (width, height)
            if len(data) < offset + 4:
                return None
            offset += 2 + struct.unpack_from(">H", data, offset + 2)[0]
    return None


def _check_path(path):
    parts = path.split("/")
    if len(path) > MAX_PATH or not all(SEGMENT.fullmatch(part) and not artgen_store.is_device_name(part) for part in parts):
        raise OrderError(f"the file {path!r} must be a relative '/'-separated path of at most {MAX_PATH} characters, its names of "
                         "A-Z a-z 0-9 space _ . ( ) + -, none a Windows device or starting with a dot")
    if not path.casefold().endswith(PICTURE_SUFFIXES):
        raise OrderError(f"the file '{path}' is no picture by its name: {', '.join(PICTURE_SUFFIXES)}")
    if tuple(part.casefold() for part in parts[:2]) in OWN_FOLDERS:
        raise OrderError(f"the file '{path}' is in a folder of the order's presets or workflows")


def _files(data):
    listed = _object(data.get("files", {}), "\"files\"")
    if len(listed) > MAX_FILES:
        raise OrderError(f"\"files\" holds {len(listed)} files, at most {MAX_FILES}")
    files, taken = {}, set()
    for path, encoded in listed.items():
        _check_path(path)
        if path.casefold() in taken:
            raise OrderError(f"\"files\" holds two paths that differ only in case, '{path}' among them")
        taken.add(path.casefold())
        try:
            if not isinstance(encoded, str):
                raise ValueError("it is no text")
            content = base64.b64decode(encoded, validate=True)
        except ValueError as error:
            raise OrderError(f"the file '{path}' is not base64: {error}") from error
        size = picture_size(content)
        if size is None or min(size) < 1:
            raise OrderError(f"the file '{path}' is no PNG or JPEG picture")
        if max(size) > MAX_SIDE:
            raise OrderError(f"the file '{path}' is {size[0]}x{size[1]}, at most {MAX_SIDE} a side")
        files[path] = content
    for path in taken:
        parts = path.split("/")
        if any("/".join(parts[:length]) in taken for length in range(1, len(parts))):
            raise OrderError(f"\"files\" holds a file and a folder of one name, above '{path}'")
    return files


def _check_preset(name, data, files):
    """What an order's preset may not do, whatever else is wrong with it: that is the ordinary preset check's."""
    what = f"the preset '{name}'"
    _object(data, what)
    if data.get(artgen_preset.PROVIDER_KEY, artgen_preset.DEFAULT_PROVIDER) != artgen_preset.DEFAULT_PROVIDER:
        raise OrderError(f"{what} must be for the provider '{artgen_preset.DEFAULT_PROVIDER}': an order cannot spend money")
    if artgen_preset.WORKFLOW_KEY in data:
        _name(data[artgen_preset.WORKFLOW_KEY], f"the \"{artgen_preset.WORKFLOW_KEY}\" of {what}")
    if "size" in data:
        size = data["size"]
        if not isinstance(size, list) or len(size) != 2 or not all(type(side) is int and 0 < side <= MAX_SIDE for side in size):
            raise OrderError(f"the \"size\" of {what} must be [width, height], at most {MAX_SIDE} a side")
    params = _object(data.get("params", {}), f"the \"params\" of {what}")
    for key, value in params.items():
        if not isinstance(value, (str, int, float)):
            raise OrderError(f"the param {key!r} of {what} must be a text, a number or a boolean")
    if artgen_preset.REFERENCE_KEY in data:
        reference = _object(data[artgen_preset.REFERENCE_KEY], f"the \"reference\" of {what}")
        more = reference.get(artgen_reference.MORE_IMAGES_KEY, [])
        for image in [reference.get("image"), *(more if isinstance(more, list) else [more])]:
            if not isinstance(image, str) or image not in files:
                raise OrderError(f"the reference picture {image!r} of {what} is not one of the order's \"files\"")


def _node_types():
    types = set(EXTRA_NODE_TYPES)
    for path in artgen_comfyui.ENGINE_WORKFLOWS.glob("*.json"):
        if not path.name.endswith(".inputs.json"):
            types.update(node["class_type"] for node in artgen_preset.read_json(path).values())
    return types


def _targets(value, what):
    """The [node id, input name] pairs of a named input, as artgen_comfyui.Workflow.targets reads them."""
    targets = value if isinstance(value, list) and value and isinstance(value[0], list) else [value]
    if not all(isinstance(one, list) and len(one) == 2 and all(isinstance(part, str) for part in one) for one in targets):
        raise OrderError(f"{what} must be [node id, input name], or a list of them")
    return targets


def _check_workflow(name, data, node_types):
    """A graph of an order may save only under a plain name and load only the picture the service uploads for the run."""
    what = f"the workflow '{name}'"
    _object(data, what, WORKFLOW_KEYS)
    graph = _object(data.get("graph"), f"the \"graph\" of {what}")
    inputs = _object(data.get("inputs"), f"the \"inputs\" of {what}")
    loaders = set()
    for node_id, node in graph.items():
        _object(node, f"node {node_id!r} of {what}")
        kind = node.get("class_type")
        if not isinstance(kind, str) or kind not in node_types:
            raise OrderError(f"{what} has a node of the type {kind!r}: an order may use only the types of the engine's workflows "
                             f"and {', '.join(EXTRA_NODE_TYPES)}")
        values = _object(node.get("inputs"), f"the \"inputs\" of node {node_id!r} of {what}")
        if PREFIX_INPUT in values and not (isinstance(values[PREFIX_INPUT], str) and PREFIX.fullmatch(values[PREFIX_INPUT])):
            raise OrderError(f"{what}: the \"{PREFIX_INPUT}\" of node {node_id!r} must be a plain name of A-Z a-z 0-9 _ -")
        if kind == LOADER_TYPE:
            loaders.add(node_id)
    loaded = set()
    for key, value in inputs.items():
        where = f"{what}: the input {key!r}"
        if key == artgen_preset.KIND_KEY:
            if not isinstance(value, str):
                raise OrderError(f"{where} must be a text")
        elif key == artgen_preset.REFERENCE_KEY:
            for mapped in _object(value, where).values():
                _name(mapped, f"a workflow of the \"reference\" of {what}")
        elif key == artgen_comfyui.OUTPUT_INPUT:
            if not isinstance(value, str) or value not in graph:
                raise OrderError(f"{where} must be the id of a node of the graph")
        else:
            for node_id, input_name in _targets(value, where):
                loads = node_id in loaders and input_name == LOADER_INPUT
                if input_name == PREFIX_INPUT or (loads and key != artgen_comfyui.REFERENCE_IMAGE_INPUT):
                    raise OrderError(f"{where} sets the \"{input_name}\" of node {node_id!r}, which names a file of the machine")
                if loads:
                    loaded.add(node_id)
    for node_id in sorted(loaders - loaded):
        raise OrderError(f"{what}: the {LOADER_TYPE} node {node_id!r} is not set by the input '{artgen_comfyui.REFERENCE_IMAGE_INPUT}', "
                         "so it would load a file of the machine")


def parse_order(text):
    """The Order of a text with the marker line; an OrderError for everything the contract refuses."""
    lines, mark = _lines(text)
    if mark is None:
        raise OrderError(f"no line 'artgen-order: {VERSION}' starts the order")
    version = MARKER.fullmatch(lines[mark].strip()).group(1)
    if version != str(VERSION):
        raise OrderError(f"the order is of the version {version}, and this engine reads {VERSION}")
    try:
        data = json.loads("\n".join(lines[mark + 1:]))
    except (ValueError, RecursionError) as error:
        raise OrderError(f"what follows the marker is not one JSON object: {error}") from error
    _object(data, "what follows the marker", ORDER_KEYS)
    _check_values(data)
    app = data.get("app", "")
    if "app" in data and not (isinstance(app, str) and artgen_store.is_app_name(app)):
        raise OrderError(f"\"app\" must be 1 to 40 of A-Z a-z 0-9 _ -, no Windows device and not '{artgen_store.INBOX}', not {app!r}")
    preset = _name(data.get("preset"), "\"preset\"")
    items = _items(data)
    seed = data.get("seed")
    if "seed" in data and not (type(seed) is int and 0 <= seed < artgen_service.SEED_LIMIT):
        raise OrderError(f"\"seed\" must be a non-negative integer below 2**63, not {seed!r}")
    files = _files(data)
    presets = _named(data, "presets", MAX_PRESETS)
    for name, content in presets.items():
        _check_preset(name, content, files)
    workflows = _named(data, "workflows", MAX_WORKFLOWS)
    node_types = _node_types()
    for name, content in workflows.items():
        _check_workflow(name, content, node_types)
    return Order(app, preset, items, presets, {name: (content["graph"], content["inputs"]) for name, content in workflows.items()}, files, seed)


def _json_bytes(value):
    return (json.dumps(value, indent=2) + "\n").encode("utf-8")


def materialise(order, root):
    """Writes the order's presets, workflows and pictures as an app's under `root`, which must be empty or new."""
    root = Path(root)
    if root.exists() and (not root.is_dir() or any(root.iterdir())):
        raise OrderError(f"{root} is not an empty folder")
    contents = {f"artgen/presets/{name}.json": _json_bytes(preset) for name, preset in order.presets.items()}
    for name, (graph, inputs) in order.workflows.items():
        contents[f"artgen/workflows/{name}.json"] = _json_bytes(graph)
        contents[f"artgen/workflows/{name}.inputs.json"] = _json_bytes(inputs)
    contents.update(order.files)
    try:
        root.mkdir(parents=True, exist_ok=True)
        real = root.resolve()
        targets = {(real / path).resolve(): content for path, content in contents.items()}
        outside = [target for target in targets if not target.is_relative_to(real)]
        if outside:
            raise OrderError(f"{outside[0]} is outside {real}")
        for target, content in targets.items():
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(content)
    except OSError as error:
        raise OrderError(f"the order cannot be written under {root}: {error}") from error
