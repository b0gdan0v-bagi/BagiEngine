"""The gateway as a host serves it: mounted in a Starlette app under uvicorn, with sessions of its own and editor pages (fake_page.py) that link."""

import asyncio
import contextlib
import json
import logging
import queue
import threading
import time
from urllib.parse import urlsplit

import pytest

pytest.importorskip("mcp")
pytest.importorskip("websockets")

import agentremote_app  # noqa: E402
from bagi_mcp_profiles import REMOTE_NOT_REACHABLE  # noqa: E402
from agentremote_link import TabLimits  # noqa: E402
from agentremote_tokens import TokenStore  # noqa: E402
from bagi_control_client import HandshakeError  # noqa: E402
from fake_page import WAIT_SECONDS, FakePage  # noqa: E402
from gateway_client import TIMEOUT_S, answered, call_body, post, use  # noqa: E402
from starlette.applications import Starlette  # noqa: E402
from starlette.requests import HTTPConnection  # noqa: E402
from starlette.routing import Mount  # noqa: E402

ORIGIN = "https://editor.example"
SESSIONS = {"cookie-of-alice": "alice", "cookie-of-bob": "bob"}


def session_user(scope: dict) -> str | None:
    return SESSIONS.get(HTTPConnection(scope).cookies.get("session", ""))


class Tab:
    """An editor page that says which one it is and keeps what it got; `held` makes its `scene_tree` wait for `release`."""

    def __init__(self, port: int, user: str, name: str | None = None, **upgrade) -> None:
        self.name = name or user
        self.held = False
        self.waiting: queue.Queue[tuple[str, int]] = queue.Queue()
        self.calls: list[str] = []
        upgrade = {"origin": ORIGIN, "path": "/agent/link", "headers": {"Cookie": f"session=cookie-of-{user}"}} | upgrade
        self.page = FakePage(port, None, self._answer, **upgrade)

    def release(self) -> None:
        channel, request_id = self.waiting.get(timeout=WAIT_SECONDS)
        self.page.send(f"{channel} {json.dumps({'id': request_id, 'ok': True, 'result': {'page': self.name}})}")

    def _answer(self, channel: int, text: str) -> str | None:
        request = json.loads(text)
        method = request["method"]
        if method == "list_games":
            result = {"active": "Fake", "games": [{"name": "Fake", "controllable": True}]}
        elif method in ("status", "client_hello"):
            result = {}
        else:
            self.calls.append(method)
            if self.held and method == "scene_tree":
                self.waiting.put((str(channel), request["id"]))
                return None
            result = {"page": self.name}
        return json.dumps({"id": request["id"], "ok": True, "result": result})


@pytest.fixture
def store(tmp_path):
    return TokenStore(tmp_path / "tokens.json")


@pytest.fixture
def host(serve_app, store):
    """Mounts a gateway at /agent in an app of a host and answers (the gateway, the port, the URL of the MCP path)."""

    def mount(**settings):
        settings = {"session": session_user, "allowed_origins": [ORIGIN], "verify": store.verify} | settings
        gateway = agentremote_app.create_app(settings.pop("verify"), **settings)

        @contextlib.asynccontextmanager
        async def lifespan(_):
            async with gateway.run():
                yield

        url = serve_app(Starlette(routes=[Mount("/agent", app=gateway)], lifespan=lifespan))
        port = urlsplit(url).port
        return gateway, port, f"http://127.0.0.1:{port}/agent/mcp"

    return mount


@pytest.fixture
def tabs(host):  # asks for `host` so that the pages close before the server stops
    """Links a page and waits until the gateway has it."""
    opened: list[Tab] = []

    def link(gateway, port: int, user: str, name: str | None = None, **upgrade) -> Tab:
        opened.append(Tab(port, user, name, **upgrade))
        deadline = time.monotonic() + WAIT_SECONDS
        while not gateway.tabs.is_linked(user):
            assert time.monotonic() < deadline, f"the tab of {user} did not link"
            time.sleep(0.01)
        return opened[-1]

    yield link
    for tab in opened:
        tab.page.close()


def refused_text(response) -> str:
    result = response.json()["result"]
    assert result["isError"]
    return result["content"][0]["text"]


def test_each_token_of_a_mounted_gateway_reaches_the_linked_tab_of_its_own_user(host, tabs, store):
    gateway, port, url = host()
    tokens = {user: store.issue(user)[0] for user in ("alice", "bob")}
    assert REMOTE_NOT_REACHABLE in refused_text(post(url, tokens["alice"]))
    pages = {user: tabs(gateway, port, user) for user in tokens}

    async def steps(client):
        return await client.call_tool("scene_add_node", {"name": "A"})

    for user, token in tokens.items():
        assert json.loads(use(url, token, steps).content[0].text) == {"page": user}
        assert json.loads(answered(post(url, token))) == {"page": user}

    assert all(page.calls == ["scene_add_node", "scene_tree"] for page in pages.values())


@pytest.mark.parametrize(
    "upgrade",
    [
        {"origin": None},
        {"origin": "https://elsewhere.example"},
        {"host": "elsewhere.example"},
        {"path": "/agent/other"},
        {"path": "/agent/mcp"},
    ],
)
def test_an_upgrade_that_is_not_the_editor_pages_own_is_refused_before_the_accept(host, upgrade):
    gateway, port, _ = host()

    with pytest.raises(HandshakeError) as refused:
        Tab(port, "alice", **upgrade)

    assert refused.value.status == 403 and not gateway.tabs.is_linked("alice")


@pytest.mark.parametrize("settings, user", [({}, "nobody"), ({"session": None}, "alice")])
def test_a_page_with_no_session_is_told_to_sign_in(host, settings, user):
    gateway, port, _ = host(**settings)

    page = Tab(port, user).page

    assert page.wait_closed() == (1008, "sign_in")
    page.close()
    assert not gateway.tabs.is_linked(user)


def test_a_full_gateway_refuses_another_user_before_the_accept_and_takes_the_same_one_again(host, tabs):
    gateway, port, _ = host(tab_limits=TabLimits(tabs=1))
    first = tabs(gateway, port, "alice")

    with pytest.raises(HandshakeError):
        Tab(port, "bob")
    tabs(gateway, port, "alice", "second")

    assert first.page.wait_closed() == (1008, "replaced")


def test_a_revocation_holds_while_the_tab_stays_linked(host, tabs, store):
    gateway, port, url = host()
    token, record = store.issue("alice")
    tab = tabs(gateway, port, "alice")
    assert answered(post(url, token))

    store.revoke(record.id)

    assert post(url, token).status_code == 401 and tab.calls == ["scene_tree"]
    assert gateway.tabs.is_linked("alice")


def test_a_users_tab_holds_two_links_and_one_with_a_call_running_is_kept(host, tabs, store):
    gateway, port, url = host()
    tokens = [store.issue("alice")[0] for _ in range(3)]
    tab = tabs(gateway, port, "alice")
    tab.held = True
    answers: list[str] = []
    running = threading.Thread(target=lambda: answers.append(answered(post(url, tokens[0]))))
    running.start()
    deadline = time.monotonic() + WAIT_SECONDS
    while tab.waiting.empty():
        assert time.monotonic() < deadline
        time.sleep(0.01)
    for token in tokens[1:]:  # channel 2, then channel 3: the second token's link makes room, not the busy first
        assert answered(post(url, token, call_body("scene_add_node", {"name": "A"})))

    notices = []
    while not notices:
        message = tab.page.next_message()
        if " " not in message:
            notices.append(message)
    assert notices == ["2"]
    tab.release()
    running.join(TIMEOUT_S)
    assert answers and json.loads(answers[0]) == {"page": "alice"}


def test_the_hooks_of_a_host_may_be_async(host, tabs, store):
    async def verify(token):
        await asyncio.sleep(0)
        return store.verify(token)

    async def session(scope):
        await asyncio.sleep(0)
        return session_user(scope)

    gateway, port, url = host(verify=verify, session=session)
    token, _ = store.issue("bob")
    tabs(gateway, port, "bob")

    assert json.loads(answered(post(url, token))) == {"page": "bob"}
    assert post(url, "bagi_wrong").status_code == 401


def test_a_cookie_reaches_no_tool_and_no_log(host, tabs, store, caplog):
    for logger in ("agentremote", "mcp"):
        caplog.set_level(logging.DEBUG, logger=logger)
    gateway, port, url = host()
    token, _ = store.issue("alice")
    tab = tabs(gateway, port, "alice")

    assert answered(post(url, token, cookie="session=cookie-of-bob"))
    tab.page.close()

    messages = []
    while not tab.page.messages.empty():
        messages.append(tab.page.messages.get())
    assert messages and caplog.records
    assert "cookie-of-" not in caplog.text + " ".join(messages)
