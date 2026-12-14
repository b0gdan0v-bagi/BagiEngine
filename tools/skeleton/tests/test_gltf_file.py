"""The `.glb` reader: what it decodes and what it refuses in a file that is not to be trusted."""

import json
import struct

import pytest

from gltf_file import MAX_DECODED_NUMBERS, GltfFile
from make_gltf_fixtures import FLOAT, SHORT, UNSIGNED_BYTE, UNSIGNED_SHORT, Glb, pack
from skeleton_xml import SkeletonError


def pairs() -> Glb:
    """One accessor, three VEC2 floats."""
    glb = Glb()
    glb.accessor("VEC2", FLOAT, [(1, 2), (3, 4), (5, 6)])
    return glb


def refusal(content: bytes, read=None) -> str:
    """The sentence a file is refused with, on opening or on `read`."""
    with pytest.raises(SkeletonError) as caught:
        file = GltfFile(content)
        if read is not None:
            read(file)
    return str(caught.value)


def read_pairs(file: GltfFile) -> list:
    return file.floats(0, "VEC2", "here")


def test_a_strided_view_and_normalized_integers_decode_to_their_numbers():
    glb = Glb()
    glb.accessor("VEC2", SHORT, [(32767, -32768), (0, -32767)], normalized=True, stride=12)
    glb.accessor("VEC4", UNSIGNED_BYTE, [(255, 0, 51, 0)], normalized=True)
    glb.accessor("SCALAR", UNSIGNED_SHORT, [0, 65535])
    file = GltfFile(glb.bytes())
    assert file.floats(0, "VEC2", "here") == [(1.0, -1.0), (0.0, -1.0)]
    assert file.floats(1, "VEC4", "here") == [pytest.approx((1.0, 0.0, 0.2, 0.0))]
    assert file.uints(2, "SCALAR", "here") == [(0,), (65535,)]
    with pytest.raises(SkeletonError, match="floats or normalized"):
        file.floats(2, "SCALAR", "here")


@pytest.mark.parametrize(
    "content, sentence",
    [
        (b"glTF", "shorter than a glb header"),
        (b"PK\x03\x04" + bytes(20), "not a .glb file"),
        (pairs().bytes()[:-4], "the header says"),
        (struct.pack("<4sIIII", b"glTF", 2, 20, 400, 0x4E4F534A), "a chunk runs past the end"),
        (struct.pack("<4sIIII", b"glTF", 2, 20, 0, 0x004E4942), "the first chunk is not JSON"),
        (pack(b"{"), "does not parse"),
        (pack(b"[" * 100000), "does not parse"),
        (pack(b'{"asset":{"version":"1.0"}}'), "only 2.x"),
    ],
    ids=["short", "magic", "truncated", "chunk size", "no json", "broken json", "deep json", "old version"],
)
def test_a_broken_container_is_one_refusal(content, sentence):
    assert sentence in refusal(content)


def view(**changes):
    def change(glb: Glb) -> None:
        glb.document["bufferViews"][0].update(changes)

    return change


def accessor(**changes):
    def change(glb: Glb) -> None:
        glb.document["accessors"][0].update(changes)

    return change


@pytest.mark.parametrize(
    "change, sentence",
    [
        (view(byteLength=400), "bufferView 0: it runs past"),
        (view(byteOffset=-4), "a negative number"),
        (view(byteStride=4), "byteStride of 4"),
        (view(buffer=1), "index 1 is out of range"),
        (accessor(bufferView=1), "index 1 is out of range"),
        (accessor(bufferView=-1), "index -1 is out of range"),
        (accessor(byteOffset=8), "do not fit"),
        (accessor(count=10**12), "do not fit"),
        (accessor(count=1e300), "do not fit"),
        (accessor(count=0), "no elements"),
        (accessor(sparse={}), "sparse"),
        (accessor(componentType=5124), "unknown componentType"),
        (accessor(type="VEC3"), "the type is not VEC2"),
        (accessor(normalized=True), "cannot be normalized"),
    ],
    ids=lambda value: value if isinstance(value, str) else "",
)
def test_an_accessor_that_leaves_its_bytes_is_refused_before_it_is_read(change, sentence):
    glb = pairs()
    change(glb)
    assert sentence in refusal(glb.bytes(), read_pairs)


@pytest.mark.parametrize("index", [1, -1, 0.5, "0"])
def test_an_index_that_names_no_accessor_is_refused(index):
    assert "here" in refusal(pairs().bytes(), lambda file: file.floats(index, "VEC2", "here"))


def test_a_number_that_is_not_finite_is_refused():
    glb = Glb()
    glb.accessor("SCALAR", FLOAT, [float("nan")])
    assert "not finite" in refusal(glb.bytes(), lambda file: file.floats(0, "SCALAR", "here"))
    assert "finite numbers" in refusal(pack(b'{"asset":{"version":"2.0"},"nodes":[{"translation":[0,1e999,0]}]}'))


def test_a_limit_of_the_reader_of_an_accessor_holds_after_another_read_it():
    file = GltfFile(pairs().bytes())
    file.floats(0, "VEC2", "here")
    with pytest.raises(SkeletonError, match="the limit here is 2"):
        file.floats(0, "VEC2", "here", limit=2)


def test_accessors_over_shared_bytes_stop_at_the_budget():
    glb = Glb()
    count = 1 << 16
    shared = glb.view(bytes(count * 64))
    for _ in range(MAX_DECODED_NUMBERS // (count * 16) + 1):
        glb.add("accessors", {"bufferView": shared, "componentType": FLOAT, "count": count, "type": "MAT4"})

    def read_all(file: GltfFile) -> None:
        for index in range(len(glb.document["accessors"])):
            file.floats(index, "MAT4", "here")

    assert "hold more than" in refusal(glb.bytes(), read_all)


@pytest.mark.parametrize(
    "document, sentence",
    [
        ({"extensionsRequired": ["KHR_draco_mesh_compression"]}, "KHR_draco_mesh_compression"),
        ({"buffers": [{"byteLength": 4, "uri": "mesh.bin"}]}, "has a uri"),
        ({"buffers": [{"byteLength": 4}, {"byteLength": 4}]}, "more than one buffer"),
        ({"buffers": [{"byteLength": 4}]}, "the binary chunk has 0"),
        ({"nodes": [{"children": [1]}, {"children": [0]}]}, "cycle"),
        ({"nodes": [{"children": [2]}, {"children": [2]}, {}]}, "two parents"),
        ({"nodes": [{"children": [-1]}]}, "out of range"),
        ({"nodes": [{"mesh": 0}]}, "out of range"),
        ({"nodes": [{}], "skins": [{"joints": [1]}]}, "out of range"),
        ({"meshes": [{"primitives": [{"material": 0}]}]}, "out of range"),
        ({"animations": [{"samplers": [], "channels": [{"sampler": 0}]}]}, "out of range"),
        ({"nodes": 3}, "expected a list"),
    ],
    ids=lambda value: value if isinstance(value, str) else "",
)
def test_a_document_that_points_outside_itself_is_refused(document, sentence):
    assert sentence in refusal(pack(json.dumps({"asset": {"version": "2.0"}} | document).encode()))


def test_the_nodes_come_parents_first_and_a_long_chain_needs_no_recursion():
    count = 5000
    nodes = [{"children": [index - 1]} if index else {} for index in range(count)]
    file = GltfFile(pack(json.dumps({"asset": {"version": "2.0"}, "nodes": nodes}).encode()))
    assert file.order == list(range(count - 1, -1, -1))
    assert file.nodes[0].parent == 1
