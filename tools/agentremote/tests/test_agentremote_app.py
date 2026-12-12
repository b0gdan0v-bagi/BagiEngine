"""The gateway (agentremote_app.py) under uvicorn, with an MCP client and with bare requests, over fake control servers."""

import asyncio
import json
import logging
import subprocess
import sys
import threading
import time
from pathlib import Path

import pytest
from fake_control_server import FakeControlServer, FakeError

pytest.importorskip("mcp")

import agentremote_app  # noqa: E402
import httpx2  # noqa: E402
import mcp  # noqa: E402
from agentchat_tools import REMOTE_TOOLS  # noqa: E402
from agentremote_tokens import TokenStore  # noqa: E402
from mcp.client.streamable_http import streamable_http_client  # noqa: E402

HANDSHAKE_METHODS = ("status", "list_games", "client_hello")
TIMEOUT_S = 30.0
ACCEPT = "application/json, text/event-stream"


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
        if method == "list_games":
            return {"active": "Fake", "games": [{"name": "Fake", "controllable": True}]}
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


def call_body(name: str, arguments: dict | None = None) -> dict:
    return {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": name, "arguments": arguments or {}}}


def post(url: str, token: str | None, body=None, timeout: float = TIMEOUT_S, **headers: str) -> httpx2.Response:
    """A request without an MCP client; `body` is a JSON value or the bytes themselves."""
    sent = {"accept": ACCEPT, "content-type": "application/json", **{name.replace("_", "-"): value for name, value in headers.items()}}
    if token is not None:
        sent["authorization"] = f"Bearer {token}"
    content = body if isinstance(body, bytes) else json.dumps(call_body("scene_tree") if body is None else body).encode()
    return httpx2.post(url, content=content, headers=sent, timeout=timeout)


def answered(response: httpx2.Response) -> str:
    """The text of the tool's answer."""
    assert response.status_code == 200, response.status_code
    return response.json()["result"]["content"][0]["text"]


def use(url: str, token: str, steps, mode: str = "auto"):
    """Runs `await steps(client)` with an MCP client that carries the token."""

    async def run():
        async with httpx2.AsyncClient(headers={"Authorization": f"Bearer {token}"}, timeout=TIMEOUT_S) as http:
            async with mcp.Client(streamable_http_client(url, http_client=http), mode=mode) as client:
                return await steps(client)

    return asyncio.run(run())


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
    now[0] += agentremote_app.WINDOW_S
    assert post(url, token).status_code == 200 and post(url, "bagi_wrong").status_code == 401


def test_a_hung_editor_holds_the_slots_of_its_own_token_even_after_the_client_left(serve_app, editors, store):
    hung, fine = editors("hung"), editors("fine")
    stuck, _ = store.issue("hung", "127.0.0.1", hung.port)
    other, _ = store.issue("fine", "127.0.0.1", fine.port)
    url = serve_app(agentremote_app.create_app(store.verify, calls_per_token=1, calls_in_all=2))
    hung.hold = True

    with pytest.raises(httpx2.TimeoutException):
        post(url, stuck, timeout=2.0)
    assert hung.entered.acquire(timeout=TIMEOUT_S)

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


def test_the_gateway_imports_no_model_backend():
    code = (
        "import sys, agentremote_app; agentremote_app.create_app(lambda token: None); "
        "assert not [name for name in sys.modules if name.startswith(('anthropic', 'claude_agent_sdk', 'agentchat_claude', 'agentchat_agent', 'agentchat_backend'))]"
    )
    result = subprocess.run([sys.executable, "-c", code], cwd=Path(agentremote_app.__file__).parent, capture_output=True, text=True, check=False, timeout=120)
    assert result.returncode == 0, result.stderr
