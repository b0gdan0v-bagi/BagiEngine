"""The agent's tool server (agentchat_mcp.py), in process and over stdio against the fake control server of tools/control/tests.

Importing `mcp` takes tens of seconds on some machines, and every stdio case starts a server that does: the cases are few and long.
"""

import asyncio
import subprocess
import sys
import time
from pathlib import Path

import pytest
from fake_control_server import FakeControlServer, FakeError

from agentchat_tools import ARTGEN_TOOLS, CONTENT_TOOLS

mcp = pytest.importorskip("mcp")

import agentchat_mcp  # noqa: E402
import bagi_mcp  # noqa: E402

SERVER = Path(agentchat_mcp.__file__)
HANDSHAKE_METHODS = ("status", "list_games", "client_hello")
EXIT_WAIT_S = 120.0


def game(method: str, params: dict | None):
    if method == "status":
        return {"frame": 1, "manualClock": True}
    if method == "list_games":
        return {"active": "Fake", "games": [{"name": "Fake", "controllable": True}]}
    if method == "scene_remove_node" and (params or {}).get("node") == "Nothing":
        raise FakeError("node_not_found", "no node at 'Nothing'")
    if method == "edit_begin" and (params or {}).get("label") == "refused":
        raise FakeError("edit_open", "an edit group is open")
    if method == "artgen_state":
        return {
            "service": {"connected": True, "state": "ready", "reason": "", "presets": [{"name": "icons", "kind": "image", "provider": "comfyui"}], "providers": [{"name": "comfyui"}]},
            "run": {},
        }
    if method == "artgen_generate":
        return {"id": 1, "serviceConnected": True}
    return {}


def after_connect(fake: FakeControlServer) -> list[tuple[str, dict | None]]:
    return [request for request in fake.requests if request[0] not in HANDSHAKE_METHODS]


def drive(port: int, steps):
    """Runs `await steps(client)` against the real tool server, started over stdio and pointed at `port`."""
    result = []

    async def run() -> None:
        parameters = mcp.StdioServerParameters(command=sys.executable, args=[str(SERVER), "--port", str(port)])
        async with mcp.Client(parameters) as client:
            result.append(await steps(client))

    asyncio.run(run())
    return result[0]


@pytest.fixture(autouse=True)
def keep_the_session_of_bagi_mcp(monkeypatch):
    """make_server rebinds `bagi_mcp.session`; other tests of the process (tools/control/tests) use the module's own."""
    monkeypatch.setattr(bagi_mcp, "session", bagi_mcp.session)


def listed_tools():
    server, _ = agentchat_mcp.make_server("127.0.0.1", 1)
    return asyncio.run(server.list_tools())


def test_the_served_tools_are_the_allowlist_and_each_content_tool_is_a_tool_of_bagi_mcp():
    served = [tool.name for tool in listed_tools()]

    assert sorted(served) == sorted(CONTENT_TOOLS + ARTGEN_TOOLS)
    for name in CONTENT_TOOLS:
        assert callable(getattr(bagi_mcp, name, None)), name


def test_the_schema_of_a_tool_is_the_one_of_bagi_mcp():
    schema = next(tool.input_schema for tool in listed_tools() if tool.name == "scene_add_node")

    assert set(schema["properties"]) == {"name", "parent", "index"}
    assert schema["required"] == ["name"]


def test_tools_reach_the_editor_as_the_agent_a_refusal_comes_back_as_code_and_message_and_an_art_tool_reaches_the_art_session():
    fake = FakeControlServer(game)
    port = fake.start()

    async def steps(client):
        return [
            await client.call_tool("scene_snapshot", {"node": "Board", "depth": 0}),
            await client.call_tool("edit_begin", {"label": "Move"}),
            await client.call_tool("edit_commit", {}),
            await client.call_tool("edit_begin", {"label": "refused"}),
            await client.call_tool("scene_remove_node", {"node": "Nothing"}),
            await client.call_tool("generate_image", {"preset": "icons", "subject": "a key", "count": 2}),
        ]

    try:
        snapshot, begin, commit, refused, missing, generated = drive(port, steps)
    finally:
        fake.stop()

    assert not (snapshot.is_error or begin.is_error or commit.is_error)
    assert fake.requests[0] == ("client_hello", {"name": "agentchat"})
    assert after_connect(fake)[:3] == [("scene_snapshot", {"node": "Board", "depth": 0}), ("edit_begin", {"label": "Move"}), ("edit_commit", {})]
    assert refused.is_error
    assert refused.content[0].text.endswith("edit_open: an edit group is open")
    assert missing.is_error
    assert "node_not_found" in missing.content[0].text
    assert not generated.is_error
    assert ("artgen_generate", {"preset": "icons", "subject": "a key", "count": 2}) in after_connect(fake)


def test_tool_calls_that_arrive_together_share_the_one_connection_one_after_the_other():
    started = []

    def slow(method: str, params: dict | None):
        if method in ("scene_tree", "history"):
            started.append(method)
            time.sleep(0.2)
        return game(method, params)

    fake = FakeControlServer(slow)
    port = fake.start()

    async def steps(client):
        return await asyncio.gather(client.call_tool("scene_tree", {}), client.call_tool("history", {}), client.call_tool("generate_status", {}))

    try:
        outcomes = drive(port, steps)
    finally:
        fake.stop()

    assert [outcome.is_error for outcome in outcomes] == [False, False, False], [outcome.content for outcome in outcomes]
    assert sorted(started) == ["history", "scene_tree"]


def test_the_connection_follows_the_editor_in_and_out():
    probe = FakeControlServer(game)
    port = probe.start()
    probe.stop()
    running = []

    def start_editor() -> None:
        editor = FakeControlServer(game)
        editor.start(port)
        running.append(editor)

    def stop_editor() -> None:
        running.pop().stop()

    async def steps(client):
        outcomes = [await client.call_tool("scene_tree", {})]
        start_editor()
        outcomes.append(await client.call_tool("scene_tree", {}))
        stop_editor()
        outcomes.append(await client.call_tool("scene_tree", {}))
        start_editor()
        outcomes.append(await client.call_tool("scene_tree", {}))
        stop_editor()
        return outcomes

    absent, present, lost, again = drive(port, steps)

    assert absent.is_error
    assert f"127.0.0.1:{port}" in absent.content[0].text
    assert "--control" in absent.content[0].text
    assert not present.is_error
    assert lost.is_error
    assert not again.is_error


def test_the_server_ends_when_its_input_closes():
    process = subprocess.Popen([sys.executable, str(SERVER), "--port", "1"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    try:
        process.communicate(timeout=EXIT_WAIT_S)  # closes its stdin first
    except subprocess.TimeoutExpired:
        process.kill()
        process.communicate()
        pytest.fail("the server did not end after its input closed")
    assert process.returncode == 0
