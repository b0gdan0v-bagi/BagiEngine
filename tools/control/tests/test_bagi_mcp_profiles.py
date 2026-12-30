"""The tool profiles (bagi_mcp_profiles.py), in process against the fake control server of this folder: what `APP` and `REMOTE` serve and how a call
reaches the editor."""

import asyncio
import base64
import contextvars
import json
import threading
from types import SimpleNamespace

import pytest
from fake_control_server import FakeControlServer, FakeError

from bagi_mcp_tools import APP_TOOLS, CONTENT_TOOLS, GUIDE_TOOLS, REMOTE_TOOLS

mcp = pytest.importorskip("mcp")

import bagi_mcp  # noqa: E402
import bagi_mcp_profiles  # noqa: E402
import png_ops  # noqa: E402
from png_reader import PngImage  # noqa: E402

PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
PICTURE = png_ops.encode_png(PngImage(8, 8, 3, [bytes([10, 20, 30]) * 8] * 8))
HANDSHAKE_METHODS = ("status", "list_apps", "client_hello")
JOIN_WAIT_S = 120.0


def game(method: str, params: dict | None):
    if method == "status":
        return {"frame": 1, "manualClock": True}
    if method == "list_apps":
        return {"active": "Fake", "apps": [{"name": "Fake", "controllable": True}]}
    if method == "scene_remove_node" and (params or {}).get("node") == "Nothing":
        raise FakeError("node_not_found", "no node at 'Nothing'")
    if method == "editor_selection":
        return {"scene": "Main", "count": 1, "truncated": False, "primary": "Board/Tile", "nodes": [{"id": 7, "path": "Board/Tile", "name": "Tile", "components": ["Sprite"]}]}
    if method == "viewport_screenshot":
        if (params or {}).get("maxSize") == 16:
            raise FakeError("viewport_not_shown", "the Viewport is closed")
        return {"width": 8, "height": 8, "png_base64": base64.b64encode(PICTURE).decode()}
    return {}


def after_connect(fake: FakeControlServer) -> list[tuple[str, dict | None]]:
    return [request for request in fake.requests if request[0] not in HANDSHAKE_METHODS]


@pytest.fixture(autouse=True)
def keep_the_session_of_bagi_mcp(monkeypatch):
    """build_server rebinds `bagi_mcp.session`; other tests of the process use the module's own."""
    monkeypatch.setattr(bagi_mcp, "session", bagi_mcp.session)


def server_of(profile, link_of_the_call: contextvars.ContextVar):
    return bagi_mcp_profiles.build_server(profile, link_of_the_call.get)


def listed(profile) -> list:
    return asyncio.run(bagi_mcp_profiles.build_server(profile, lambda: None).list_tools())


def call(server, name: str, arguments: dict):
    """The result of a call, or a ToolError for a refusal."""
    return asyncio.run(server.call_tool(name, arguments))


def call_text(server, name: str, arguments: dict) -> str:
    """The text of the answer, or of the refusal."""
    try:
        return call(server, name, arguments).content[0].text
    except bagi_mcp_profiles.ToolError as error:
        return str(error)


def link_of(fake: FakeControlServer, profile, port: int | None = None):
    return bagi_mcp_profiles.EditorLink("127.0.0.1", fake.start() if port is None else port, profile=profile)


def test_a_profile_serves_the_tools_it_names_and_each_content_tool_is_a_tool_of_bagi_mcp():
    for profile, names in ((bagi_mcp_profiles.REMOTE, REMOTE_TOOLS), (bagi_mcp_profiles.APP, APP_TOOLS)):
        served = [tool.name for tool in listed(profile)]

        assert sorted(served) == sorted(names)
        assert not {"edit_begin", "edit_commit", "edit_rollback"} & set(served), "a client has no edit group tool"
    for name in CONTENT_TOOLS:
        assert callable(getattr(bagi_mcp, name, None)), name
    assert set(GUIDE_TOOLS) <= set(REMOTE_TOOLS) & set(APP_TOOLS)


def test_the_schema_of_a_tool_is_the_one_of_bagi_mcp():
    schema = next(tool.input_schema for tool in listed(bagi_mcp_profiles.APP) if tool.name == "scene_add_node")

    assert set(schema["properties"]) == {"name", "parent", "index", "layer", "components"}
    assert schema["required"] == ["name"]


def test_a_tool_reaches_the_editor_by_its_client_name_and_a_refusal_comes_back_as_code_and_message():
    link_of_the_call = contextvars.ContextVar("link_of_the_call")
    server = server_of(bagi_mcp_profiles.APP, link_of_the_call)
    fake = FakeControlServer(game)
    link_of_the_call.set(link_of(fake, bagi_mcp_profiles.APP))

    try:
        call(server, "scene_snapshot", {"node": "Board", "depth": 0})
        missing = call_text(server, "scene_remove_node", {"node": "Nothing"})
    finally:
        fake.stop()

    assert fake.requests[0] == ("client_hello", {"name": "agentchat"})
    assert after_connect(fake)[0] == ("scene_snapshot", {"node": "Board", "depth": 0})
    assert "node_not_found" in missing


def test_play_of_the_editors_own_server_sends_paused_only_when_it_is_given():
    link_of_the_call = contextvars.ContextVar("link_of_the_call")
    server = server_of(bagi_mcp_profiles.APP, link_of_the_call)
    fake = FakeControlServer(game)
    link_of_the_call.set(link_of(fake, bagi_mcp_profiles.APP))

    try:
        call(server, "play", {})
        call(server, "play", {"paused": True})
    finally:
        fake.stop()

    assert after_connect(fake) == [("play", {}), ("play", {"paused": True})]


def test_the_context_tools_reach_the_editor_and_a_picture_comes_back_as_an_image_block():
    link_of_the_call = contextvars.ContextVar("link_of_the_call")
    server = server_of(bagi_mcp_profiles.APP, link_of_the_call)
    fake = FakeControlServer(game)
    link_of_the_call.set(link_of(fake, bagi_mcp_profiles.APP))

    try:
        selection = call(server, "editor_selection", {})
        viewport = call(server, "viewport_screenshot", {"max_size": 64})
        closed = call_text(server, "viewport_screenshot", {"max_size": 16})
    finally:
        fake.stop()

    assert json.loads(selection.content[0].text)["primary"] == "Board/Tile"
    assert ("viewport_screenshot", {"maxSize": 64}) in after_connect(fake)
    images = [block for block in viewport.content if block.type == "image"]
    assert len(images) == 1 and base64.b64decode(images[0].data).startswith(PNG_SIGNATURE)
    assert closed.splitlines()[0].endswith("viewport_not_shown: the Viewport is closed")


@pytest.mark.parametrize("name", ["viewport_screenshot", "screenshot"])
def test_the_note_of_a_picture_follows_the_image(name):
    note = {}

    def editor(method: str, params: dict | None):
        if method == name:
            return {"png_base64": base64.b64encode(PICTURE).decode(), **note}
        return game(method, params)

    link_of_the_call = contextvars.ContextVar("link_of_the_call")
    server = server_of(bagi_mcp_profiles.APP, link_of_the_call)
    fake = FakeControlServer(editor)
    link_of_the_call.set(link_of(fake, bagi_mcp_profiles.APP))

    try:
        whole = call(server, name, {}).content
        note["note"] = "3D is not drawn"
        lacking = call(server, name, {}).content
    finally:
        fake.stop()

    assert [block.type for block in whole] == ["image"]
    assert [block.type for block in lacking] == ["image", "text"]
    assert lacking[1].text == "3D is not drawn"


class WatchedLock:
    """The lock of a link that tells when a caller found it taken."""

    def __init__(self, lock):
        self._lock = lock
        self.blocked = threading.Event()

    def __enter__(self):
        if not self._lock.acquire(blocking=False):
            self.blocked.set()
            self._lock.acquire()

    def __exit__(self, *exc_info):
        self._lock.release()


def test_tool_calls_of_one_link_run_one_after_the_other():
    waited = []

    def held(method: str, params: dict | None):
        if method in ("scene_tree", "history"):  # the first call is not answered until the other one waits for the link
            waited.append(link.lock.blocked.wait(JOIN_WAIT_S / 2))
        return game(method, params)

    link_of_the_call = contextvars.ContextVar("link_of_the_call")
    server = server_of(bagi_mcp_profiles.APP, link_of_the_call)
    fake = FakeControlServer(held)
    link = link_of(fake, bagi_mcp_profiles.APP)
    link.lock = WatchedLock(link.lock)
    outcomes: list[str] = []

    def use(name: str) -> None:
        link_of_the_call.set(link)
        outcomes.append(call_text(server, name, {}))

    try:
        threads = [threading.Thread(target=use, args=(name,)) for name in ("scene_tree", "history")]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join(JOIN_WAIT_S)
    finally:
        fake.stop()

    assert waited == [True, True]
    assert sorted(method for method, _ in after_connect(fake)) == ["history", "scene_tree"]
    assert len(outcomes) == 2


def test_the_click_of_the_editors_server_sends_its_space_only_when_given():
    link_of_the_call = contextvars.ContextVar("link_of_the_call")
    server = server_of(bagi_mcp_profiles.APP, link_of_the_call)
    fake = FakeControlServer(game)
    link_of_the_call.set(link_of(fake, bagi_mcp_profiles.APP))
    try:
        call_text(server, "click_at", {"x": 10, "y": 20})
        call_text(server, "click_at", {"x": 1, "y": 2, "space": "scene"})
    finally:
        fake.stop()

    assert [params for method, params in after_connect(fake) if method == "click_at"] == [{"x": 10, "y": 20}, {"x": 1, "y": 2, "space": "scene"}]


def test_the_input_of_the_editors_server_sends_an_axis_at_rest_and_no_member_left_out():
    link_of_the_call = contextvars.ContextVar("link_of_the_call")
    server = server_of(bagi_mcp_profiles.APP, link_of_the_call)
    fake = FakeControlServer(game)
    link_of_the_call.set(link_of(fake, bagi_mcp_profiles.APP))
    try:
        call_text(server, "key_down", {"key": "Space"})
        call_text(server, "input_action", {"name": "Jump"})
        call_text(server, "input_action", {"name": "MoveX", "value": 0})
        call_text(server, "input_play", {"steps": [{"key": "Space", "hold": 3}]})
    finally:
        fake.stop()

    sent = [(method, params) for method, params in after_connect(fake) if method in ("key_down", "input_action", "input_play")]
    assert sent == [
        ("key_down", {"key": "Space"}),
        ("input_action", {"name": "Jump"}),
        ("input_action", {"name": "MoveX", "value": 0}),
        ("input_play", {"steps": [{"key": "Space", "hold": 3}]}),
    ]


def test_the_input_tools_of_the_editors_server_send_the_params_of_their_methods_and_no_member_left_out():
    link_of_the_call = contextvars.ContextVar("link_of_the_call")
    server = server_of(bagi_mcp_profiles.APP, link_of_the_call)
    fake = FakeControlServer(game)
    link_of_the_call.set(link_of(fake, bagi_mcp_profiles.APP))
    try:
        call_text(server, "ui_type", {"name": "Name", "text": "Ann", "keys": ["Enter"]})
        call_text(server, "scene_click", {"node": "Board/Box"})
        call_text(server, "scene_pick", {"x": 0.25, "y": 0.5})
        call_text(server, "drag_at", {"x": 1, "y": 2, "to_x": 3, "to_y": 4})
        call_text(server, "audio_state", {})
    finally:
        fake.stop()

    assert after_connect(fake) == [
        ("ui_type", {"name": "Name", "text": "Ann", "keys": ["Enter"]}),
        ("scene_click", {"node": "Board/Box"}),
        ("scene_pick", {"x": 0.25, "y": 0.5, "view": "viewport"}),
        ("drag_at", {"x": 1, "y": 2, "toX": 3, "toY": 4}),
        ("audio_state", {}),
    ]


def test_the_connection_follows_the_editor_in_and_out():
    probe = FakeControlServer(game)
    port = probe.start()
    probe.stop()
    link_of_the_call = contextvars.ContextVar("link_of_the_call")
    server = server_of(bagi_mcp_profiles.APP, link_of_the_call)
    link_of_the_call.set(link_of(probe, bagi_mcp_profiles.APP, port))
    running = []

    def start_editor() -> None:
        editor = FakeControlServer(game)
        editor.start(port)
        running.append(editor)

    def stop_editor() -> None:
        running.pop().stop()

    absent = call_text(server, "scene_tree", {})
    start_editor()
    present = call_text(server, "scene_tree", {})
    stop_editor()
    lost = call_text(server, "scene_tree", {})
    start_editor()
    again = call_text(server, "scene_tree", {})
    stop_editor()

    assert "not reachable" in absent and "--control" in absent
    assert "not reachable" not in present
    assert "not reachable" in lost and f"127.0.0.1:{port}" in lost and "{" not in lost, lost
    assert "not reachable" not in again


def test_two_links_of_one_server_reach_their_own_editors_while_both_run():
    meet = threading.Barrier(2)
    link_of_the_call = contextvars.ContextVar("link_of_the_call")
    server = server_of(bagi_mcp_profiles.REMOTE, link_of_the_call)
    calls = [("scene_tree", {}), ("editor_state", {}), ("editor_selection", {})]

    def editor(owner: str) -> FakeControlServer:
        return FakeControlServer(lambda method, params: game(method, params) if method in HANDSHAKE_METHODS else {"editor": owner})

    editors = {owner: editor(owner) for owner in ("alice", "bob")}
    answers: dict[str, list[str]] = {}

    def use(owner: str, link) -> None:
        link_of_the_call.set(link)
        answers[owner] = [call_text(server, name, arguments) for name, arguments in calls]

    try:
        threads = []
        for owner, fake in editors.items():
            link = link_of(fake, bagi_mcp_profiles.REMOTE)

            def connect_and_meet(connect=link.ensure_connected) -> None:
                """Both calls are on their link before either reaches its tool."""
                connect()
                meet.wait(30)

            link.ensure_connected = connect_and_meet
            threads.append(threading.Thread(target=use, args=(owner, link)))
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join(JOIN_WAIT_S)
    finally:
        for fake in editors.values():
            fake.stop()

    for owner, fake in editors.items():
        assert [json.loads(answer) for answer in answers[owner]] == [{"editor": owner}] * len(calls), answers
        assert [method for method, _ in after_connect(fake)] == [name for name, _ in calls]


def test_the_remote_profile_opens_no_group_and_names_no_address_when_the_editor_is_gone():
    link_of_the_call = contextvars.ContextVar("link_of_the_call")
    server = server_of(bagi_mcp_profiles.REMOTE, link_of_the_call)
    fake = FakeControlServer(game)
    link = link_of(fake, bagi_mcp_profiles.REMOTE)
    port = link.port
    link_of_the_call.set(link)

    try:
        for name, arguments in (("scene_add_node", {"name": "A"}), ("scene_save", {}), ("undo", {})):
            call_text(server, name, arguments)
        requests = [method for method, _ in after_connect(fake)]
    finally:
        fake.stop()
    lost = call_text(server, "scene_tree", {})
    absent = call_text(server, "editor_selection", {})

    assert requests == ["scene_add_node", "scene_save", "undo"], "no edit_begin, commit or look at the history"
    for refusal in (lost, absent):
        assert refusal.endswith(bagi_mcp_profiles.REMOTE_NOT_REACHABLE), refusal
        assert "127.0.0.1" not in refusal and str(port) not in refusal


def test_the_guide_answers_with_no_editor_and_serves_no_topic_of_a_server_that_starts_games():
    server = bagi_mcp_profiles.build_server(bagi_mcp_profiles.APP, lambda: None)

    start, content, testing = (call_text(server, "guide", arguments) for arguments in ({}, {"topic": "content"}, {"topic": "testing"}))

    assert "## Topics" in start and "## Built on this machine" not in start
    assert "scene_put" in content
    assert "content, bindings" in testing


def test_the_money_cap_of_an_art_order_reaches_the_method_only_when_given():
    pytest.importorskip("mcp")
    sent = []
    link = SimpleNamespace(session=SimpleNamespace(call=lambda method, params: sent.append(params) or {}))
    generate = bagi_mcp_profiles.make_art_tools(lambda: link)["artgen_generate"]
    generate("sprite_gemini", "a ring", maxCost=0.5)
    generate("sprite", "a ring")
    assert sent == [{"preset": "sprite_gemini", "subject": "a ring", "maxCost": 0.5}, {"preset": "sprite", "subject": "a ring"}]
