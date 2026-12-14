"""The tab link (agentremote_link.py): pages played over the ASGI receive / send of an accepted WebSocket, with no socket and no WebSocket library."""

import asyncio
import concurrent.futures
import functools
import json
import logging
import queue
import threading

import pytest
from agentremote_link import TabClient, TabHub, TabLimits
from bagi_control_client import ConnectionClosed, ControlError
from bagi_session import GameSession, SessionError

WAIT_S = 30.0
SHORT_S = 0.05
HELLO = '{"bagiControlLink":1}'


class Page:
    """A page on one accepted WebSocket. It answers the handshake calls of a session itself; every other request waits for `answer`, or gets `result`."""

    def __init__(self, loop, hub: TabHub, user: str, hello: str | None = HELLO, result=None) -> None:
        self.messages: queue.Queue[str] = queue.Queue()
        self.close_status: tuple[int, str] | None = None
        self._loop = loop
        self._result = result
        self._incoming: asyncio.Queue[dict] = asyncio.Queue()
        self._closed = threading.Event()
        self.served = asyncio.run_coroutine_threadsafe(hub.serve(user, self._incoming.get, self._send), loop)
        if hello is not None:
            self.say(hello)

    def put(self, message: dict) -> None:
        self._loop.call_soon_threadsafe(self._incoming.put_nowait, message)

    def say(self, text: str) -> None:
        self.put({"type": "websocket.receive", "text": text})

    def leave(self) -> None:
        self.put({"type": "websocket.disconnect", "code": 1001})
        self.served.result(WAIT_S)

    def next_request(self) -> tuple[str, dict]:
        """The next request that waits for an answer, as (channel, request)."""
        channel, _, request = self.messages.get(timeout=WAIT_S).partition(" ")
        return channel, json.loads(request)

    def answer(self, channel: str, request: dict, result) -> None:
        self.say(f"{channel} {json.dumps({'id': request['id'], 'ok': True, 'result': result})}")

    def wait_closed(self) -> tuple[int, str] | None:
        assert self._closed.wait(WAIT_S), "the hub did not close the page"
        self.served.result(WAIT_S)
        return self.close_status

    async def _send(self, message: dict) -> None:
        if message["type"] == "websocket.close":
            self.close_status = message["code"], message["reason"]
            self._closed.set()
            self._incoming.put_nowait({"type": "websocket.disconnect", "code": message["code"]})
            return
        channel, space, text = message["text"].partition(" ")
        request = json.loads(text) if space else None
        if request is not None and request["method"] in ("client_hello", "status", "list_games"):
            games = {"active": "Fake", "games": [{"name": "Fake", "controllable": True}]}
            self.answer(channel, request, games if request["method"] == "list_games" else {})
            return
        self.messages.put(message["text"])
        if request is not None and self._result is not None:
            self.answer(channel, request, self._result)


@pytest.fixture
def loop():
    loop = asyncio.new_event_loop()
    thread = threading.Thread(target=loop.run_forever, daemon=True)
    thread.start()
    yield loop
    loop.call_soon_threadsafe(loop.stop)
    thread.join(WAIT_S)
    loop.close()


@pytest.fixture
def link(loop):
    """Makes hubs and their pages, and ends every link after the test."""
    hubs: list[TabHub] = []
    pages: list[Page] = []

    class Link:
        def hub(self, **limits) -> TabHub:
            hubs.append(TabHub(TabLimits(**limits)))
            return hubs[-1]

        def page(self, hub: TabHub, user: str, **settings) -> Page:
            pages.append(Page(loop, hub, user, **settings))
            settled = settings.get("hello", HELLO) == HELLO
            while settled and not pages[-1].served.done() and not asyncio.run_coroutine_threadsafe(_linked(hub, user), loop).result(WAIT_S):
                pass
            return pages[-1]

    yield Link()
    for hub in hubs:
        loop.call_soon_threadsafe(hub.close)
    for page in pages:
        page.served.result(WAIT_S)


async def _linked(hub: TabHub, user: str) -> bool:
    await asyncio.sleep(0.001)
    return hub.is_linked(user)


def client(hub: TabHub, user: str, timeout: float = WAIT_S) -> TabClient:
    made = TabClient(hub, user, timeout=timeout)
    made.connect()
    return made


@pytest.fixture
def threads():
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        yield pool


@pytest.mark.parametrize(
    "hello, status",
    [
        ('{"bagiControlLink":1,"token":"abc"}', (1008, "bad_hello")),
        ('{"bagiControlLink":2}', (1008, "bad_hello")),
        ('{"bagiControlLink":true}', (1008, "bad_hello")),
        ("{}", (1008, "bad_hello")),
        ("[1]", (1008, "bad_hello")),
        ('1 {"bagiControlLink":1}', (1008, "bad_hello")),
        ('{"bagiControlLink":1' + " " * 1024 + "}", (1009, "too_big")),
    ],
)
def test_only_the_exact_hello_links_a_tab(link, hello, status):
    hub = link.hub()
    page = link.page(hub, "alice", hello=hello)
    assert page.wait_closed() == status
    assert not hub.is_linked("alice")


def test_a_binary_first_message_and_a_silent_page_link_nothing(link):
    hub = link.hub(hello_timeout_s=SHORT_S)
    binary = link.page(hub, "alice", hello=None)
    binary.put({"type": "websocket.receive", "bytes": HELLO.encode()})
    assert binary.wait_closed() == (1008, "bad_hello")
    assert link.page(hub, "alice", hello=None).wait_closed() == (1008, "bad_hello")
    assert not hub.is_linked("alice")


def test_a_session_reaches_its_tab_over_a_channel_of_its_own(link, caplog):
    caplog.set_level(logging.DEBUG, logger="agentremote")
    hub = link.hub()
    page = link.page(hub, "secret-user-id", result={"secret": "content"})
    session = GameSession(client_name="agentchat", client_factory=functools.partial(TabClient, hub, "secret-user-id"))

    assert session.connect()["game"] == "Fake"
    assert session.call("scene_tree", {"node": "A"}) == {"secret": "content"}
    assert page.next_request() == ("1", {"id": 4, "method": "scene_tree", "params": {"node": "A"}})
    session.close()
    assert page.messages.get(timeout=WAIT_S) == "1"  # the channel's notice

    session.connect()
    assert session.call("scene_tree") == {"secret": "content"}
    assert page.next_request()[0] == "2"
    session.close()
    page.leave()
    assert caplog.records and "secret" not in caplog.text

    with pytest.raises(SessionError):
        session.connect()


def test_two_users_call_at_once_and_each_tab_sees_only_its_own(link, threads):
    hub = link.hub()
    users = ("alice", "bob")
    pages = {user: link.page(hub, user) for user in users}
    clients = {user: client(hub, user) for user in users}
    calls = {user: threads.submit(clients[user].call, "scene_tree", {"of": user}) for user in users}

    waiting = {user: pages[user].next_request() for user in users}
    for user in reversed(users):
        channel, request = waiting[user]
        assert request["params"] == {"of": user}
        pages[user].answer(channel, request, f"the tab of {user}")

    assert {user: call.result(WAIT_S) for user, call in calls.items()} == {user: f"the tab of {user}" for user in users}
    assert all(page.messages.empty() for page in pages.values())


def test_a_tab_that_leaves_wakes_its_waiting_call(link, threads):
    hub = link.hub()
    page = link.page(hub, "alice")
    waiting = client(hub, "alice")
    call = threads.submit(waiting.call, "scene_tree")
    page.next_request()

    page.leave()

    with pytest.raises(ConnectionClosed):
        call.result(WAIT_S)
    with pytest.raises(ConnectionClosed):
        waiting.call("scene_tree")
    with pytest.raises(ConnectionClosed):
        client(hub, "alice")


def test_a_newer_tab_replaces_the_linked_one_and_stopping_ends_it(link, loop, threads):
    hub = link.hub()
    first = link.page(hub, "alice")
    old = client(hub, "alice")
    call = threads.submit(old.call, "scene_tree")
    first.next_request()

    second = link.page(hub, "alice", result="second")

    assert first.wait_closed() == (1008, "replaced")
    with pytest.raises(ConnectionClosed) as closed:
        call.result(WAIT_S)
    assert closed.value.code == 1008
    new = client(hub, "alice")
    assert new.call("scene_tree") == "second"

    loop.call_soon_threadsafe(hub.close)
    assert second.wait_closed() == (1001, "stopping")
    with pytest.raises(ConnectionClosed):
        new.call("scene_tree")


def test_a_late_answer_and_an_unknown_one_reach_nobody(link, threads):
    hub = link.hub()
    page = link.page(hub, "alice")
    slow = client(hub, "alice", timeout=SHORT_S)
    with pytest.raises(TimeoutError):
        slow.call("scene_tree")
    channel, request = page.next_request()
    slow.close()
    assert page.messages.get(timeout=WAIT_S) == channel

    next_client = client(hub, "alice")
    call = threads.submit(next_client.call, "scene_tree")
    next_channel, next_request = page.next_request()
    page.answer(channel, request, "late")
    page.answer("999", next_request, "unknown")
    page.say('0 {"event":"state_changed"}')
    page.answer(next_channel, next_request, "mine")
    page.answer(next_channel, next_request, "a second answer")

    assert call.result(WAIT_S) == "mine"
    assert hub.is_linked("alice") and next_client.events == []


@pytest.mark.parametrize(
    "message, status",
    [
        ("no-channel", (1002, "bad_message")),
        ("01 {}", (1002, "bad_message")),
        ("x {}", (1002, "bad_message")),
        ("1", (1002, "bad_message")),
        (None, (1002, "bad_message")),
        ("1 " + "x" * 100, (1009, "too_big")),
        ("1 " + "é" * 60, (1009, "too_big")),  # 62 characters, 122 bytes
    ],
)
def test_a_message_that_breaks_the_protocol_ends_the_link(link, message, status):
    hub = link.hub(page_message_bytes=100)
    page = link.page(hub, "alice")
    page.put({"type": "websocket.receive", "bytes": b"1 {}"} if message is None else {"type": "websocket.receive", "text": message})
    assert page.wait_closed() == status
    assert not hub.is_linked("alice")


def test_a_flood_of_messages_nobody_asked_for_ends_the_link(link):
    hub = link.hub(unasked_per_minute=3)
    page = link.page(hub, "alice", result="answered")
    asking = client(hub, "alice")
    for message in ('0 {"event":"state_changed"}', "7 {}", '0 {"event":"state_changed"}'):
        page.say(message)
    for _ in range(5):  # an answer that was asked for does not count
        assert asking.call("scene_tree") == "answered"
    page.say("0 {}")
    assert page.wait_closed() == (1008, "flood")


def test_the_tabs_in_all_are_limited_and_a_user_only_replaces_their_own(link):
    hub = link.hub(tabs=1)
    first = link.page(hub, "alice")
    assert not hub.has_room("bob")
    assert link.page(hub, "bob").wait_closed() == (1013, "busy")

    link.page(hub, "alice")

    assert first.wait_closed() == (1008, "replaced")
    assert hub.is_linked("alice") and not hub.is_linked("bob")


def test_a_request_over_the_limit_is_not_sent(link):
    hub = link.hub(request_bytes=200)
    page = link.page(hub, "alice", result="answered")
    asking = client(hub, "alice")

    with pytest.raises(ControlError) as refused:  # 40 characters that JSON writes as 240 bytes
        asking.call("scene_add_node", {"name": "é" * 40})

    assert refused.value.code == "request_too_large" and page.messages.empty()
    assert asking.call("scene_tree") == "answered"
    assert page.next_request()[1]["method"] == "scene_tree"


@pytest.mark.parametrize(
    "answer",
    [
        "not JSON",
        "[1]",
        "[" * 100_000,
        '{"ok":true,"result":1}',
        '{"id":99,"ok":true,"result":1}',
        '{"id":true,"ok":true,"result":1}',
        '{"id":1,"ok":true}',
        '{"id":1,"ok":"yes","result":1}',
        '{"id":1,"ok":false,"error":"text"}',
        '{"id":1,"ok":false,"error":{"code":[[1]]}}',
        '{"id":1,"ok":true,"result":1,"event":"x"}',
    ],
)
def test_a_malformed_answer_drops_its_channel_alone(link, threads, answer):
    hub = link.hub()
    page = link.page(hub, "alice")
    asking = client(hub, "alice")
    call = threads.submit(asking.call, "scene_tree")
    channel, _ = page.next_request()

    page.say(f"{channel} {answer}")

    with pytest.raises(ConnectionClosed):
        call.result(WAIT_S)
    assert page.messages.get(timeout=WAIT_S) == channel
    assert hub.is_linked("alice")


def test_the_error_of_a_request_the_page_could_not_read_reaches_the_caller(link, threads):
    hub = link.hub()
    page = link.page(hub, "alice")
    call = threads.submit(client(hub, "alice").call, "scene_tree")
    channel, _ = page.next_request()

    page.say(channel + ' {"id":null,"ok":false,"error":{"code":"parse_error","message":"m"}}')

    with pytest.raises(ControlError) as refused:
        call.result(WAIT_S)
    assert refused.value.code == "parse_error"


def test_a_limit_below_one_is_refused():
    with pytest.raises(ValueError):
        TabLimits(tabs=0)
