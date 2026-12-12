"""The agent's script tools (agentchat_scripts.py) over a fake control call: no server and no editor."""

import re

import agentchat_scripts
import pytest
from agentchat_artgen import ToolRefused


def field(name, kind="float", **attributes):
    return {"name": name, "type": {"kind": kind}, "attributes": attributes}


def type_entry(name, fields=(), parent=None, methods=()):
    entry = {"name": name, "fields": list(fields), "methods": list(methods)}
    if parent:
        entry["parent"] = parent
    return entry


RESET = {"name": "Reset", "callable": True, "params": [], "result": {"kind": "void"}}

SCHEMA = {
    "version": 1,
    "roots": [{"name": "game", "type": "Game"}, {"name": "empty"}],
    "events": [{"name": "ActionEvent", "emit": False, "interns": True}, {"name": "TickEvent", "emit": False, "interns": False}],
    "factories": [{"base": "IComponent", "derived": ["DoorComponent", "TickerComponent"]}, {"base": "IWidget", "derived": ["HudWidget"]}],
    "types": [
        type_entry("IComponent", [field("enabled", "bool", hidden=True)]),
        type_entry("DoorComponent", [field("width"), field("open", "bool")], parent="IComponent", methods=[RESET]),
        type_entry("TickerComponent", parent="IComponent"),
        type_entry("ActionEvent", [field("action", "string"), field("value", "string")]),
        type_entry("TickEvent"),
        type_entry("Game"),
        type_entry("HudWidget"),
    ],
}


class Editor:
    """A `call` that answers each method from `answers` and keeps what it was asked."""

    def __init__(self, answers):
        self.answers = answers
        self.calls = []

    def __call__(self, method, params):
        self.calls.append((method, params))
        return self.answers[method]


def guide(type="", schema=SCHEMA):
    return agentchat_scripts.script_guide(Editor({"schema": schema}), type)


def section(text, title):
    body = text[text.index(f"### {title}") :].split("\n", 1)[1]
    return [line for line in body.split("###")[0].splitlines() if line]


def test_with_no_type_the_guide_is_the_prose_and_the_index_of_the_games_api():
    text = guide()

    assert text.startswith(agentchat_scripts.GUIDE_FILE.read_text(encoding="utf-8")[:200])
    assert section(text, "Roots") == ["- game: Game", f"- empty: {agentchat_scripts.NO_ROOT_TYPE}"]
    assert section(text, "Global events") == ["- ActionEvent: action, value", "- TickEvent: (no fields)"]
    assert section(text, "Components") == ["- DoorComponent: width, open", "- TickerComponent: (no fields)"], "no hidden field, no other factory"


def test_the_prose_names_the_hooks_and_the_calls_of_a_script():
    prose = agentchat_scripts.GUIDE_FILE.read_text(encoding="utf-8")
    for word in ("start()", "update(dt)", "fixedUpdate(dt)", "stop()", "save()", "restore(state)", "self:component", "self:find", "self:on", "vector", "script_log"):
        assert word in prose, word
    assert re.findall(r"```lua\n", prose), "a worked mechanic"


def test_a_type_is_its_annotation_and_its_ancestors_as_the_stubs_have_them():
    types = {entry["name"]: entry for entry in SCHEMA["types"]}
    block = agentchat_scripts.schema_to_luals.class_block

    text = guide("DoorComponent")

    assert text == block(types["DoorComponent"], types) + "\n" + block(types["IComponent"], types)
    assert "function DoorComponent:Reset() end" in text


def test_an_unknown_type_is_a_refusal_that_says_to_ask_for_the_list():
    with pytest.raises(ToolRefused, match="no type 'Nothing'.*with no type"):
        guide("Nothing")


def test_a_schema_of_another_version_is_refused():
    with pytest.raises(ToolRefused, match="version 2"):
        guide(schema={**SCHEMA, "version": 2})


def test_a_long_answer_is_cut_at_the_end_of_a_line_and_says_so():
    many = [f"Component{number}" for number in range(4000)]
    schema = {**SCHEMA, "factories": [{"base": "IComponent", "derived": many}], "types": [type_entry(name, [field("width")]) for name in many]}

    text = guide(schema=schema)

    assert len(text) <= agentchat_scripts.MAX_GUIDE_CHARS
    assert text.endswith(f": width\n{agentchat_scripts.CUT_NOTE}")
