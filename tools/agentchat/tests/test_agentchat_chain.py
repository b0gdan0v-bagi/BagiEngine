"""The whole chain but the model: the real Bridge and ClaudeCodeBackend over a fake `claude` that starts the real tool server it was given.

The fake `claude` (tests/fake_claude.py, mode `mcp`) reads the `--mcp-config` of its command line, starts that exact server command, lists its
tools and calls two (a content read and `editor_selection`); the tool server talks to a fake control server. Importing `mcp` takes tens of seconds on some machines, and two
processes do it: one case, with a long limit.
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
from agentchat_tools import ARTGEN_TOOLS, CONTENT_TOOLS, CONTEXT_TOOLS

pytest.importorskip("mcp")

FAKE_CLAUDE = Path(__file__).resolve().parent / "fake_claude.py"
CHAIN_LIMIT_S = 180.0
SNAPSHOT = {"node": "Root", "children": []}
NO_SELECTION = {"scene": "Main", "count": 0, "truncated": False, "nodes": []}
STEPS = [["scene_snapshot", {}], ["editor_selection", {}]]


def game(method, params):
    if method == "status":
        return {"frame": 1, "manualClock": True}
    if method == "list_games":
        return {"active": "Fake", "games": [{"name": "Fake", "controllable": True}]}
    if method == "scene_snapshot":
        return SNAPSHOT
    if method == "editor_selection":
        return NO_SELECTION
    return {}


def test_a_message_goes_through_the_bridge_the_cli_and_the_tool_server_to_the_editors_control_api(tmp_path, monkeypatch):
    record = tmp_path / "record.json"
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "mcp")
    monkeypatch.setenv("FAKE_CLAUDE_RECORD", str(record))
    monkeypatch.setenv("FAKE_CLAUDE_STEPS", json.dumps(STEPS))
    control = FakeControlServer(game)
    port = control.start()
    settings = Settings(python=sys.executable, claude_code=ClaudeCodeSettings(command=(sys.executable, str(FAKE_CLAUDE))))
    editor = FakeEditor()
    bridge = agentchat_bridge.Bridge(editor, make_backend("claude_code", settings, "127.0.0.1", port), log=lambda *a: None)
    try:
        editor.send("what is in the scene?")
        deadline = time.monotonic() + CHAIN_LIMIT_S
        while not finished(editor) and time.monotonic() < deadline:
            bridge.tick()
            time.sleep(0.02)
    finally:
        control.stop()

    assert finished(editor), f"no end in {CHAIN_LIMIT_S} s"
    assert editor.turn["state"] == "Done", editor.turn["error"]
    assert editor.message() == "Done with the tools."
    assert [(call, state) for call, state, _ in editor.turn["tools"]] == [("toolu_1", "running"), ("toolu_1", "done"), ("toolu_2", "running"), ("toolu_2", "done")]
    assert json.loads(record.read_text())["tools"] == sorted(CONTENT_TOOLS + ARTGEN_TOOLS + CONTEXT_TOOLS), "the model gets the allowlist and nothing else"
    assert control.requests[0] == ("client_hello", {"name": "agentchat"})
    assert ("scene_snapshot", {}) in control.requests
    assert ("editor_selection", {}) in control.requests, "the context tool reaches the control method of its name"
