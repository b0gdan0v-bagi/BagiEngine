"""The gateway (agentremote_app.py) under uvicorn, with an MCP client and with bare requests, over fake control servers."""

import http.client
import json
import logging
import re
import subprocess
import sys
import threading
import time
from pathlib import Path
from unittest import mock
from urllib.parse import urlsplit

import pytest
from fake_control_server import FakeControlServer, FakeError
from app_process import free_port

pytest.importorskip("mcp")

import agentremote_app  # noqa: E402
import httpx2  # noqa: E402
from bagi_mcp_tools import REMOTE_TOOLS  # noqa: E402
from agentremote_link import WINDOW_S  # noqa: E402
from agentremote_tokens import TokenRecord, TokenStore  # noqa: E402
from gateway_client import ACCEPT, TIMEOUT_S, answered, call_body, post, use  # noqa: E402

HANDSHAKE_METHODS = ("status", "list_apps", "client_hello")


class Editor:
    """A fake editor that says who it is; `hold` makes its `scene_tree` wait until `release` is set."""

    def __init__(self, owner: str) -> None:
        self.owner = owner
        self.hold = False
        self.entered = threading.Semaphore(0)
        self.release = threading.Event()
        self.server = FakeControlServer(self._handle)
        self.port = self.server.start()

    def _handle(self, method: str, params: dict | None):
        if method == "status":
            return {"frame": 1, "manualClock": True}
        if method == "list_apps":
            return {"active": "Fake", "apps": [{"name": "Fake", "controllable": True}]}
        if method == "scene_remove_node":
            raise FakeError("node_not_found", f"no node at '{(params or {}).get('node')}'")
        if method == "scene_tree" and self.hold:
            self.entered.release()
            self.release.wait(TIMEOUT_S)
        return {"editor": self.owner}

    def requests(self) -> list[str]:
        return [method for method, _ in self.server.requests if method not in HANDSHAKE_METHODS]


@pytest.fixture
def editors():
    made: list[Editor] = []

    def make(owner: str) -> Editor:
        made.append(Editor(owner))
        return made[-1]

    yield make
    for editor in made:
        editor.release.set()
        editor.server.stop()


@pytest.fixture
def store(tmp_path):
    return TokenStore(tmp_path / "tokens.json")


def test_the_editor_page_dials_the_path_a_host_serves_the_link_at():
    source = Path(agentremote_app.__file__).resolve().parents[2] / "src" / "Application" / "ControlLinkQuery.cpp"

    dialled = re.search(r'kHostedPath = "([^"]*)"', source.read_text(encoding="utf-8"))

    assert dialled is not None and dialled[1] == agentremote_app.MOUNT_PATH + agentremote_app.LINK_PATH


# "legacy" is the initialize handshake of the 2025 protocol, "auto" the per-request one: the SDK serves them on separate paths
@pytest.mark.parametrize("mode", ["legacy", "auto"])
def test_a_client_with_a_token_lists_the_remote_tools_and_calls_one_on_its_editor(serve_app, editors, store, mode):
    alice = editors("alice")
    token, _ = store.issue("alice", "127.0.0.1", alice.port)
    url = serve_app(agentremote_app.create_app(store.verify))

    async def steps(client):
        listed = await client.list_tools()
        return listed, await client.call_tool("scene_add_node", {"name": "A"})

    listed, added = use(url, token, steps, mode)

    assert sorted(tool.name for tool in listed.tools) == sorted(REMOTE_TOOLS)
    assert not added.is_error and json.loads(added.content[0].text) == {"editor": "alice"}
    assert alice.requests() == ["scene_add_node"]


def test_two_tokens_reach_their_own_editors_while_both_calls_run(serve_app, editors, store):
    pair = [editors("alice"), editors("bob")]
    tokens = [store.issue(editor.owner, "127.0.0.1", editor.port)[0] for editor in pair]
    url = serve_app(agentremote_app.create_app(store.verify))
    for editor in pair:
        editor.hold = True
    answers: dict[str, str] = {}

    def call(editor: Editor, token: str) -> None:
        answers[editor.owner] = answered(post(url, token))

    threads = [threading.Thread(target=call, args=pair_of) for pair_of in zip(pair, tokens)]
    for thread in threads:
        thread.start()
    try:
        assert all(editor.entered.acquire(timeout=TIMEOUT_S) for editor in pair), "both calls run at once, each in its editor"
    finally:
        for editor in pair:
            editor.release.set()
        for thread in threads:
            thread.join(TIMEOUT_S)

    assert {owner: json.loads(text) for owner, text in answers.items()} == {"alice": {"editor": "alice"}, "bob": {"editor": "bob"}}
    assert [editor.requests() for editor in pair] == [["scene_tree"], ["scene_tree"]]


def test_the_guide_answers_a_token_whose_editor_is_not_there(serve_app, store):
    token, _ = store.issue("alice", "127.0.0.1", free_port())
    url = serve_app(agentremote_app.create_app(store.verify))

    async def steps(client):
        return await client.call_tool("guide", {}), await client.call_tool("scene_tree", {})

    guide, tree = use(url, token, steps)

    assert not guide.is_error and "## Topics" in guide.content[0].text
    assert tree.is_error, "the editor is really not there"


def test_no_token_a_wrong_one_and_a_revoked_one_get_401_and_no_tool_runs(serve_app, editors, store):
    alice = editors("alice")
    token, record = store.issue("alice", "127.0.0.1", alice.port)
    url = serve_app(agentremote_app.create_app(store.verify))

    refused = [post(url, None), post(url, "bagi_wrong"), post(url, None, authorization=token), post(url, None, authorization=f"Basic {token}")]
    assert alice.requests() == []
    assert answered(post(url, token))
    store.revoke(record.id)
    refused.append(post(url, token))

    for response in refused:
        assert (response.status_code, response.headers["www-authenticate"], response.content) == (401, "Bearer", b"")
    assert alice.requests() == ["scene_tree"]


def test_a_host_or_an_origin_off_the_list_is_refused_before_the_token_is_looked_at(serve_app, editors, store):
    alice = editors("alice")
    token, _ = store.issue("alice", "127.0.0.1", alice.port)
    url = serve_app(agentremote_app.create_app(store.verify, allowed_origins=["https://editor.example"]))

    assert post(url, token, host="evil.example:80").status_code == 421
    assert post(url, "bagi_wrong", host="127.0.0.1.evil.example").status_code == 421
    assert post(url, token, host="localhost:80@evil.example").status_code == 421
    assert post(url, token, origin="https://evil.example").status_code == 403
    assert post(url, token, origin="null").status_code == 403
    assert alice.requests() == []
    assert answered(post(url, token, origin="https://editor.example", host="[::1]:9"))


def test_a_body_over_the_limit_is_413_and_another_method_than_post_is_405(serve_app, editors, store):
    alice = editors("alice")
    token, _ = store.issue("alice", "127.0.0.1", alice.port)
    url = serve_app(agentremote_app.create_app(store.verify, max_body_bytes=1000))
    large = call_body("scene_add_node", {"name": "x" * 2000})

    assert post(url, token, large).status_code == 413
    unsized = {"authorization": f"Bearer {token}", "accept": ACCEPT, "content-type": "application/json"}
    assert httpx2.post(url, content=iter([b" " * 600, b" " * 600]), headers=unsized, timeout=TIMEOUT_S).status_code == 413
    for method in ("GET", "DELETE"):
        refused = httpx2.request(method, url, headers={"authorization": f"Bearer {token}", "accept": ACCEPT}, timeout=TIMEOUT_S)
        assert (refused.status_code, refused.headers["allow"]) == (405, "POST")
    assert alice.requests() == []


def test_requests_and_failed_authentications_per_minute_are_429_until_the_window_has_room(serve_app, editors, store):
    alice, bob = editors("alice"), editors("bob")
    token, _ = store.issue("alice", "127.0.0.1", alice.port)
    other, _ = store.issue("bob", "127.0.0.1", bob.port)
    now = [1000.0]
    url = serve_app(agentremote_app.create_app(store.verify, requests_per_minute=2, failed_auths_per_minute=2, clock=lambda: now[0]))

    assert [post(url, token).status_code for _ in range(3)] == [200, 200, 429]
    assert post(url, token).headers["retry-after"] == "60"
    assert answered(post(url, other)), "the limit is one token's own"
    assert [post(url, "bagi_wrong").status_code for _ in range(3)] == [401, 401, 429]
    assert post(url, None).headers["retry-after"] == "60"
    assert answered(post(url, other)), "a live token is not refused for the failures of others"
    now[0] += WINDOW_S
    assert post(url, token).status_code == 200 and post(url, "bagi_wrong").status_code == 401


def test_a_hung_editor_holds_the_slots_of_its_own_token_even_after_the_client_left(serve_app, editors, store):
    hung, fine = editors("hung"), editors("fine")
    stuck, _ = store.issue("hung", "127.0.0.1", hung.port)
    other, _ = store.issue("fine", "127.0.0.1", fine.port)
    url = serve_app(agentremote_app.create_app(store.verify, calls_per_token=1, calls_in_all=2))
    hung.hold = True

    # Sent without waiting for the answer, so that the client leaves only once the call is in the editor
    address = urlsplit(url)
    left = http.client.HTTPConnection(address.netloc, timeout=TIMEOUT_S)
    headers = {"accept": ACCEPT, "content-type": "application/json", "authorization": f"Bearer {stuck}"}
    left.request("POST", address.path, json.dumps(call_body("scene_tree")), headers)
    assert hung.entered.acquire(timeout=TIMEOUT_S)
    left.close()

    refused = post(url, stuck)
    assert (refused.status_code, refused.headers["retry-after"]) == (429, "1")
    assert answered(post(url, other))
    assert post(url, stuck, {"jsonrpc": "2.0", "id": 2, "method": "tools/list"}).status_code == 200, "only tool calls take a slot"

    hung.release.set()
    deadline = time.monotonic() + TIMEOUT_S
    while post(url, stuck).status_code != 200:
        assert time.monotonic() < deadline, "the slot was not freed"
        time.sleep(0.05)


def test_the_calls_running_in_all_are_capped(serve_app, editors, store):
    pair = [editors("alice"), editors("bob")]
    tokens = [store.issue(editor.owner, "127.0.0.1", editor.port)[0] for editor in pair]
    url = serve_app(agentremote_app.create_app(store.verify, calls_in_all=1))
    pair[0].hold = True
    first = threading.Thread(target=post, args=(url, tokens[0]))
    first.start()
    try:
        assert pair[0].entered.acquire(timeout=TIMEOUT_S)
        assert post(url, tokens[1]).status_code == 429
    finally:
        pair[0].release.set()
        first.join(TIMEOUT_S)

    assert pair[1].requests() == []
    assert answered(post(url, tokens[1]))


def test_no_log_line_holds_a_token_or_a_body_and_no_other_header_reaches_the_mcp_server(serve_app, editors, store, caplog):
    alice = editors("alice")
    token, record = store.issue("alice", "127.0.0.1", alice.port)
    app = agentremote_app.create_app(store.verify)
    seen: list[str] = []

    async def watch(context, call_next):
        seen.extend(context.request.headers.keys())
        return await call_next(context)

    app.server.middleware.append(watch)
    url = serve_app(app)
    secrets = {"x_api_key": "sk-kept-out", "cookie": "session=kept-out"}
    caplog.set_level(logging.DEBUG)

    refusal = answered(post(url, token, call_body("scene_remove_node", {"node": "SecretNode"}), **secrets))
    post(url, token, call_body("SecretTool"))
    post(url, token, call_body("scene_add_node", {"SecretArgument": 1}))
    post(url, "bagi_SecretGuess")
    post(url, token, b'{"SecretBody": ')

    assert "SecretNode" in refusal, "the client itself gets the refusal"
    assert "x-api-key" not in seen and "cookie" not in seen and "authorization" not in seen and "content-type" in seen
    server_lines = [f"{line.getMessage()} {line.exc_text or ''}" for line in caplog.records if not line.name.startswith(("httpx", "httpcore"))]
    assert not [line for line in server_lines if "Secret" in line or "kept-out" in line], server_lines
    assert token not in caplog.text
    logged = [line.getMessage() for line in caplog.records if line.name == "agentremote"]
    assert logged == [f"token {record.id} tool scene_remove_node: error", f"token {record.id} tool (unknown): error", f"token {record.id} tool scene_add_node: error"]


@pytest.mark.parametrize("host, port", [("192.0.2.1", 17017), ("editor.example", 17017), ("127.0.0.1", None)])
def test_a_record_of_a_verify_hook_that_names_more_than_this_machine_opens_no_link(serve_app, host, port):
    record = TokenRecord("t1", "alice", host, port, "2026-01-01T00:00:00Z", None, "0" * 64)
    url = serve_app(agentremote_app.create_app(lambda token: record))

    with mock.patch.object(agentremote_app.bagi_mcp_profiles, "EditorLink") as link:
        assert post(url, "bagi_any").status_code == 403

    link.assert_not_called()


def test_the_gateway_imports_no_model_backend():
    code = (
        "import sys, agentremote_app; agentremote_app.create_app(lambda token: None); "
        "assert not [name for name in sys.modules if name.startswith(('anthropic', 'claude_agent_sdk'))]"
    )
    result = subprocess.run([sys.executable, "-c", code], cwd=Path(agentremote_app.__file__).parent, capture_output=True, text=True, check=False, timeout=120)
    assert result.returncode == 0, result.stderr
