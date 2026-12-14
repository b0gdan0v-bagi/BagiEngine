"""The whole chain but the model: the real Bridge and ClaudeCodeBackend over a fake `claude` that starts the real tool server it was given.

The fake `claude` (tests/fake_claude.py, mode `mcp`) reads the `--mcp-config` of its command line, starts that exact server command, lists its
tools and calls two (a content read and `editor_selection`); the tool server talks to a fake control server. Importing `mcp` takes tens of seconds on some machines, and two
processes do it: two cases, with a long limit. The second adds a write and shows the turn's one edit group, opened and committed by the tool server.
"""

import json
import sys
import time
from pathlib import Path

import pytest
from fake_control_server import FakeControlServer
from test_agentchat_bridge import FakeEditor, finished

import agentchat_bridge
from agentchat_backends import make_backend
from agentchat_settings import ClaudeCodeSettings, Settings
from agentchat_tools import ARTGEN_TOOLS, CONTENT_TOOLS, CONTEXT_TOOLS, GUIDE_TOOLS, SCRIPT_TOOLS

pytest.importorskip("mcp")

FAKE_CLAUDE = Path(__file__).resolve().parent / "fake_claude.py"
CHAIN_LIMIT_S = 180.0
SNAPSHOT = {"node": "Root", "children": []}
NO_SELECTION = {"scene": "Main", "count": 0, "truncated": False, "nodes": []}
STEPS = [["scene_snapshot", {}], ["editor_selection", {}]]
WRITE_STEPS = [["scene_snapshot", {}], ["scene_add_node", {"name": "Added"}], ["editor_selection", {}]]
MESSAGE = "put a node\nnamed Added under the root"


def game(method, params):
    if method == "status":
        return {"frame": 1, "manualClock": True}
    if method == "list_games":
        return {"active": "Fake", "games": [{"name": "Fake", "controllable": True}]}
    if method == "scene_snapshot":
        return SNAPSHOT
    if method == "editor_selection":
        return NO_SELECTION
    if method == "history":
        return {"group": {"author": "agentchat", "edits": 1, "label": "x", "owner": 2}, "steps": []}
    return {}


def run_turn(tmp_path, monkeypatch, steps):
    """One message through the real chain; gives the editor of the transcript, the fake control server's requests and what the fake `claude` recorded."""
    record = tmp_path / "record.json"
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "mcp")
    monkeypatch.setenv("FAKE_CLAUDE_RECORD", str(record))
    monkeypatch.setenv("FAKE_CLAUDE_STEPS", json.dumps(steps))
    control = FakeControlServer(game)
    port = control.start()
    settings = Settings(python=sys.executable, claude_code=ClaudeCodeSettings(command=(sys.executable, str(FAKE_CLAUDE))))
    editor = FakeEditor()
    bridge = agentchat_bridge.Bridge(editor, make_backend("claude_code", settings, "127.0.0.1", port), log=lambda *a: None)
    try:
        editor.send(MESSAGE)
        deadline = time.monotonic() + CHAIN_LIMIT_S
        while not finished(editor) and time.monotonic() < deadline:
            bridge.tick()
            time.sleep(0.02)
        time.sleep(0.5)  # the tool server commits after its input closed, which is just before the turn's result
    finally:
        control.stop()
    assert finished(editor), f"no end in {CHAIN_LIMIT_S} s"
    assert editor.turn["state"] == "Done", editor.turn["error"]
    return editor, control.requests, json.loads(record.read_text())


def test_a_message_goes_through_the_bridge_the_cli_and_the_tool_server_to_the_editors_control_api_and_a_turn_of_reads_opens_no_group(tmp_path, monkeypatch):
    editor, requests, record = run_turn(tmp_path, monkeypatch, STEPS)

    assert editor.message() == "Done with the tools."
    assert [(call, state) for call, state, _ in editor.turn["tools"]] == [("toolu_1", "running"), ("toolu_1", "done"), ("toolu_2", "running"), ("toolu_2", "done")]
    assert record["tools"] == sorted(CONTENT_TOOLS + ARTGEN_TOOLS + SCRIPT_TOOLS + CONTEXT_TOOLS + GUIDE_TOOLS), "the model gets the allowlist and nothing else"
    assert requests[0] == ("client_hello", {"name": "agentchat"})
    assert ("scene_snapshot", {}) in requests
    assert ("editor_selection", {}) in requests, "the context tool reaches the control method of its name"
    assert not [method for method, _ in requests if method in ("edit_begin", "edit_commit")], "a turn that writes nothing leaves no group and no step"


def test_the_tool_server_opens_the_turns_group_with_the_label_of_the_message_before_the_write_and_commits_it_after(tmp_path, monkeypatch):
    editor, requests, record = run_turn(tmp_path, monkeypatch, WRITE_STEPS)

    methods = [method for method, _ in requests if method not in ("status", "list_games", "client_hello")]
    assert methods == ["scene_snapshot", "edit_begin", "scene_add_node", "editor_selection", "edit_commit"]
    assert ("edit_begin", {"label": "agent: put a node"}) in requests
    assert [state for _, state, _ in editor.turn["tools"]] == ["running", "done"] * 3
