"""The step 7 to 8 (steps/s0007_node_override_patches.py) over the fixtures of tests/fixtures/node_override_patches/: it removes the `ref` of a node inside `<children>` and changes
nothing else. That the migrated files mean at version 8 what they did is checked in C++ (tests/BECore/ContentMigrationAfterTest.cpp)."""

import importlib.util

import pytest

import migrate
import xmltext
from conftest import TESTS_DIR, TOOL_DIR

FIXTURES = TESTS_DIR / "fixtures" / "node_override_patches"
STEP_FILE = TOOL_DIR / "steps" / "s0007_node_override_patches.py"

_spec = importlib.util.spec_from_file_location("s0007_node_override_patches_under_test", STEP_FILE)
step_module = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(step_module)

PAIRS = ("scene_config", "node_file")


def read(case: str, side: str = "before") -> str:
    return (FIXTURES / f"{case}.{side}.xml").read_text(encoding="utf-8")


@pytest.mark.parametrize("case", PAIRS)
@pytest.mark.parametrize("side", ("before", "after"))
def test_the_step_leaves_a_file_as_it_is(case, side):
    doc = xmltext.parse(read(case, side))
    ctx = migrate.StepContext()
    step_module.run(doc, ctx)
    assert doc.to_text() == read(case, "after")
    assert not ctx.notes and not ctx.failures


@pytest.mark.parametrize("case", PAIRS)
def test_the_tool_runs_step_7_on_a_file_stamped_7_stamps_it_and_a_second_run_finds_nothing(case, tmp_path, capsys):
    target = tmp_path / "config" / "SceneConfig.xml"
    target.parent.mkdir()
    target.write_bytes((FIXTURES / f"{case}.before.xml").read_bytes())
    latest = migrate.build_registry().latest(migrate.ENGINE_TRACK)
    assert migrate.main([str(tmp_path)]) == 0
    assert "config/SceneConfig.xml: 7 to 8 (node-override-patches): no element changed" in capsys.readouterr().out
    assert target.read_text(encoding="utf-8") == read(case, "after").replace('contentVersion="7"', f'contentVersion="{latest}"', 1)
    assert migrate.main([str(tmp_path)]) == 0
    assert "SceneConfig.xml" not in capsys.readouterr().out
    assert migrate.main([str(tmp_path), "--check"]) == 0


def apply(text: str) -> tuple:
    doc = xmltext.parse(text)
    ctx = migrate.StepContext()
    step_module.run(doc, ctx)
    assert not ctx.failures
    return doc.to_text(), [note.text for note in ctx.notes]


def test_a_node_inside_children_loses_its_ref_at_any_depth_and_a_reference_of_the_nodes_keeps_it():
    after, notes = apply(read("nested_ref"))
    assert after == read("nested_ref", "after")
    assert [note.split(" inside <children>")[0] for note in notes] == ['<node ref="nodes/node_file">'] * 5
    assert apply(after) == (after, [])


def test_the_children_of_a_node_file_lose_their_ref_too_and_the_elements_of_a_component_do_not():
    before = '<node name="Box"><children><node ref="a" name="Inner"/></children><components><component type="X"><children><node ref="b"/></children></component></components></node>'
    after, notes = apply(before)
    assert after == before.replace(' ref="a"', "")
    assert len(notes) == 1
