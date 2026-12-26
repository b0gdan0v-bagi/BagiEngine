"""Tests of tools/export/touch_controls.py. Run: .venv/bin/python -m pytest tools/export/tests"""

import json
from pathlib import Path

import pytest

from export_support import tree, write

import touch_controls

ENGINE_DIR = Path(__file__).resolve().parents[3]
# An exporter written in C++ must say of a project what this script says
CASES = json.loads((Path(__file__).parent / "touch_cases.json").read_text(encoding="utf-8"))
SHIPPED = [ENGINE_DIR / "tools" / "player" / "projects" / "sample",
           *sorted(folder for folder in (ENGINE_DIR / "tools" / "player" / "templates").iterdir() if folder.is_dir())]


@pytest.mark.parametrize("case", CASES, ids=lambda case: case["name"])
def test_what_a_phone_cannot_give(tmp_path, case):
    content, engine = tmp_path / "content", tmp_path / "engine"
    write(engine / "config" / "InputActions.xml", case["engine"])
    for path, text in case["files"].items():
        write(content / path, text)
    before = tree(content)

    assert touch_controls.without_touch(content, engine) == case["expected"]
    assert tree(content) == before


@pytest.mark.parametrize("project", SHIPPED, ids=lambda folder: folder.name)
def test_the_sample_and_the_templates_are_played_by_touch(project):
    assert touch_controls.without_touch(project, ENGINE_DIR) == []
