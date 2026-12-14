"""The importer over hand-written exports: the fixtures against their expected files, the refusals and the warnings."""

import json

import pytest

import spine_import
from conftest import TESTS_DIR
from skeleton_xml import render

FIXTURES = sorted((TESTS_DIR / "fixtures").glob("*.json"))


def export(**parts) -> dict:
    """A small good export: a root bone, one slot and its region; a part given replaces the whole key."""
    base = {
        "skeleton": {"spine": "4.1.24"},
        "bones": [{"name": "root"}],
        "slots": [{"name": "body", "bone": "root", "attachment": "body"}],
        "skins": [{"name": "default", "attachments": {"body": {"body": {"width": 4, "height": 2}}}}],
    }
    return base | parts


# One triangle over the root; `weighted` gives its first vertex the influences asked for and the others the root alone
UVS = [0, 0, 1, 0, 0, 1]
MESH = {"type": "mesh", "uvs": UVS, "triangles": [0, 1, 2], "vertices": [0, 0, 1, 0, 0, 1]}
ROOT_ONLY = [1, 0, 0, 0, 1]


def weighted(*influences: tuple) -> dict:
    first = [len(influences), *(number for influence in influences for number in influence)]
    return MESH | {"vertices": first + ROOT_ONLY + ROOT_ONLY}


def meshes(**attachments) -> list:
    return [{"name": "default", "attachments": {"body": attachments}}]


def only_bones(*bones: dict) -> dict:
    return export(bones=list(bones), slots=[], skins=[])


def skin_of(**attachment) -> list:
    return [{"name": "default", "attachments": {"body": {"body": attachment}}}]


def run(tmp_path, source, *flags) -> tuple[int, object]:
    path = tmp_path / "in.json"
    path.write_bytes(source if isinstance(source, bytes) else json.dumps(source).encode("utf-8"))
    output = tmp_path / "out.skeleton.xml"
    return spine_import.main([str(path), "-o", str(output), *flags]), output


def convert(source: dict, prefix: str = "") -> tuple[object, list[str]]:
    warnings = spine_import.Warnings()
    skeleton = spine_import.Converter(source, prefix, warnings).convert("out")
    render(skeleton)  # what these tests convert must be writable too
    return skeleton, warnings.lines()


@pytest.mark.parametrize("fixture", FIXTURES, ids=lambda path: path.stem)
def test_a_fixture_converts_to_its_expected_file_with_no_warning(fixture, tmp_path, capsys):
    expected = TESTS_DIR / "expected" / f"{fixture.stem}.skeleton.xml"
    output = tmp_path / expected.name
    assert spine_import.main([str(fixture), "-o", str(output)]) == 0
    assert output.read_bytes() == expected.read_bytes()
    assert capsys.readouterr().err == ""


def test_the_sprites_are_printed_once_each_with_the_prefix(tmp_path, capsys):
    skins = [
        {"name": "default", "attachments": {"body": {"body": {"width": 1, "height": 1}}}},
        {"name": "red", "attachments": {"body": {"body": {"path": "body", "width": 1, "height": 1}, "hat": {"name": "hats/red", "width": 1, "height": 1}}}},
    ]
    code, output = run(tmp_path, export(skins=skins), "--sprite-prefix", "hero/")
    assert code == 0
    assert capsys.readouterr().out.splitlines() == ["hero/body", "hero/hats/red"]
    assert 'sprite="hero/hats/red"' in output.read_text(encoding="utf-8")


def test_check_writes_nothing_and_tells_a_difference(tmp_path):
    code, output = run(tmp_path, export(), "--check")
    assert code == 1 and not output.exists()
    assert run(tmp_path, export())[0] == 0
    assert run(tmp_path, export(), "--check")[0] == 0
    before = output.read_bytes()
    assert run(tmp_path, export(bones=[{"name": "root", "x": 1}]), "--check")[0] == 1
    assert output.read_bytes() == before


def test_the_output_is_the_same_bytes_every_time(tmp_path):
    _, output = run(tmp_path, export())
    first = output.read_bytes()
    run(tmp_path, export())
    assert output.read_bytes() == first
    assert b"\r" not in first


@pytest.mark.parametrize(
    "source, place, sentence",
    [
        (b"{not json", "export", "not a JSON export"),
        (b"[1, 2]", "export", "expected an object"),
        (b"[" * 100000, "export", "not a JSON export"),
        ({"skeleton": {"spine": "4.1"}}, "bones", "no bones"),
        (export(skeleton={"spine": "3.7.94"}), "skeleton", "3.8 or later"),
        (export(bones=[{"name": "arm", "parent": "root"}, {"name": "root"}]), "bone 'arm'", "not a bone before it"),
        (only_bones(*({"name": f"b{number}"} for number in range(257))), "skeleton", "the limit is 256"),
        (export(bones=[{"name": "root"}, {"name": "root"}]), "bone 'root'", "used twice"),
        (only_bones({"name": "кость" * 7}), "bone", "70 bytes"),
        (only_bones({"name": "a\nb"}), "bone 'a\\nb'", "cannot hold"),
        (export(bones=[{"name": "root", "x": float("nan")}]), "bone 'root'", "not a finite number"),
        (export(bones=[{"name": "root", "x": "1"}]), "bone 'root' x", "expected a number"),
        (export(bones=[{"name": "root", "transform": "sideways"}]), "bone 'root'", "unknown transform mode"),
        (export(slots=[{"name": "body", "bone": "leg"}]), "slot 'body'", "no bone 'leg'"),
        (export(slots=[{"name": "body", "bone": "root", "color": "red"}]), "slot 'body' color", "not a colour"),
        (export(skins={"default": {}}), "export skins", "expected a list"),
        (export(skins=[{"name": "default", "attachments": {"tail": {}}}]), "skin 'default'", "no slot 'tail'"),
        (export(skins=skin_of(width=4)), "skin 'default' slot 'body' attachment 'body'", "without 'width' and 'height'"),
        (export(skins=skin_of(**MESH | {"vertices": [0, 0, 1, 0]})), "skin 'default' slot 'body' attachment 'body'", "do not fit"),
        (export(skins=skin_of(**MESH | {"vertices": [0] * 7})), "skin 'default' slot 'body' attachment 'body'", "end early or have no bone"),
        (export(skins=skin_of(**MESH | {"vertices": ROOT_ONLY * 3 + [0]})), "skin 'default' slot 'body' attachment 'body'", "1 numbers are left"),
        (export(skins=skin_of(**weighted((1, 0, 0, 1)))), "skin 'default' slot 'body' attachment 'body'", "the bone 1, which does not exist"),
        (export(skins=skin_of(**weighted((0.5, 0, 0, 1)))), "skin 'default' slot 'body' attachment 'body' vertex 0", "whole number"),
        (export(skins=skin_of(**weighted((0, 0, 0, 0)))), "skin 'default' slot 'body' attachment 'body'", "vertex 0 has no weight"),
        (export(skins=skin_of(**weighted((0, 0, 0, -1)))), "skin 'default' slot 'body' attachment 'body'", "not a positive number"),
        (export(skins=skin_of(**MESH | {"triangles": [0, 1, 3]})), "skin 'default' slot 'body' attachment 'body'", "vertex of a triangle 3 does not exist"),
        (export(skins=skin_of(**MESH | {"uvs": [0, 0, 1]})), "skin 'default' slot 'body' attachment 'body'", "do not fit"),
        (export(skins=meshes(body={"type": "linkedmesh", "parent": "gone"})), "skin 'default' slot 'body' attachment 'body'", "no parent mesh 'gone'"),
        (export(skins=meshes(body={"type": "linkedmesh", "parent": "body", "skin": "gone"})), "skin 'default' slot 'body' attachment 'body'", "skin 'gone'"),
        (export(skins=meshes(a={"type": "linkedmesh", "parent": "b"}, b={"type": "linkedmesh", "parent": "a"})), "skin 'default' slot 'body' attachment", "cycle"),
        (export(skins=meshes(a={"type": "linkedmesh", "parent": "b"}, b={"width": 1, "height": 1})), "skin 'default' slot 'body' attachment 'b'", "not a mesh"),
    ],
)
def test_a_refusal_is_one_line_and_no_file(tmp_path, capsys, source, place, sentence):
    code, output = run(tmp_path, source)
    errors = capsys.readouterr().err.splitlines()
    assert code == 1 and not output.exists()
    assert len(errors) == 1
    assert errors[0].startswith(f"error: {place}") and sentence in errors[0]


def test_a_bad_command_line_is_exit_2(tmp_path):
    with pytest.raises(SystemExit) as raised:
        spine_import.main([str(tmp_path / "in.json"), "-o", str(tmp_path / "out.xml")])
    assert raised.value.code == 2
    assert spine_import.main([str(tmp_path / "missing.json"), "-o", str(tmp_path / "out.skeleton.xml")]) == 2


@pytest.mark.parametrize(
    "source, warning",
    [
        (export(ik=[{"name": "leg"}]), "ik: constraints are not supported"),
        (export(constraints=[{"name": "leg"}]), "constraints: constraints are not supported"),
        (export(particles=[]), "'particles': an unknown part"),
        (export(skeleton={"spine": "4.3.0"}), "newer than 4.2"),
        (export(skeleton={}), "no readable Spine version"),
        (export(bones=[{"name": "root", "skin": True}]), "bone 'root': is active only with its skin"),
        (export(slots=[{"name": "body", "bone": "root", "blend": "screen"}]), "slot 'body': the screen blend"),
        (export(slots=[{"name": "body", "bone": "root", "dark": "ff0000"}]), "slot 'body': the two-colour tint"),
        (export(skins=[{"name": "default"}, {"name": "red", "transform": ["a"]}]), "skin 'red': its 'transform' constraints"),
        (export(skins=skin_of(type="hologram")), "attachment 'body': an attachment of the type 'hologram'"),
        (export(skins=skin_of(type="boundingbox")), "skin 'default' slot 'body' attachment 'body': an attachment of the type 'boundingbox'"),
        (export(skins=skin_of(type="path")), "an attachment of the type 'path'"),
        (export(skins=skin_of(type="point")), "an attachment of the type 'point'"),
        (export(skins=skin_of(type="clipping")), "an attachment of the type 'clipping'"),
        (export(skins=skin_of(width=1, height=1, sequence={"count": 3})), "attachment 'body': a sequence"),
    ],
)
def test_what_the_format_cannot_hold_is_a_named_warning(source, warning):
    lines = convert(source)[1]
    assert len(lines) == 1
    assert lines[0].startswith("warning: ") and warning in lines[0]


@pytest.mark.parametrize("mode, engine", [("noRotationOrReflection", "NoRotation"), ("noScaleOrReflection", "NoScale")])
def test_a_reflection_above_a_mode_that_drops_it_is_a_warning(mode, engine):
    bones = [{"name": "root", "scaleX": -1}, {"name": "middle", "parent": "root"}, {"name": "tip", "parent": "middle", "inherit": mode}]
    skeleton, lines = convert(export(bones=bones))
    assert skeleton.bones[2].inherit == engine
    assert len(lines) == 1 and lines[0].startswith("warning: bone 'tip'")
    assert convert(export(bones=[{"name": "root"}, {"name": "tip", "parent": "root", "transform": mode}]))[1] == []


def test_the_default_skin_is_made_when_the_export_has_none():
    skeleton, _ = convert(export(skins=[{"name": "red"}]))
    assert [skin.name for skin in skeleton.skins] == ["default", "red"]


def test_the_four_largest_of_more_weights_are_kept_and_add_up_to_1():
    bones = [{"name": "root"}, *({"name": f"b{number}", "parent": "root"} for number in range(1, 6))]
    mesh = weighted((0, 0, 0, 0.1), (1, 1, 0, 0.3), (2, 2, 0, 0), (3, 3, 0, 0.05), (4, 4, 0, 0.3), (5, 5, 0, 0.3))
    skeleton, lines = convert(export(bones=bones, skins=skin_of(**mesh)))
    attachment = skeleton.skins[0].entries[0].attachment
    assert attachment.influenceCounts == [4, 1, 1]
    assert [influence.bone for influence in attachment.influences[:4]] == [0, 1, 4, 5]
    assert [influence.weight for influence in attachment.influences[:4]] == pytest.approx([0.1, 0.3, 0.3, 0.3])
    assert lines == ["warning: skin 'default' slot 'body' attachment 'body': more than 4 bones move a vertex, the 4 largest weights are kept"]


def test_a_zero_weight_is_dropped_and_the_rest_are_scaled_to_1():
    skeleton, lines = convert(export(skins=skin_of(**weighted((0, 1, 2, 0), (0, 3, 4, 0.5), (0, 5, 6, 0.25)))))
    attachment = skeleton.skins[0].entries[0].attachment
    assert attachment.influenceCounts == [2, 1, 1] and lines == []
    assert [(influence.x, influence.y) for influence in attachment.influences[:2]] == [(3, -4), (5, -6)]
    assert [influence.weight for influence in attachment.influences[:2]] == pytest.approx([2 / 3, 1 / 3])


def test_a_chain_of_links_takes_the_geometry_and_keeps_its_own_look():
    linked = {"type": "linkedmesh", "parent": "body"}
    skins = [
        {"name": "red", "attachments": {"body": {"body": {"type": "linkedmesh", "parent": "copy", "color": "ff0000ff"}}}},
        {"name": "default", "attachments": {"body": {"body": MESH, "copy": linked | {"path": "other"}}}},
    ]
    skeleton, lines = convert(export(skins=skins))
    mesh, copy = (entry.attachment for entry in skeleton.skins[0].entries)
    red = skeleton.skins[1].entries[0].attachment
    assert lines == []
    for attachment in (copy, red):
        assert (attachment.uvs, attachment.triangles, attachment.positions) == (mesh.uvs, mesh.triangles, mesh.positions)
    assert (copy.sprite, red.sprite, red.color.g) == ("other", "body", 0)
