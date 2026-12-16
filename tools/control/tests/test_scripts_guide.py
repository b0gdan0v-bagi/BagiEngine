"""The guide of the script API (bagi_scripts.py) over a fake control call: no server and no program. The text of the API itself is the engine's
(tests/BECore/ScriptGuideTest.cpp)."""

import re
import sys
from pathlib import Path
from types import SimpleNamespace

import pytest

import bagi_guide
import bagi_scripts

PROSE = bagi_guide.without_keywords(bagi_scripts.GUIDE_FILE.read_text(encoding="utf-8").strip())


class FakeProgram:
    """Answers `script_guide` with a text that names the call, and keeps the calls."""

    def __init__(self):
        self.calls = []

    def call(self, method, params):
        self.calls.append((method, params))
        return {"text": f"the API of '{params.get('type')}'\n"}


def test_with_no_type_the_guide_is_the_prose_and_then_the_programs_text():
    program = FakeProgram()

    assert bagi_scripts.script_guide(program.call) == f"{PROSE}\n\nthe API of ''\n"
    assert program.calls == [("script_guide", {"type": ""})]


def test_a_type_is_the_programs_text_alone():
    program = FakeProgram()

    assert bagi_scripts.script_guide(program.call, "DoorComponent") == "the API of 'DoorComponent'\n"
    assert program.calls == [("script_guide", {"type": "DoorComponent"})]


def test_the_prose_names_the_hooks_and_the_calls_of_a_script():
    for word in ("start()", "update(dt)", "fixedUpdate(dt)", "stop()", "save()", "restore(state)", "self:component", "self:find", "self:on", "vector", "script_log"):
        assert word in PROSE, word
    assert re.findall(r"```lua\n", PROSE), "a worked mechanic"


def test_both_servers_answer_from_the_one_file_of_the_topic(monkeypatch):
    pytest.importorskip("mcp")
    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "agentchat"))
    import agentchat_mcp
    import bagi_mcp

    session = SimpleNamespace(call=FakeProgram().call)
    monkeypatch.setattr(bagi_mcp, "session", session)
    chat = agentchat_mcp.make_script_tools(lambda: SimpleNamespace(session=session))["script_guide"]

    assert bagi_guide.read("scripts", bagi_guide.LOCAL).startswith(PROSE)
    assert chat() == bagi_mcp.script_guide() == bagi_scripts.script_guide(session.call)
