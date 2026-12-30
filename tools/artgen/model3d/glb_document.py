"""The JSON chunk of a `.glb` written anew. No `bpy`, so that it is tested without Blender."""

import json
import struct

# The file header (magic, version, total length) and the header of a chunk (length, type)
HEADER = struct.Struct("<4sII")
CHUNK = struct.Struct("<II")


def with_document(data, document):
    """The `.glb` `data` with `document` as its first chunk; every later chunk is kept as it is. `data` starts with a header and a
    JSON chunk, which the caller has checked."""
    magic, version, _ = HEADER.unpack_from(data)
    length, kind = CHUNK.unpack_from(data, HEADER.size)
    start = HEADER.size + CHUNK.size
    text = json.dumps(document, separators=(",", ":")).encode("utf-8")
    text += b" " * (-len(text) % 4)
    rest = data[start + length :]
    return HEADER.pack(magic, version, start + len(text) + len(rest)) + CHUNK.pack(len(text), kind) + text + rest
