"""The step 6 to 7 (steps/s0006_transform_3d.py) over the fixtures of tests/fixtures/transform_3d/: the output is exactly the `after` file. That the migrated nodes have the boxes of
the `before` files is the C++ test's (tests/BECore/ContentMigrationAfterTest.cpp)."""

import importlib.util

import pytest

import migrate
import xmltext
from conftest import TESTS_DIR, TOOL_DIR

FIXTURES = TESTS_DIR / "fixtures" / "transform_3d"
STEP_FILE = TOOL_DIR / "steps" / "s0006_transform_3d.py"

_spec = importlib.util.spec_from_file_location("s0006_transform_3d_under_test", STEP_FILE)
step_module = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(step_module)

PAIRS = ("scene_config", "node_file", "has_rect", "override", "nothing_to_move", "nested", "turned_ancestor", "rotation", "nested_ref")


def read(case: str, side: str = "before") -> str:
    return (FIXTURES / f"{case}.{side}.xml").read_text(encoding="utf-8")


def apply(text: str):
    doc = xmltext.parse(text)
    ctx = migrate.StepContext()
    step_module.run(doc, ctx)
    return doc.to_text(), ctx


@pytest.mark.parametrize("case", PAIRS)
def test_the_output_is_exactly_the_after_file(case):
    output, ctx = apply(read(case))
    assert not ctx.failures
    assert output == read(case, "after")


def notes_of(case: str, side: str = "before", start: str = "") -> list:
    return [note.text for note in apply(read(case, side))[1].notes if note.text.startswith(start)]


@pytest.mark.parametrize("case", PAIRS)
def test_the_after_file_has_no_box_left_to_move(case):
    assert all("measured from" in note or note.startswith("<node ref=") for note in notes_of(case, "after"))


@pytest.mark.parametrize("case", ("override", "rotation"))
def test_an_after_file_without_nested_nodes_migrates_to_itself(case):
    assert apply(read(case, "after"))[0] == read(case, "after")


def test_an_override_without_a_rect_entry_is_noted_to_be_checked_and_one_with_it_says_its_values_were_ignored():
    notes = notes_of("override", start="TransformComponent")
    assert ["check the instance" in note for note in notes] == [True, True, False, False]
    assert ["of the override, which the engine ignored" in note for note in notes] == [False, False, True, True]


def test_every_override_that_places_or_sizes_an_instance_is_noted_for_the_nodes_nested_in_it():
    notes = notes_of("override", start="<node ref=")
    assert [note.split("the override sets ")[1].split(".")[0] for note in notes] == ["x, width, pivotX", "width, height", "y", "x, height", "pivotX"]


def test_a_reference_inside_children_is_noted_as_the_inline_node_it_loads_as_also_one_that_writes_nothing():
    notes = notes_of("nested_ref", start="<node ref=")
    assert ["inside <children>" in note for note in notes] == [True, True, True, True]
    assert not any("check the instance" in note for note in notes_of("nested_ref"))


def test_every_node_under_a_transform_is_noted_also_one_whose_numbers_stay():
    notes = [note for note in notes_of("nothing_to_move") if "measured from" in note]
    assert ["the same numbers" in note for note in notes] == [True, True]


def test_a_position_that_cannot_be_computed_is_refused_and_the_file_left(tmp_path, capsys):
    target = tmp_path / "config" / "nodes" / "Panel.xml"
    target.parent.mkdir(parents=True)
    target.write_bytes((FIXTURES / "refused_value.before.xml").read_bytes())
    assert migrate.main([str(tmp_path)]) == 2
    assert 'x="left" is not a number' in capsys.readouterr().err
    assert target.read_bytes() == (FIXTURES / "refused_value.before.xml").read_bytes()


def test_a_rotation_that_is_no_number_is_refused_also_where_nothing_is_computed_from_it(tmp_path, capsys):
    target = tmp_path / "config" / "nodes" / "Panel.xml"
    target.parent.mkdir(parents=True)
    target.write_bytes((FIXTURES / "refused_rotation.before.xml").read_bytes())
    assert migrate.main([str(tmp_path)]) == 2
    assert 'rotation="quarter" is not a number' in capsys.readouterr().err
    assert target.read_bytes() == (FIXTURES / "refused_rotation.before.xml").read_bytes()


@pytest.mark.parametrize("text", ["nan", "inf", "1e39", ""])
def test_a_rotation_the_engine_cannot_hold_is_refused(text):
    _, ctx = apply(f'<node name="N"><components><component type="TransformComponent" rotation="{text}"/></components></node>')
    assert len(ctx.failures) == 1


def test_a_value_nothing_is_computed_from_is_not_judged():
    text = '<node name="N"><components><component type="TransformComponent" x="left"/><component type="RectComponent"/></components></node>'
    output, ctx = apply(text)
    assert output == text and not ctx.failures


@pytest.mark.parametrize(
    "text",
    [
        '<element type="UIElement"><components><component type="TransformComponent" width="4"/></components></element>',
        '<node name="N"><component type="TransformComponent" width="4"/></node>',
        '<node name="N"><data><components><component type="TransformComponent" width="4"/></components></data></node>',
        '<node name="N"><components><component type="QuadRendererComponent" width="4"/></components></node>',
    ],
)
def test_only_a_transform_in_the_components_of_a_node_is_matched(text):
    output, ctx = apply(text)
    assert output == text and not ctx.notes and not ctx.failures


def test_a_value_is_moved_as_it_reads_whatever_its_quotes_and_entities():
    output, _ = apply("<node name=\"N\"><components><component type=\"TransformComponent\" width='1&amp;2'/></components></node>")
    assert '<component type="RectComponent" width="1&amp;2"/>' in output


def test_the_tool_runs_step_6_on_a_file_stamped_6_stamps_it_and_a_second_run_finds_nothing(tmp_path, capsys):
    target = tmp_path / "config" / "SceneConfig.xml"
    target.parent.mkdir()
    target.write_bytes((FIXTURES / "scene_config.before.xml").read_bytes())
    latest = migrate.build_registry().latest(migrate.ENGINE_TRACK)
    assert migrate.main([str(tmp_path)]) == 0
    assert "config/SceneConfig.xml: 6 to 7 (transform-3d): 6 elements" in capsys.readouterr().out
    assert target.read_text(encoding="utf-8") == read("scene_config", "after").replace('contentVersion="6"', f'contentVersion="{latest}"', 1)
    assert migrate.main([str(tmp_path)]) == 0
    assert "SceneConfig.xml" not in capsys.readouterr().out
    assert migrate.main([str(tmp_path), "--check"]) == 0
