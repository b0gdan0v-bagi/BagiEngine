"""The guide of the script API (bagi_scripts.py) over a fake control call: no server and no program. The text of the API itself is the engine's
(tests/BECore/ScriptGuideTest.cpp)."""

import re
import sys
from pathlib import Path
from types import SimpleNamespace

import pytest

import bagi_guide
import bagi_scripts

PROSE = bagi_guide.without_keywords(bagi_guide.load(bagi_guide.GUIDE_DIR / "scripts.md"))


class FakeProgram:
    """Answers `script_guide` with a text that names the call, and keeps the calls."""

    def __init__(self):
        self.calls = []

    def call(self, method, params):
        self.calls.append((method, params))
        return {"text": f"the API of '{params.get('type')}'\n"}


def test_with_no_type_the_guide_is_one_line_that_names_the_topic_and_then_the_programs_text():
    program = FakeProgram()

    assert bagi_scripts.script_guide(program.call) == f"{bagi_scripts.INDEX_HEAD}\n\nthe API of ''\n"
    assert 'guide("scripts")' in bagi_scripts.INDEX_HEAD and "\n" not in bagi_scripts.INDEX_HEAD
    assert program.calls == [("script_guide", {"type": ""})]


def test_a_type_is_the_programs_text_alone():
    program = FakeProgram()

    assert bagi_scripts.script_guide(program.call, "DoorComponent") == "the API of 'DoorComponent'\n"
    assert program.calls == [("script_guide", {"type": "DoorComponent"})]


def test_the_prose_names_the_hooks_and_the_calls_of_a_script():
    for word in ("start()", "update(dt)", "fixedUpdate(dt)", "stop()", "save()", "restore(state)", "self:component", "self:find", "self:on", "self:node", "self:spawn", "self:clone", ":remove()", "vector", "script_log"):
        assert word in PROSE, word
    assert re.findall(r"```lua\n", PROSE), "a worked mechanic"


@pytest.mark.parametrize("profile", (bagi_guide.LOCAL, bagi_guide.APP, bagi_guide.NATIVE))
def test_a_search_for_spawning_finds_the_recipes_of_nodes(profile):
    for query, recipe in (("spawn", "spawn-and-remove-nodes"), ("bullet", "spawn-and-remove-nodes"), ("clone a template", "many-spawned-nodes-clone-and-pool")):
        first = bagi_guide.howto(profile, query)["hits"][0]
        assert (first["topic"], first["recipe"]) == ("scripts", recipe), query


@pytest.mark.parametrize("profile", (bagi_guide.LOCAL, bagi_guide.APP, bagi_guide.NATIVE))
def test_a_search_for_what_outlives_the_program_finds_the_recipe_of_the_store(profile):
    recipe = ("scripts", "save-a-best-score-and-settings")

    def hits(query):
        return [(hit["topic"], hit["recipe"]) for hit in bagi_guide.howto(profile, query)["hits"]]

    assert recipe in hits("save")  # "save" alone is the scene's Save too
    for query in ("save settings", "best score", "persist between launches"):
        assert hits(query)[0] == recipe, query


def test_both_servers_answer_from_the_one_file_of_the_topic(monkeypatch):
    pytest.importorskip("mcp")
    import bagi_mcp_profiles
    import bagi_mcp

    session = SimpleNamespace(call=FakeProgram().call)
    monkeypatch.setattr(bagi_mcp, "session", session)
    profile_tool = bagi_mcp_profiles.make_script_tools(lambda: SimpleNamespace(session=session))["script_guide"]

    assert bagi_guide.read("scripts", bagi_guide.LOCAL).startswith(PROSE)
    assert profile_tool() == bagi_mcp.script_guide() == bagi_scripts.script_guide(session.call)
