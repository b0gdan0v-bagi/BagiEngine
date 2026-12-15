"""The agent's tool server (agentchat_mcp.py), in process and over stdio against the fake control server of tools/control/tests.

Importing `mcp` takes tens of seconds on some machines, and every stdio case starts a server that does: the cases are few and long.
"""

import asyncio
import base64
import contextvars
import json
import subprocess
import sys
import threading
import time
from pathlib import Path

import pytest
from fake_control_server import FakeControlServer, FakeError
from game_process import free_port

from agentchat_tools import ARTGEN_TOOLS, CONTENT_TOOLS, CONTEXT_TOOLS, GROUP_ENDING_TOOLS, GUIDE_TOOLS, REMOTE_TOOLS, SCENE_WRITE_TOOLS, SCRIPT_TOOLS

mcp = pytest.importorskip("mcp")

import agentchat_mcp  # noqa: E402
import bagi_mcp  # noqa: E402
import png_ops  # noqa: E402
from png_reader import PngImage  # noqa: E402

SERVER = Path(agentchat_mcp.__file__)
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
PICTURE = png_ops.encode_png(PngImage(8, 8, 3, [bytes([10, 20, 30]) * 8] * 8))
HANDSHAKE_METHODS = ("status", "list_games", "client_hello")
EXIT_WAIT_S = 120.0


# What the fake editor's art session reports; a test that needs a game folder or a variant sets it
ART_SESSION: dict = {"gameRoot": "", "variants": []}


def game(method: str, params: dict | None):
    if method == "status":
        return {"frame": 1, "manualClock": True}
    if method == "list_games":
        return {"active": "Fake", "games": [{"name": "Fake", "controllable": True}]}
    if method == "scene_remove_node" and (params or {}).get("node") == "Nothing":
        raise FakeError("node_not_found", "no node at 'Nothing'")
    if method == "history":
        return {"group": {"author": "agentchat", "edits": 1, "label": "agent: x", "owner": 2}, "steps": []}
    if method == "artgen_state":
        return {
            "service": {"connected": True, "state": "ready", "reason": "", "presets": [{"name": "icons", "kind": "image", "provider": "comfyui"}], "providers": [{"name": "comfyui"}]},
            "run": {"id": 1, "state": "Done", "variants": ART_SESSION["variants"]},
            "gameRoot": ART_SESSION["gameRoot"],
        }
    if method == "artgen_generate":
        return {"id": 1, "serviceConnected": True}
    if method == "editor_selection":
        return {"scene": "Main", "count": 1, "truncated": False, "primary": "Board/Tile", "nodes": [{"id": 7, "path": "Board/Tile", "name": "Tile", "components": ["Sprite"]}]}
    if method == "editor_context":
        return {"asset": "Textures/Tile.png", "node": "Board/Tile", "scene": "Main"}
    if method == "viewport_screenshot":
        size = (params or {}).get("maxSize")
        if size == 16:
            raise FakeError("viewport_not_shown", "the Viewport is closed")
        return {"width": 8, "height": 8, "png_base64": base64.b64encode(PICTURE).decode()}
    return {}


def after_connect(fake: FakeControlServer) -> list[tuple[str, dict | None]]:
    return [request for request in fake.requests if request[0] not in HANDSHAKE_METHODS]


def drive(port: int, steps, *arguments: str):
    """Runs `await steps(client)` against the real tool server, started over stdio and pointed at `port`, with more `arguments` of its command line."""
    result = []

    async def run() -> None:
        parameters = mcp.StdioServerParameters(command=sys.executable, args=[str(SERVER), "--port", str(port), *arguments])
        async with mcp.Client(parameters) as client:
            result.append(await steps(client))

    asyncio.run(run())
    return result[0]


@pytest.fixture(autouse=True)
def fresh_art_session(monkeypatch):
    monkeypatch.setitem(ART_SESSION, "gameRoot", "")
    monkeypatch.setitem(ART_SESSION, "variants", [])


@pytest.fixture(autouse=True)
def keep_the_session_of_bagi_mcp(monkeypatch):
    """make_server rebinds `bagi_mcp.session`; other tests of the process (tools/control/tests) use the module's own."""
    monkeypatch.setattr(bagi_mcp, "session", bagi_mcp.session)


def listed_tools():
    server, _ = agentchat_mcp.make_server("127.0.0.1", 1)
    return asyncio.run(server.list_tools())


def wait_for_request(fake: FakeControlServer, method: str) -> None:
    """The server commits its group after its input closed, which `drive` does not wait for."""
    deadline = time.monotonic() + EXIT_WAIT_S
    while time.monotonic() < deadline and not any(request[0] == method for request in fake.requests):
        time.sleep(0.05)


def test_the_served_tools_are_the_allowlist_and_each_content_tool_is_a_tool_of_bagi_mcp():
    served = [tool.name for tool in listed_tools()]

    assert sorted(served) == sorted(CONTENT_TOOLS + ARTGEN_TOOLS + SCRIPT_TOOLS + CONTEXT_TOOLS + GUIDE_TOOLS)
    for name in CONTENT_TOOLS:
        assert callable(getattr(bagi_mcp, name, None)), name
    assert not {"edit_begin", "edit_commit", "edit_rollback"} & set(served), "the server owns the turn's group, the model has no group tool"
    assert set(SCENE_WRITE_TOOLS + GROUP_ENDING_TOOLS) <= set(served)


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
            await client.call_tool("scene_remove_node", {"node": "Nothing"}),
            await client.call_tool("generate_image", {"preset": "icons", "subject": "a key", "count": 2}),
        ]

    try:
        snapshot, missing, generated = drive(port, steps)
    finally:
        fake.stop()

    assert not snapshot.is_error
    assert fake.requests[0] == ("client_hello", {"name": "agentchat"})
    assert after_connect(fake)[0] == ("scene_snapshot", {"node": "Board", "depth": 0})
    assert missing.is_error
    assert "node_not_found" in missing.content[0].text
    assert not generated.is_error
    assert ("artgen_generate", {"preset": "icons", "subject": "a key", "count": 2}) in after_connect(fake)


def test_the_turn_is_one_group_the_server_opens_before_the_first_write_and_commits_when_its_input_closes():
    fake = FakeControlServer(game)
    port = fake.start()

    async def steps(client):
        return [
            await client.call_tool("scene_tree", {}),
            await client.call_tool("scene_add_node", {"name": "A"}),
            await client.call_tool("scene_add_node", {"name": "B"}),
        ]

    try:
        outcomes = drive(port, steps, "--group-label", "agent: add two nodes")
        wait_for_request(fake, "edit_commit")
    finally:
        fake.stop()

    assert not any(outcome.is_error for outcome in outcomes)
    methods = [method for method, _ in after_connect(fake)]
    assert methods == ["scene_tree", "edit_begin", "scene_add_node", "history", "scene_add_node", "edit_commit"], "the commit is the last request"
    assert ("edit_begin", {"label": "agent: add two nodes"}) in after_connect(fake)


def test_the_turns_group_is_committed_before_a_run_plays_and_the_run_stops():
    def editor(method: str, params: dict | None):
        if method == "status":
            return {"frame": 1, "manualClock": True, "runMode": "Editor", "playState": "Edit"}
        if method == "script_log":
            return {"next": 1, "dropped": 0, "lines": []}
        if method == "scene_tree":
            return {"nodes": [], "truncated": False}
        return game(method, params)

    fake = FakeControlServer(editor)
    port = fake.start()

    async def steps(client):
        return [await client.call_tool("scene_add_node", {"name": "A"}), await client.call_tool("script_run", {"frames": 3})]

    try:
        added, ran = drive(port, steps)
    finally:
        fake.stop()

    assert not added.is_error and not ran.is_error, ran.content
    methods = [method for method, _ in after_connect(fake) if method != "status"]
    assert methods == ["edit_begin", "scene_add_node", "edit_commit", "script_log", "play", "step", "step", "scene_tree", "stop", "script_log"]


def test_a_turn_that_only_reads_opens_no_group_and_commits_none():
    fake = FakeControlServer(game)
    port = fake.start()

    async def steps(client):
        return [await client.call_tool("scene_tree", {}), await client.call_tool("editor_selection", {})]

    try:
        drive(port, steps)
        time.sleep(0.5)
    finally:
        fake.stop()

    assert [method for method, _ in after_connect(fake)] == ["scene_tree", "editor_selection"]


def test_the_tools_the_editor_refuses_in_a_group_end_it_first_and_the_next_write_opens_a_new_one():
    fake = FakeControlServer(game)
    port = fake.start()

    async def steps(client):
        return [
            await client.call_tool("scene_add_node", {"name": "A"}),
            await client.call_tool("scene_save", {}),
            await client.call_tool("scene_add_node", {"name": "B"}),
        ]

    try:
        drive(port, steps)
        wait_for_request(fake, "edit_commit")
        time.sleep(0.3)
    finally:
        fake.stop()

    methods = [method for method, _ in after_connect(fake)]
    assert methods == ["edit_begin", "scene_add_node", "edit_commit", "scene_save", "edit_begin", "scene_add_node", "edit_commit"]


def test_a_group_a_person_holds_does_not_stop_the_write_the_editors_own_refusal_reaches_the_model():
    def person_holds_the_group(method: str, params: dict | None):
        if method == "edit_begin":
            raise FakeError("edit_open", "an edit group is open")
        if method == "scene_add_node":
            raise FakeError("edit_open", "an edit group is open: wait until it ends")
        return game(method, params)

    fake = FakeControlServer(person_holds_the_group)
    port = fake.start()

    async def steps(client):
        return await client.call_tool("scene_add_node", {"name": "A"})

    try:
        outcome = drive(port, steps)
        time.sleep(0.5)
    finally:
        fake.stop()

    assert outcome.is_error and "wait until it ends" in outcome.content[0].text
    assert [method for method, _ in after_connect(fake)] == ["edit_begin", "scene_add_node"], "nothing of the person's group is committed"


def image_blocks(outcome):
    return [block for block in outcome.content if block.type == "image"]


def test_the_context_tools_reach_the_editor_and_a_picture_comes_back_as_an_image_block(tmp_path, monkeypatch):
    docs = tmp_path / "game"
    (docs / "docs").mkdir(parents=True)
    (docs / "CLAUDE.md").write_text("the rules\n", encoding="utf-8")
    (docs / "docs" / "a.md").write_text("a doc\n", encoding="utf-8")
    variant = tmp_path / "11.png"
    variant.write_bytes(PICTURE)
    monkeypatch.setitem(ART_SESSION, "gameRoot", str(docs))
    monkeypatch.setitem(ART_SESSION, "variants", [{"seed": 11, "path": str(variant), "kind": "image"}])
    fake = FakeControlServer(game)
    port = fake.start()

    async def steps(client):
        return [
            await client.call_tool("editor_selection", {}),
            await client.call_tool("viewport_screenshot", {"max_size": 64}),
            await client.call_tool("view_variant", {"seed": 11}),
            await client.call_tool("game_docs", {}),
            await client.call_tool("game_docs", {"path": "docs/a.md"}),
        ]

    try:
        selection, viewport, shown, listing, doc = drive(port, steps)
    finally:
        fake.stop()

    assert not any(outcome.is_error for outcome in (selection, viewport, shown, listing, doc))
    assert json.loads(selection.content[0].text)["primary"] == "Board/Tile"
    assert ("viewport_screenshot", {"maxSize": 64}) in after_connect(fake)
    assert len(image_blocks(viewport)) == 1 and base64.b64decode(image_blocks(viewport)[0].data).startswith(PNG_SIGNATURE)
    assert json.loads(shown.content[0].text)["seed"] == 11
    assert len(image_blocks(shown)) == 1 and base64.b64decode(image_blocks(shown)[0].data).startswith(PNG_SIGNATURE)
    assert json.loads(listing.content[0].text)["files"] == ["CLAUDE.md", "docs/a.md"]
    assert json.loads(doc.content[0].text)["text"] == "a doc\n"


def test_a_refusal_of_a_context_tool_arrives_as_code_and_message_or_the_reason_and_sends_nothing_more(tmp_path, monkeypatch):
    monkeypatch.setitem(ART_SESSION, "gameRoot", str(tmp_path))
    fake = FakeControlServer(game)
    port = fake.start()

    async def steps(client):
        return [
            await client.call_tool("viewport_screenshot", {"max_size": 16}),
            await client.call_tool("game_docs", {"path": "../x.md"}),
            await client.call_tool("game_docs", {"path": "src/main.cpp"}),
            await client.call_tool("view_variant", {"seed": 5}),
        ]

    try:
        closed, escape, source, missing = drive(port, steps)
    finally:
        fake.stop()

    assert all(outcome.is_error for outcome in (closed, escape, source, missing))
    assert closed.content[0].text.splitlines()[0].endswith("viewport_not_shown: the Viewport is closed")
    assert "hidden or a relative part" in escape.content[0].text
    assert "not a game doc" in source.content[0].text
    assert "no variant with seed 5" in missing.content[0].text
    assert [method for method, _ in after_connect(fake)] == ["viewport_screenshot", "artgen_state"]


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


def remote_server(link_of_the_call: contextvars.ContextVar):
    return agentchat_mcp.build_server(agentchat_mcp.REMOTE, link_of_the_call.get)


def call_remote(server, name: str, arguments: dict) -> str:
    """The text of the answer, or of the refusal."""
    try:
        return asyncio.run(server.call_tool(name, arguments)).content[0].text
    except agentchat_mcp.ToolError as error:
        return str(error)


def test_two_links_of_one_server_reach_their_own_editors_while_both_run():
    meet = threading.Barrier(2)
    link_of_the_call = contextvars.ContextVar("link_of_the_call")
    server = remote_server(link_of_the_call)
    calls = [("scene_tree", {}), ("editor_state", {}), ("editor_selection", {})]

    def editor(owner: str) -> FakeControlServer:
        return FakeControlServer(lambda method, params: game(method, params) if method in HANDSHAKE_METHODS else {"editor": owner})

    editors = {owner: editor(owner) for owner in ("alice", "bob")}
    answers: dict[str, list[str]] = {}

    def use(owner: str, link) -> None:
        link_of_the_call.set(link)
        answers[owner] = [call_remote(server, name, arguments) for name, arguments in calls]

    try:
        threads = []
        for owner, fake in editors.items():
            link = agentchat_mcp.EditorLink("127.0.0.1", fake.start(), profile=agentchat_mcp.REMOTE)

            def connect_and_meet(connect=link.ensure_connected) -> None:
                """Both calls are on their link before either reaches its tool."""
                connect()
                meet.wait(30)

            link.ensure_connected = connect_and_meet
            threads.append(threading.Thread(target=use, args=(owner, link)))
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join(EXIT_WAIT_S)
    finally:
        for fake in editors.values():
            fake.stop()

    for owner, fake in editors.items():
        assert [json.loads(answer) for answer in answers[owner]] == [{"editor": owner}] * len(calls), answers
        assert [method for method, _ in after_connect(fake)] == [name for name, _ in calls]


def test_the_remote_profile_serves_its_tools_opens_no_group_and_names_no_address_when_the_editor_is_gone():
    link_of_the_call = contextvars.ContextVar("link_of_the_call")
    server = remote_server(link_of_the_call)
    fake = FakeControlServer(game)
    port = fake.start()
    link = agentchat_mcp.EditorLink("127.0.0.1", port, profile=agentchat_mcp.REMOTE)
    link_of_the_call.set(link)

    try:
        for name, arguments in (("scene_add_node", {"name": "A"}), ("scene_save", {}), ("undo", {})):
            call_remote(server, name, arguments)
        requests = [method for method, _ in after_connect(fake)]
    finally:
        fake.stop()
    lost = call_remote(server, "scene_tree", {})
    absent = call_remote(server, "editor_selection", {})

    assert sorted(tool.name for tool in asyncio.run(server.list_tools())) == sorted(REMOTE_TOOLS)
    assert requests == ["scene_add_node", "scene_save", "undo"], "no edit_begin, commit or look at the history"
    for refusal in (lost, absent):
        assert refusal.endswith(agentchat_mcp.REMOTE_NOT_REACHABLE), refusal
        assert "127.0.0.1" not in refusal and str(port) not in refusal


def test_editor_context_is_served_by_the_editors_own_profile_only_and_returns_the_methods_object_as_it_is():
    fake = FakeControlServer(game)
    link = agentchat_mcp.EditorLink("127.0.0.1", fake.start(), profile=agentchat_mcp.APP)
    app = agentchat_mcp.build_server(agentchat_mcp.APP, lambda: link)
    remote = remote_server(contextvars.ContextVar("link_of_the_call"))

    try:
        answer = call_remote(app, "editor_context", {})
        requests = after_connect(fake)
    finally:
        link.close()
        fake.stop()

    assert json.loads(answer) == {"asset": "Textures/Tile.png", "node": "Board/Tile", "scene": "Main"}
    assert requests == [("editor_context", {})]
    assert "editor_context" in {tool.name for tool in asyncio.run(app.list_tools())}
    assert "editor_context" not in {tool.name for tool in asyncio.run(remote.list_tools())}


def test_the_guide_answers_with_no_editor_and_serves_no_topic_of_a_server_that_starts_games():
    async def steps(client):
        return [await client.call_tool("guide", arguments) for arguments in ({}, {"topic": "content"}, {"topic": "testing"})]

    start, content, testing = drive(free_port(), steps)

    assert not start.is_error and "## Topics" in start.content[0].text and "## Built on this machine" not in start.content[0].text
    assert not content.is_error and "scene_put" in content.content[0].text
    assert testing.is_error and "content, bindings" in testing.content[0].text


def test_the_server_ends_when_its_input_closes():
    process = subprocess.Popen([sys.executable, str(SERVER), "--port", "1"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    try:
        process.communicate(timeout=EXIT_WAIT_S)  # closes its stdin first
    except subprocess.TimeoutExpired:
        process.kill()
        process.communicate()
        pytest.fail("the server did not end after its input closed")
    assert process.returncode == 0
