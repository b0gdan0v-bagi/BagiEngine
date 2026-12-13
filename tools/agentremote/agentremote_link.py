"""The gateway's end of the control link: the editor tabs that users' pages hold open, and a control client over a tab (tools/agentremote/CLAUDE.md, "The tab link").

    hub = TabHub()
    await hub.serve(user, receive, send)              # an accepted WebSocket of ASGI, until the link ends
    client = TabClient(hub, user, name="agentchat")   # on a worker thread, never on the one of the loop

The protocol and its limits are those of the control bridge (.claude/rules/control-web-link.md), but the hello has no token: the caller of serve() says whose
the page is. Standard library only; every byte of a page is untrusted.
"""

import asyncio
import contextlib
import itertools
import json
import logging
import math
import queue
import re
import sys
import threading
import time
from collections import deque
from dataclasses import astuple, dataclass
from pathlib import Path
from typing import Any, Awaitable, Callable

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "control"))

from bagi_bridge import (  # noqa: E402
    CLOSE_GOING_AWAY,
    CLOSE_POLICY_VIOLATION,
    CLOSE_PROTOCOL_ERROR,
    CLOSE_TOO_BIG,
    HELLO_TIMEOUT_SECONDS,
    LINK_VERSION,
    MAX_HELLO_BYTES,
    MAX_PAGE_MESSAGE_BYTES,
    MAX_REQUEST_BYTES,
    REASON_BAD_HELLO,
)
from bagi_control_client import DEFAULT_TIMEOUT, BagiControlClient, ConnectionClosed, ControlError  # noqa: E402

WINDOW_S = 60.0
UNASKED_PER_MINUTE = 1200  # messages of one tab that answer no request; a running game pushes one per action
MAX_TABS = 64  # linked at once, one of each user
CLOSE_TIMEOUT_S = 5.0  # how long the close frame of a link that ends may take, the page's answer included
CLOSE_TRY_LATER = 1013

REASON_BAD_MESSAGE = "bad_message"
REASON_TOO_BIG = "too_big"
REASON_FLOOD = "flood"
REASON_REPLACED = "replaced"
REASON_FULL = "busy"
REASON_STOPPING = "stopping"
REASON_LEFT = "the tab left"

_CHANNEL = re.compile(r"0|[1-9][0-9]{0,18}")

LOG = logging.getLogger("agentremote")

Receive = Callable[[], Awaitable[dict]]
Send = Callable[[dict], Awaitable[None]]


class RateWindow:
    """At most `limit` events in any WINDOW_S seconds."""

    def __init__(self, limit: int, clock: Callable[[], float]) -> None:
        self._limit = limit
        self._clock = clock
        self._times: deque[float] = deque()

    def take(self) -> int | None:
        """Counts one event and answers None, or, when the window is full, the seconds until it has room."""
        now = self._clock()
        while self._times and now - self._times[0] >= WINDOW_S:
            self._times.popleft()
        if len(self._times) >= self._limit:
            return max(1, math.ceil(WINDOW_S - (now - self._times[0])))
        self._times.append(now)
        return None


@dataclass(frozen=True)
class TabLimits:
    hello_bytes: int = MAX_HELLO_BYTES
    hello_timeout_s: float = HELLO_TIMEOUT_SECONDS
    page_message_bytes: int = MAX_PAGE_MESSAGE_BYTES  # of UTF-8
    request_bytes: int = MAX_REQUEST_BYTES  # more would end the page's transport, and the whole link with it
    unasked_per_minute: int = UNASKED_PER_MINUTE
    tabs: int = MAX_TABS

    def __post_init__(self) -> None:
        if min(astuple(self)) <= 0:
            raise ValueError("every limit has to be above 0")


def _too_big(text: str, limit: int) -> bool:
    """Over `limit` bytes of UTF-8; a text is encoded only when its length leaves that open."""
    return len(text) > limit or (len(text) * 4 > limit and len(text.encode("utf-8", "surrogatepass")) > limit)


@dataclass(frozen=True)
class _Ending:
    """Why a link ends; `tell` says the page is still there to get a close frame."""

    code: int
    reason: str
    tell: bool = True


class _Channel:
    """One control connection of a tab: the answers its client has not read, then None once the tab is gone."""

    def __init__(self) -> None:
        self.answers: queue.SimpleQueue[str | None] = queue.SimpleQueue()
        self.asked = 0  # requests with no answer yet: only those are queued, so a page cannot grow the queue


class _Tab:
    """One linked page. The loop's thread reads and writes its socket; clients on other threads reach it through the lock and `outbox`."""

    def __init__(self, loop: asyncio.AbstractEventLoop, unasked: RateWindow) -> None:
        self.outbox: asyncio.Queue[str | None] = asyncio.Queue()  # None: the link ends
        self.unasked = unasked
        self.ending: _Ending | None = None
        self._loop = loop
        self._lock = threading.Lock()
        self._channels: dict[int, _Channel] = {}

    def open(self, number: int) -> _Channel:
        with self._lock:
            self._raise_when_ended()
            channel = self._channels[number] = _Channel()
        return channel

    def request(self, number: int, text: str) -> None:
        with self._lock:
            self._raise_when_ended()
            self._channels[number].asked += 1
            self._post(f"{number} {text}")

    def drop(self, number: int) -> None:
        """Tells the page that the channel's connection ended."""
        with self._lock:
            if self._channels.pop(number, None) is not None:
                with contextlib.suppress(ConnectionClosed):
                    self._post(str(number))

    def deliver(self, number: int, answer: str) -> bool:
        """False for a message nobody asked for: a push (channel 0), a channel that is gone, a second answer."""
        with self._lock:
            channel = self._channels.get(number)
            if channel is None or channel.asked == 0:
                return False
            channel.asked -= 1
            channel.answers.put(answer)
        return True

    def end(self, ending: _Ending) -> bool:
        """Wakes every waiting call; the first ending counts, and a later one answers False."""
        with self._lock:
            if self.ending is not None:
                return False
            self.ending = ending
            for channel in self._channels.values():
                channel.answers.put(None)
            self._channels.clear()
            with contextlib.suppress(ConnectionClosed):
                self._post(None)
        return True

    def _raise_when_ended(self) -> None:
        if self.ending is not None:
            raise ConnectionClosed(self.ending.code, self.ending.reason)

    def _post(self, message: str | None) -> None:
        try:
            self._loop.call_soon_threadsafe(self.outbox.put_nowait, message)
        except RuntimeError as error:  # the server has stopped and closed its loop
            raise ConnectionClosed(CLOSE_GOING_AWAY, REASON_STOPPING) from error


class TabHub:
    """One linked tab per user. It holds them in memory: one process serves the pages and the calls."""

    def __init__(self, limits: TabLimits = TabLimits(), clock: Callable[[], float] = time.monotonic) -> None:
        self.limits = limits
        self._clock = clock
        self._lock = threading.Lock()
        self._tabs: dict[str, _Tab] = {}
        self._numbers = itertools.count(1)  # a channel is never used again, so a late answer reaches nobody

    def is_linked(self, user: str) -> bool:
        with self._lock:
            return user in self._tabs

    def has_room(self, user: str) -> bool:
        """Whether a page of the user may link: a user who has a tab only replaces it."""
        with self._lock:
            return user in self._tabs or len(self._tabs) < self.limits.tabs

    def open_channel(self, user: str) -> tuple[_Tab, int, _Channel]:
        """A new channel of the user's tab; ConnectionClosed when none is linked."""
        with self._lock:
            tab = self._tabs.get(user)
            if tab is None:
                raise ConnectionClosed(reason="no tab is linked")
            number = next(self._numbers)
        return tab, number, tab.open(number)

    async def serve(self, user: str, receive: Receive, send: Send) -> None:
        """The page at the other end of an accepted WebSocket is `user`'s: judges its hello, then serves it until the link ends."""
        try:
            hello = await asyncio.wait_for(receive(), self.limits.hello_timeout_s)
        except asyncio.TimeoutError:
            return await self._close(send, _Ending(CLOSE_POLICY_VIOLATION, REASON_BAD_HELLO))
        if hello["type"] != "websocket.receive":
            return
        refusal = self._hello_refusal(hello.get("text"))
        if refusal is None and not self.has_room(user):
            refusal = _Ending(CLOSE_TRY_LATER, REASON_FULL)
        if refusal is not None:
            LOG.info("a tab was refused: %s", refusal.reason)
            return await self._close(send, refusal)

        tab = _Tab(asyncio.get_running_loop(), RateWindow(self.limits.unasked_per_minute, self._clock))
        with self._lock:
            replaced, self._tabs[user] = self._tabs.get(user), tab
        if replaced is not None:  # the newer one wins: a half-open connection of a phone would otherwise lock its user out
            self._end(user, replaced, _Ending(CLOSE_POLICY_VIOLATION, REASON_REPLACED))
        LOG.info("a tab linked")
        reader = asyncio.create_task(self._read(tab, receive))
        writer = asyncio.create_task(self._write(tab, send))
        try:
            done, pending = await asyncio.wait((reader, writer), return_when=asyncio.FIRST_COMPLETED)
            for task in done:
                self._end(user, tab, task.result())
            if pending:
                await asyncio.wait(pending, timeout=CLOSE_TIMEOUT_S)  # the close goes out and the page answers it
        finally:
            self._end(user, tab, _Ending(CLOSE_GOING_AWAY, REASON_STOPPING))  # a serve that is cancelled
            reader.cancel()
            writer.cancel()
            await asyncio.gather(reader, writer, return_exceptions=True)

    def close(self) -> None:
        """Ends every link, on the loop's thread; every waiting call is woken."""
        with self._lock:
            tabs, self._tabs = list(self._tabs.values()), {}
        for tab in tabs:
            tab.end(_Ending(CLOSE_GOING_AWAY, REASON_STOPPING))

    def _end(self, user: str, tab: _Tab, ending: _Ending) -> None:
        with self._lock:
            if self._tabs.get(user) is tab:
                del self._tabs[user]
        if tab.end(ending):
            LOG.info("a tab's link ended: %s", ending.reason)

    def _hello_refusal(self, text: str | None) -> _Ending | None:
        """Why the first message of a page does not link it; None when it does."""
        if text is not None and _too_big(text, self.limits.hello_bytes):
            return _Ending(CLOSE_TOO_BIG, REASON_TOO_BIG)
        try:
            hello = None if text is None else json.loads(text)
        except (ValueError, RecursionError):
            hello = None
        if not isinstance(hello, dict) or set(hello) != {"bagiControlLink"}:
            return _Ending(CLOSE_POLICY_VIOLATION, REASON_BAD_HELLO)
        version = hello["bagiControlLink"]
        if type(version) is not int or version != LINK_VERSION:
            return _Ending(CLOSE_POLICY_VIOLATION, REASON_BAD_HELLO)
        return None

    async def _read(self, tab: _Tab, receive: Receive) -> _Ending:
        """Takes the page's messages until its side ends the link."""
        while True:
            message = await receive()
            if message["type"] != "websocket.receive":
                return _Ending(message.get("code", CLOSE_GOING_AWAY), REASON_LEFT, tell=False)
            text = message.get("text")
            if text is None:
                return _Ending(CLOSE_PROTOCOL_ERROR, REASON_BAD_MESSAGE)
            if _too_big(text, self.limits.page_message_bytes):
                return _Ending(CLOSE_TOO_BIG, REASON_TOO_BIG)
            number, space, answer = text.partition(" ")
            if not space or _CHANNEL.fullmatch(number) is None:
                return _Ending(CLOSE_PROTOCOL_ERROR, REASON_BAD_MESSAGE)
            if not tab.deliver(int(number), answer) and tab.unasked.take() is not None:
                return _Ending(CLOSE_POLICY_VIOLATION, REASON_FLOOD)

    async def _write(self, tab: _Tab, send: Send) -> _Ending:
        """Sends what the clients queued and, when the link ends, its close frame. One task sends, so no two sends meet."""
        with contextlib.suppress(OSError, RuntimeError):  # the page went while we sent
            while (text := await tab.outbox.get()) is not None and tab.ending is None:
                await send({"type": "websocket.send", "text": text})
            if tab.ending is not None and tab.ending.tell:
                await self._close(send, tab.ending)
        return _Ending(CLOSE_GOING_AWAY, REASON_LEFT, tell=False)

    @staticmethod
    async def _close(send: Send, ending: _Ending) -> None:
        with contextlib.suppress(OSError, RuntimeError):
            await send({"type": "websocket.close", "code": ending.code, "reason": ending.reason})


def _is_answer(message: Any, request_id: int) -> bool:
    """Whether a message is the answer BagiControlClient.call() can read without raising anything of its own."""
    if not isinstance(message, dict) or "event" in message or type(message.get("id")) is not int or message["id"] != request_id:
        return False
    if message.get("ok") is True:
        return "result" in message
    error = message.get("error")
    return message.get("ok") is False and isinstance(error, dict) and all(isinstance(error.get(name, ""), str) for name in ("code", "message"))


class TabClient(BagiControlClient):
    """A control connection to a user's linked tab: a channel of the link in place of a socket. Its methods block, so they run on a worker thread.

    No tab, a tab that left and a replaced tab are ConnectionClosed; an answer that does not come in `timeout` is TimeoutError.
    """

    def __init__(self, hub: TabHub, user: str, host: str = "", port: int = 0, timeout: float = DEFAULT_TIMEOUT, name: str | None = None) -> None:
        super().__init__(host, port, timeout=timeout, name=name)  # GameSession hands every client a host and a port; a tab has none
        self._hub = hub
        self._user = user
        self._tab: _Tab | None = None
        self._channel: _Channel | None = None
        self._number = 0

    def connect(self) -> None:
        self._tab, self._number, self._channel = self._hub.open_channel(self._user)
        if self.name is not None:
            self._say_hello()

    def close(self) -> None:
        tab, self._tab = self._tab, None
        if tab is not None:
            tab.drop(self._number)

    def send_text(self, text: str) -> None:
        if self._tab is None:
            raise ConnectionClosed()
        limit = self._hub.limits.request_bytes
        if _too_big(text, limit):
            raise ControlError("request_too_large", f"a request is at most {limit} bytes")
        self._tab.request(self._number, text)

    def receive_text(self, timeout: float | None = None) -> str:
        tab, channel = self._tab, self._channel
        if tab is None or channel is None:
            raise ConnectionClosed()
        try:
            answer = channel.answers.get(timeout=self.timeout if timeout is None else timeout)
        except queue.Empty as error:
            raise TimeoutError("the tab did not answer in time") from error
        if answer is None:
            channel.answers.put(None)  # every later wait ends too
            raise ConnectionClosed(tab.ending.code, tab.ending.reason)
        return answer

    def receive_message(self, timeout: float | None = None) -> dict[str, Any]:
        """The answer to the request under way. Anything else from the page ends this connection."""
        try:
            text = self.receive_text(timeout)
            message = json.loads(text)
            if "\\ud" in text or "\\uD" in text:  # an escaped lone surrogate reads, but no response can carry it
                json.dumps(message, ensure_ascii=False).encode("utf-8")
        except (ValueError, RecursionError):
            message = None
        asked = self._next_id - 1
        if isinstance(message, dict) and message.get("ok") is False and "id" in message and message["id"] is None:
            message["id"] = asked  # a page that could not read the request has no id to answer with: the error is this call's
        if not _is_answer(message, asked):
            self.close()
            raise ConnectionClosed(CLOSE_PROTOCOL_ERROR, "a malformed answer of the tab")
        return message
