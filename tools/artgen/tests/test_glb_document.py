"""model3d/glb_document.py: the lengths, the padding and the chunks of a `.glb` whose JSON chunk is written anew."""

import json
import struct
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "model3d"))

from glb_document import with_document  # noqa: E402

BINARY = struct.pack("<II", 6, 0x004E4942) + b"\x00\x01\x02 \xff\x00"


def glb(document, rest):
    text = json.dumps(document).encode()
    text += b" " * (-len(text) % 4)
    return struct.pack("<4sII", b"glTF", 2, 20 + len(text) + len(rest)) + struct.pack("<I4s", len(text), b"JSON") + text + rest


@pytest.mark.parametrize("name", ["", "a", "ab", "abc", "a name longer than the one before it"])
def test_the_new_document_is_padded_counted_and_leaves_the_other_chunks_alone(name):
    document = {"asset": {"version": "2.0"}, "nodes": [{"name": name}]}
    data = with_document(glb({"asset": {"version": "2.0"}, "animations": [{}]}, BINARY), document)
    magic, version, total = struct.unpack_from("<4sII", data)
    length, kind = struct.unpack_from("<I4s", data, 12)
    assert (magic, version, total) == (b"glTF", 2, len(data))
    assert kind == b"JSON" and length % 4 == 0
    chunk = data[20 : 20 + length]
    assert json.loads(chunk) == document
    assert len(chunk) - len(chunk.rstrip(b" ")) < 4
    assert data[20 + length :] == BINARY
