"""The step 7 to 8 (steps/s0007_node_override_patches.py) over the fixtures of tests/fixtures/node_override_patches/: it changes no element, and the tool only moves the stamp. That
the old override forms mean at version 8 what they did is checked in C++ (tests/BECore/ContentMigrationAfterTest.cpp)."""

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
