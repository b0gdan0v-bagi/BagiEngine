"""The agent's script tools (agentchat_scripts.py) over a fake control call: no server and no editor."""

import re

import agentchat_scripts
import pytest
from agentchat_artgen import ToolRefused
from bagi_control_client import ControlError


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


class RunningEditor:
    """An editor for `script_run`: one scripted node with `error` in its component, one without a script. A method of `refuse` raises its code."""

    def __init__(self, run_mode="Editor", play_state="Edit", error="", refuse=None, lines=(), nodes=None):
        self.status = {"runMode": run_mode, "playState": play_state}
        self.error = error
        self.refuse = refuse or {}
        self.lines = list(lines)
        self.nodes = nodes or [{"id": 7, "path": "Door", "components": ["TransformComponent", "ScriptComponent"]}, {"id": 8, "path": "Wall", "components": ["TransformComponent"]}]
        self.calls = []

    def __call__(self, method, params):
        self.calls.append((method, params))
        if method in self.refuse:
            raise ControlError(self.refuse[method], f"{method} says no")
        if method == "status":
            return self.status
        if method == "script_log":
            return {"next": 5, "dropped": 0, "lines": [] if "mark" not in params else self.lines}
        if method == "scene_tree":
            return {"nodes": self.nodes, "truncated": False}
        if method == "scene_get" and "path" in params:
            return {"value": 12.5}
        if method == "scene_get":
            return {"fields": {"script": "assets/scripts/door.luau", "error": self.error}}
        return {}

    def methods(self):
        return [method for method, _ in self.calls]


WATCH = {"node": "Door", "component": "TransformComponent", "path": "x"}


def test_a_run_plays_presses_waits_reads_and_stops_in_this_order():
    editor = RunningEditor(error="assets/scripts/door.luau:3: boom", lines=[{"sequence": 5, "level": "info", "message": "opened"}])

    answer = agentchat_scripts.script_run(editor, frames=30, clicks=["Open", "Close"], watch=[WATCH])

    assert editor.calls == [
        ("status", {}),
        ("script_log", {}),
        ("play", {}),
        ("step", {"frames": 2}),
        ("ui_click", {"name": "Open"}),
        ("step", {"frames": 2}),
        ("ui_click", {"name": "Close"}),
        ("step", {"frames": 2}),
        ("step", {"frames": 30}),
        ("scene_tree", {"limit": agentchat_scripts.MAX_TREE_NODES}),
        ("scene_get", {"node": 7, "component": "ScriptComponent"}),
        ("scene_get", WATCH),
        ("stop", {}),
        ("script_log", {"mark": 5}),
    ]
    assert answer == {
        "frames": 36,
        "errors": [{"node": "Door", "script": "assets/scripts/door.luau", "error": "assets/scripts/door.luau:3: boom"}],
        "watched": [{**WATCH, "value": 12.5}],
        "log": [{"level": "info", "message": "opened"}],
        "dropped": 0,
    }


def test_a_script_without_an_error_is_not_listed_and_the_default_run_presses_nothing():
    editor = RunningEditor()

    answer = agentchat_scripts.script_run(editor)

    assert answer["errors"] == [] and "ui_click" not in editor.methods()
    assert ("step", {"frames": agentchat_scripts.DEFAULT_FRAMES}) in editor.calls


@pytest.mark.parametrize("method", ["play", "step", "ui_click", "scene_tree"])
def test_the_game_is_stopped_after_a_call_that_fails(method):
    editor = RunningEditor(refuse={method: "not_found"})

    with pytest.raises(ControlError, match="not_found"):
        agentchat_scripts.script_run(editor, clicks=["Open"])

    assert editor.methods()[-1] == "stop"


def test_a_watch_the_editor_refuses_is_told_beside_it_and_the_run_still_answers():
    editor = RunningEditor()

    def call(method, params):
        if method == "scene_get" and "path" in params:
            raise ControlError("node_not_found", "no node at 'Door'")
        return editor(method, params)

    answer = agentchat_scripts.script_run(call, watch=[WATCH])

    assert answer["watched"] == [{**WATCH, "error": "node_not_found: no node at 'Door'"}]
    assert "stop" in editor.methods()


@pytest.mark.parametrize(("run_mode", "play_state", "reason"), [("Game", "Play", "not an editor"), ("Editor", "Play", "already running")])
def test_a_running_game_is_never_touched(run_mode, play_state, reason):
    editor = RunningEditor(run_mode=run_mode, play_state=play_state)

    with pytest.raises(ToolRefused, match=reason):
        agentchat_scripts.script_run(editor)

    assert editor.methods() == ["status"]


@pytest.mark.parametrize(
    "arguments",
    [
        {"frames": 0},
        {"frames": agentchat_scripts.MAX_FRAMES + 1},
        {"frames": True},
        {"clicks": ["a"] * (agentchat_scripts.MAX_CLICKS + 1)},
        {"clicks": [""]},
        {"watch": [WATCH] * (agentchat_scripts.MAX_WATCHES + 1)},
        {"watch": [{"node": "Door", "component": "TransformComponent"}]},
        {"watch": [{**WATCH, "index": 0}]},
    ],
)
def test_arguments_over_the_limits_send_nothing(arguments):
    editor = RunningEditor()

    with pytest.raises(ToolRefused):
        agentchat_scripts.script_run(editor, **arguments)

    assert editor.calls == []


def test_a_noisy_run_keeps_the_newest_lines_and_counts_the_rest_and_the_unread_scripts():
    lines = [{"sequence": number, "level": "info", "message": f"{number} " + "x" * agentchat_scripts.MAX_LINE_CHARS} for number in range(agentchat_scripts.MAX_LOG_LINES + 3)]
    nodes = [{"id": number, "path": f"N{number}", "components": ["ScriptComponent"]} for number in range(agentchat_scripts.MAX_SCRIPT_NODES + 2)]

    answer = agentchat_scripts.script_run(RunningEditor(lines=lines, nodes=nodes))

    assert len(answer["log"]) == agentchat_scripts.MAX_LOG_LINES and answer["dropped"] == 3
    assert answer["log"][0]["message"].startswith("3 ") and len(answer["log"][0]["message"]) == agentchat_scripts.MAX_LINE_CHARS
    assert answer["unchecked"] == 2
