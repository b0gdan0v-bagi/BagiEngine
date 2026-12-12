"""The gateway over a real editor: a headless Debug BagiStress, edited over HTTP. Skipped when that build is missing or has no editor."""

import json
from pathlib import Path

import pytest

pytest.importorskip("mcp")

import agentremote_app  # noqa: E402
from agentremote_tokens import TokenStore  # noqa: E402
from bagi_session import GameSession  # noqa: E402
from game_process import preset_executable  # noqa: E402
from gateway_client import use  # noqa: E402

DEBUG_PRESETS = ("macos-debug", "windows-msvc-debug", "windows-clang-debug", "debug")
NODE_NAME = "AgentRemoteCheckNode"


def debug_stress_executable() -> Path | None:
    candidates = (preset_executable(preset, "BagiStress") for preset in DEBUG_PRESETS)
    return next((path for path in candidates if path.is_file()), None)


def test_a_node_added_over_http_is_in_the_editor_and_undo_takes_it_back(serve_app, tmp_path, monkeypatch):
    exe = debug_stress_executable()
    if exe is None:
        pytest.skip("no Debug BagiStress build")
    monkeypatch.setenv("BAGI_EDITOR_DIR", str(tmp_path))  # the editor's per-user files, never the machine's
    session = GameSession()
    try:
        editor = session.launch(str(exe), editor=True)
        if editor["status"]["runMode"] != "Editor":
            pytest.skip("this build has no editor")
        store = TokenStore(tmp_path / "tokens.json")
        token, _ = store.issue("alice", "127.0.0.1", editor["port"])
        url = serve_app(agentremote_app.create_app(store.verify))

        def paths() -> list[str]:
            return [node["path"] for node in session.call("scene_tree")["nodes"]]

        async def add(client):
            added = await client.call_tool("scene_add_node", {"name": NODE_NAME})
            return added, await client.call_tool("scene_tree", {})

        added, tree = use(url, token, add)
        assert not added.is_error, added.content[0].text
        assert NODE_NAME in [node["path"] for node in json.loads(tree.content[0].text)["nodes"]]
        assert NODE_NAME in paths()

        async def undo(client):
            return await client.call_tool("undo", {})

        assert not use(url, token, undo).is_error
        assert NODE_NAME not in paths()

        session.quit()
        assert not session.log_problems()
    finally:
        session.close()
