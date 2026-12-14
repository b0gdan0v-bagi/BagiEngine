"""The glTF importer over the built rigs: the fixtures against their expected files, hand-computed bones and weights, refusals and warnings."""

import math
import os
import subprocess
import sys

import pytest

import gltf_import
from conftest import TESTS_DIR, TOOL_DIR
from gltf_file import GltfFile
from gltf_math import Affine, decompose
from json_reads import Warnings
from make_gltf_fixtures import FIXTURES, FLOAT, UNSIGNED_BYTE, Glb, about, columns, matrix, node, primitive
from skeleton_xml import SkeletonError, render

TRIANGLE = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)]
UVS = [(0.0, 1.0), (1.0, 1.0), (0.0, 0.0)]
ALL_ON_FIRST = [(1.0, 0.0, 0.0, 0.0)] * 3
NO_JOINT = [(0, 0, 0, 0)] * 3


def chain(joints=NO_JOINT, weights=ALL_ON_FIRST, bones: int = 2, child: dict | None = None, mesh: bool = True) -> Glb:
    """A chain of `bones` joints one unit apart along +Y, bound where they stand, and a triangle skinned to them."""
    glb = Glb()
    for number in range(bones):
        members = {"children": [number + 1]} if number + 1 < bones else {}
        place = {"translation": (0.0, 1.0, 0.0)} if number else {}
        glb.add("nodes", node(f"b{number}", **place, **members, **(child or {} if number == 1 else {})))
    binds = [columns(matrix((0.0, -float(number), 0.0))) for number in range(bones)]
    glb.add("skins", {"joints": list(range(bones)), "inverseBindMatrices": glb.accessor("MAT4", FLOAT, binds)})
    if mesh:
        index = glb.add("meshes", {"primitives": [primitive(glb, TRIANGLE, UVS, [0, 1, 2], joints, weights)]})
        glb.add("nodes", node("skin", mesh=index, skin=0))
    return glb


def convert(content: bytes) -> tuple[object, list[str]]:
    warnings = Warnings()
    skeleton = gltf_import.Converter(GltfFile(content), 100.0, "", warnings).convert("out")
    render(skeleton)  # what these tests convert must be writable too
    return skeleton, warnings.lines()


def refusal(content: bytes) -> str:
    with pytest.raises(SkeletonError) as caught:
        convert(content)
    return str(caught.value)


@pytest.mark.parametrize("name", FIXTURES)
def test_a_committed_fixture_is_what_the_builder_writes_and_converts_to_its_expected_file(name, tmp_path, capsys):
    fixture = TESTS_DIR / "fixtures" / f"{name}.glb"
    assert fixture.read_bytes() == FIXTURES[name]()
    expected = TESTS_DIR / "expected" / f"{name}.skeleton.xml"
    output = tmp_path / expected.name
    assert gltf_import.main([str(fixture), "-o", str(output)]) == 0
    assert output.read_bytes() == expected.read_bytes()
    assert capsys.readouterr().err == ""


def test_the_bytes_do_not_depend_on_the_order_of_a_hash(tmp_path):
    outputs = []
    for seed in ("1", "2"):
        output = tmp_path / seed / "gltf_rig.skeleton.xml"
        output.parent.mkdir()
        command = [sys.executable, str(TOOL_DIR / "gltf_import.py"), str(TESTS_DIR / "fixtures" / "gltf_rig.glb"), "-o", str(output)]
        subprocess.run(command, check=True, capture_output=True, env=os.environ | {"PYTHONHASHSEED": seed})
        outputs.append(output.read_bytes())
    assert outputs[0] == outputs[1]


def test_bones_are_where_the_rest_pose_puts_them_whatever_the_armature_and_the_roll():
    skeleton, lines = convert(FIXTURES["gltf_rig"]())
    root, mid, tip = skeleton.bones
    assert lines == []
    assert [(bone.name, bone.parent) for bone in skeleton.bones] == [("root", -1), ("mid", 0), ("tip", 1)]
    # The armature at (0.2, 0.4), turned 30 and halved; the root starts at (0.3, 0.2) in it and heads 10 degrees left of +Y
    turn = math.radians(30.0)
    x = 0.2 + 0.5 * (0.3 * math.cos(turn) - 0.2 * math.sin(turn))
    y = 0.4 + 0.5 * (0.3 * math.sin(turn) + 0.2 * math.cos(turn))
    assert (root.x, root.y) == pytest.approx((100 * x, -100 * y), abs=1e-4)
    # +Y is 90 degrees, so the root heads 90 + 30 + 10; the engine negates it. The armature's scale is in the places, not in the bone
    assert (root.rotation, root.scaleX, root.scaleY) == (-130, 1, 1)
    # A unit of the armature along the root is half a metre; mid turns 30 from it at bind and 25 more at rest, and is stretched
    assert (mid.x, mid.y, mid.rotation, mid.scaleX, mid.scaleY, mid.shearY) == (50, 0, -55, 1.5, 1, 0)
    # tip keeps its bind place in mid: 0.8 of the armature along it, turned 55 degrees to the right
    assert (tip.x, tip.y, tip.rotation, tip.scaleX, tip.scaleY, tip.shearY) == (40, 0, 55, 1, 1, 0)


def test_a_weighted_point_is_given_from_each_bone_as_it_was_bound():
    skeleton, _ = convert(FIXTURES["gltf_rig"]())
    body = skeleton.skins[0].entries[0].attachment
    # The third vertex: 0.1 to the left of mid's head in the world. From mid it is that; from the root, 0.5 along and then
    # turned by the 30 degrees between the two
    assert body.influenceCounts == [1, 1, 2, 2, 2, 2]
    by_root, by_mid = body.influences[2:4]
    assert (by_root.bone, by_root.weight, by_mid.bone, by_mid.weight) == (0, 0.25, 1, 0.75)
    half = math.radians(30.0)
    assert (by_root.x, by_root.y) == pytest.approx((100 * (0.5 - 0.1 * math.sin(half)), -100 * 0.1 * math.cos(half)), abs=1e-4)
    assert (by_mid.x, by_mid.y) == pytest.approx((0, -10), abs=1e-4)
    # The slot sits on the bone that moves the mesh the most: root weighs 2.5 of the six vertices, mid 2.0, tip 1.5
    assert [slot.bone for slot in skeleton.slots] == [0, 2]


def test_a_mirrored_bone_keeps_the_mirror_as_a_negative_scale():
    skeleton, lines = convert(chain(child={"scale": (-1.0, 1.0, 1.0)}).bytes())
    child = skeleton.bones[1]
    assert (child.x, child.y, child.rotation, child.scaleX, child.scaleY, child.shearY) == (100, 0, 0, 1, -1, 0)
    assert lines == []


def test_a_turn_out_of_the_drawing_plane_warns_and_drops_the_depth():
    _, lines = convert(chain(child={"rotation": about(0, 30.0)}).bytes())
    assert lines == ["warning: bone 'b1': it turns out of the drawing plane, depth is dropped"]


@pytest.mark.parametrize(
    "content, sentence",
    [
        (Glb().bytes(), "skin at least one mesh"),
        (chain(child={"scale": (0.0, 1.0, 1.0)}).bytes(), "bone 'b1': its setup scale is 0"),
        (chain(weights=[(0.0, 0.0, 0.0, 0.0)] * 3).bytes(), "vertex 0 has no weight"),
        (chain(joints=[(7, 0, 0, 0)] * 3).bytes(), "names the joint 7, the skin has 2"),
        (chain(weights=[(-1.0, 2.0, 0.0, 0.0)] * 3).bytes(), "negative weight"),
    ],
    ids=["no skin", "zero scale", "no weight", "joint out of range", "negative weight"],
)
def test_a_rig_the_skeleton_cannot_hold_is_one_refusal(content, sentence):
    assert sentence in refusal(content)


def test_two_bones_of_one_name_are_refused():
    glb = chain()
    glb.document["nodes"][1]["name"] = "b0"
    assert "bone 'b0': the name is used twice" in refusal(glb.bytes())


def test_the_four_largest_of_more_weights_are_kept_and_add_up_to_1():
    glb = chain(joints=[(0, 1, 2, 3)] * 3, weights=[(0.2, 0.03, 0.2, 0.1)] * 3, bones=6)
    attributes = glb.document["meshes"][0]["primitives"][0]["attributes"]
    attributes["JOINTS_1"] = glb.accessor("VEC4", UNSIGNED_BYTE, [(4, 5, 0, 0)] * 3)
    attributes["WEIGHTS_1"] = glb.accessor("VEC4", FLOAT, [(0.3, 0.02, 0.0, 0.0)] * 3)
    skeleton, lines = convert(glb.bytes())
    attachment = skeleton.skins[0].entries[0].attachment
    assert attachment.influenceCounts == [4, 4, 4]
    assert [influence.bone for influence in attachment.influences[:4]] == [0, 2, 3, 4]
    assert [influence.weight for influence in attachment.influences[:4]] == pytest.approx([0.25, 0.25, 0.125, 0.375])
    assert lines == ["warning: mesh node 'skin': more than 4 bones move a vertex, the 4 largest weights are kept"]


def test_a_mesh_that_no_bone_moves_is_skipped():
    glb = chain()
    mesh = glb.add("meshes", {"primitives": [primitive(glb, TRIANGLE, UVS, [0, 1, 2])]})
    glb.add("nodes", node("loose", mesh=mesh))
    skeleton, lines = convert(glb.bytes())
    assert [slot.name for slot in skeleton.slots] == ["skin"]
    assert lines == ["warning: mesh node 'loose': no bone moves it (it is not skinned and not under a bone), skipped"]


def test_each_primitive_is_a_slot_and_one_that_is_no_triangle_list_is_skipped():
    glb = chain()
    primitives = glb.document["meshes"][0]["primitives"]
    primitives.append(primitives[0] | {"mode": 1})
    primitives.append({key: value for key, value in primitives[0].items() if key != "indices"})
    skeleton, lines = convert(glb.bytes())
    assert [(slot.name, slot.attachment) for slot in skeleton.slots] == [("skin", "skin"), ("skin#2", "skin#2")]
    assert skeleton.skins[0].entries[1].attachment.triangles == [0, 1, 2]
    assert lines == ["warning: mesh node 'skin#1': a primitive that is not a list of triangles is skipped"]


def test_a_mesh_without_uvs_is_refused():
    glb = chain()
    del glb.document["meshes"][0]["primitives"][0]["attributes"]["TEXCOORD_0"]
    assert "no TEXCOORD_0" in refusal(glb.bytes())


@pytest.mark.parametrize(
    "local",
    [
        Affine((2.0, 0.0), (0.0, 3.0), (0.0, 0.0)),
        Affine((0.6, 0.8), (-1.0, 0.5), (0.0, 0.0)),
        Affine((0.0, 1.0), (1.0, 0.0), (0.0, 0.0)),
        Affine((-1.0, 0.1), (-0.4, -2.0), (0.0, 0.0)),
    ],
    ids=["scaled", "sheared", "mirrored", "turned past a half"],
)
def test_a_decomposed_local_map_is_the_map_the_engine_builds_from_it(local):
    rotation, scale_x, scale_y, shear_y = decompose(local)
    x, y = math.radians(rotation), math.radians(rotation + shear_y)
    assert (math.cos(x) * scale_x, math.sin(x) * scale_x) == pytest.approx(local.x_axis)
    assert (-math.sin(y) * scale_y, math.cos(y) * scale_y) == pytest.approx(local.y_axis)
    assert -180.0 < shear_y <= 180.0


@pytest.mark.parametrize("scale", ["0", "-1", "nan", "inf"])
def test_a_scale_that_is_no_positive_number_is_a_bad_command_line(scale, tmp_path):
    with pytest.raises(SystemExit) as caught:
        gltf_import.main([str(tmp_path / "in.glb"), "-o", str(tmp_path / "out.skeleton.xml"), "--scale", scale])
    assert caught.value.code == 2


def test_the_scale_and_the_prefix_of_the_command_line_apply(tmp_path, capsys):
    output = tmp_path / "out.skeleton.xml"
    fixture = str(TESTS_DIR / "fixtures" / "gltf_rig.glb")
    assert gltf_import.main([fixture, "-o", str(output), "--scale", "10", "--sprite-prefix", "hero/"]) == 0
    assert capsys.readouterr().out.splitlines() == ["hero/body", "hero/hand"]
    assert 'name="mid" parent="0" x="5"' in output.read_text(encoding="utf-8")
