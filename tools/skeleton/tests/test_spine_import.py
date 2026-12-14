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
