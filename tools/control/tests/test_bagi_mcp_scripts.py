"""The agent's script tools (bagi_mcp_scripts.py) over a fake control call: no server and no editor."""

import bagi_mcp_scripts
import pytest
from bagi_mcp_artgen import ToolRefused
from bagi_control_client import ControlError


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

    answer = bagi_mcp_scripts.script_run(editor, frames=30, clicks=["Open", "Close"], watch=[WATCH])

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
        ("scene_tree", {"limit": bagi_mcp_scripts.MAX_TREE_NODES}),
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

    answer = bagi_mcp_scripts.script_run(editor)

    assert answer["errors"] == [] and "ui_click" not in editor.methods()
    assert ("step", {"frames": bagi_mcp_scripts.DEFAULT_FRAMES}) in editor.calls


@pytest.mark.parametrize("method", ["play", "step", "ui_click", "scene_tree"])
def test_the_game_is_stopped_after_a_call_that_fails(method):
    editor = RunningEditor(refuse={method: "not_found"})

    with pytest.raises(ControlError, match="not_found"):
        bagi_mcp_scripts.script_run(editor, clicks=["Open"])

    assert editor.methods()[-1] == "stop"


def test_a_watch_the_editor_refuses_is_told_beside_it_and_the_run_still_answers():
    editor = RunningEditor()

    def call(method, params):
        if method == "scene_get" and "path" in params:
            raise ControlError("node_not_found", "no node at 'Door'")
        return editor(method, params)

    answer = bagi_mcp_scripts.script_run(call, watch=[WATCH])

    assert answer["watched"] == [{**WATCH, "error": "node_not_found: no node at 'Door'"}]
    assert "stop" in editor.methods()


@pytest.mark.parametrize(("run_mode", "play_state", "reason"), [("Play", "Play", "not an editor"), ("Editor", "Play", "already running")])
def test_a_running_game_is_never_touched(run_mode, play_state, reason):
    editor = RunningEditor(run_mode=run_mode, play_state=play_state)

    with pytest.raises(ToolRefused, match=reason):
        bagi_mcp_scripts.script_run(editor)

    assert editor.methods() == ["status"]


@pytest.mark.parametrize(
    "arguments",
    [
        {"frames": 0},
        {"frames": bagi_mcp_scripts.MAX_FRAMES + 1},
        {"frames": True},
        {"clicks": ["a"] * (bagi_mcp_scripts.MAX_CLICKS + 1)},
        {"clicks": [""]},
        {"watch": [WATCH] * (bagi_mcp_scripts.MAX_WATCHES + 1)},
        {"watch": [{"node": "Door", "component": "TransformComponent"}]},
        {"watch": [{**WATCH, "index": 0}]},
    ],
)
def test_arguments_over_the_limits_send_nothing(arguments):
    editor = RunningEditor()

    with pytest.raises(ToolRefused):
        bagi_mcp_scripts.script_run(editor, **arguments)

    assert editor.calls == []


def test_the_errors_of_every_script_of_a_node_are_read():
    editor = RunningEditor(nodes=[{"id": 7, "path": "Orc", "components": ["ScriptComponent", "TransformComponent", "ScriptComponent"]}])

    def call(method, params):
        if method == "scene_get":
            index = params.get("index", 0)
            return {"fields": {"script": f"assets/scripts/{index}.luau", "error": "boom" if index else ""}}
        return editor(method, params)

    answer = bagi_mcp_scripts.script_run(call)

    assert answer["errors"] == [{"node": "Orc", "script": "assets/scripts/1.luau", "error": "boom"}]


def test_a_noisy_run_keeps_the_newest_lines_and_counts_the_rest_and_the_unread_scripts():
    lines = [{"sequence": number, "level": "info", "message": f"{number} " + "x" * bagi_mcp_scripts.MAX_LINE_CHARS} for number in range(bagi_mcp_scripts.MAX_LOG_LINES + 3)]
    nodes = [{"id": number, "path": f"N{number}", "components": ["ScriptComponent"]} for number in range(bagi_mcp_scripts.MAX_SCRIPTS + 2)]

    answer = bagi_mcp_scripts.script_run(RunningEditor(lines=lines, nodes=nodes))

    assert len(answer["log"]) == bagi_mcp_scripts.MAX_LOG_LINES and answer["dropped"] == 3
    assert answer["log"][0]["message"].startswith("3 ") and len(answer["log"][0]["message"]) == bagi_mcp_scripts.MAX_LINE_CHARS
    assert answer["unchecked"] == 2
