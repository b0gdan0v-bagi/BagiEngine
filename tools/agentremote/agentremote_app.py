"""The gateway: the remote profile of the agent's tools over MCP Streamable HTTP, behind a bearer token (tools/agentremote/CLAUDE.md).

    app = create_app(TokenStore(path).verify)        # an ASGI app that serves MCP_PATH

Every request is checked before its body is read, and a token's calls go to that token's editor only. No model and no model key is part of it.
"""

import contextlib
import json
import logging
import math
import sys
import threading
import time
from collections import Counter, deque
from contextvars import ContextVar
from dataclasses import dataclass
from pathlib import Path
from typing import Any, AsyncIterator, Callable, Iterable

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "agentchat"))

import agentchat_mcp  # noqa: E402
import anyio.to_thread  # noqa: E402
from agentchat_tools import REMOTE_TOOLS  # noqa: E402
from agentremote_tokens import TokenRecord, Verifier  # noqa: E402
from mcp.server.transport_security import TransportSecuritySettings  # noqa: E402
from mcp.shared.exceptions import MCPError  # noqa: E402
from mcp_types import INVALID_REQUEST  # noqa: E402

MCP_PATH = "/mcp"
LOOPBACK_HOSTS = ("127.0.0.1", "localhost", "[::1]")
MAX_BODY_BYTES = 1024 * 1024  # the control API's limit of a request
REQUESTS_PER_MINUTE = 240  # of one token
CALLS_PER_TOKEN = 4
# A tool holds a worker thread while it runs, and anyio has 40: below that, hung editors never leave another token's call without a thread
CALLS_IN_ALL = 32
FAILED_AUTHS_PER_MINUTE = 30
WINDOW_S = 60.0
BUSY_RETRY_S = 1

# What the MCP app gets of a request, with every `mcp-` header of the protocol: no credential, cookie or key reaches it or a tool
FORWARDED_HEADERS = (b"content-type", b"accept")

LOG = logging.getLogger("agentremote")


@dataclass(frozen=True)
class _Request:
    """What the tool call of one HTTP request needs; `has_slot` says a place among the running calls was taken for it."""

    token_id: str
    link: agentchat_mcp.EditorLink
    has_slot: bool


_REQUEST: ContextVar[_Request] = ContextVar("agentremote_request")


class _Window:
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


class _Slots:
    """The tool calls that run now, of each token and in all."""

    def __init__(self, per_token: int, in_all: int) -> None:
        self._per_token = per_token
        self._in_all = in_all
        self._running: Counter[str] = Counter()
        self._lock = threading.Lock()

    def take(self, token_id: str) -> bool:
        with self._lock:
            if self._running[token_id] >= self._per_token or sum(self._running.values()) >= self._in_all:
                return False
            self._running[token_id] += 1
            return True

    def free(self, token_id: str) -> None:
        with self._lock:
            self._running[token_id] -= 1


class _Scrub(logging.Filter):
    """The SDK's own lines quote what a client sent (a refusal's text, a traceback): while a request of the gateway is served, only the logger, the level
    and the type of an exception are left of them."""

    def filter(self, record: logging.LogRecord) -> bool:
        if _REQUEST.get(None) is not None:
            kind = record.exc_info[0].__name__ if record.exc_info and record.exc_info[0] else "no exception"
            record.msg, record.args = "a line of the MCP SDK, its text left out (%s)", (kind,)
            record.exc_info = record.exc_text = record.stack_info = None
        return True


_SCRUB = _Scrub()


def _scrub_sdk_logs() -> None:
    """A filter of a logger does not see the lines of its children, so each logger that exists gets it."""
    for name in list(logging.Logger.manager.loggerDict):
        if name == "mcp" or name.startswith(("mcp.", "sse_starlette")):
            logging.getLogger(name).addFilter(_SCRUB)


async def _log_tool_call(context: Any, call_next: Callable[[Any], Any]) -> Any:
    """Around every message of the MCP server: a tool runs only for a request that took a slot, and each call is a line of the log."""
    if context.method != "tools/call" or context.request_id is None:
        return await call_next(context)
    request = _REQUEST.get()
    name = (context.params or {}).get("name")
    tool = name if name in REMOTE_TOOLS else "(unknown)"
    outcome = "failed"
    try:
        if not request.has_slot:  # the gateway and the SDK read the body differently: refused, not run uncounted
            outcome = "refused"
            raise MCPError(code=INVALID_REQUEST, message="send one tool call as a request of its own")
        result = await call_next(context)
        is_error = result.get("isError") if isinstance(result, dict) else getattr(result, "is_error", False)
        outcome = "error" if is_error else "ok"
        return result
    finally:
        LOG.info("token %s tool %s: %s", request.token_id, tool, outcome)


def _values(headers: Iterable[tuple[bytes, bytes]], wanted: bytes) -> list[str]:
    return [value.decode("latin-1") for name, value in headers if name.lower() == wanted]


def _host_name(host: str) -> str | None:
    """The name of a `Host` header without its port; None when it is not `name` or `name:port`."""
    if host.startswith("["):
        name, bracket, rest = host.partition("]")
        name += bracket
    else:
        name, colon, port = host.partition(":")
        rest = colon + port
    if rest and not (rest[0] == ":" and rest[1:].isdigit()):
        return None
    return name.lower()


def _bearer(values: list[str]) -> str | None:
    if len(values) != 1:
        return None
    scheme, _, token = values[0].partition(" ")
    return token.strip() or None if scheme.lower() == "bearer" else None


def _calls_a_tool(body: bytes) -> bool:
    try:
        message = json.loads(body)
    except (ValueError, RecursionError):
        return False
    return isinstance(message, dict) and message.get("method") == "tools/call"


async def _answer(send: Callable[..., Any], status: int, *headers: tuple[bytes, bytes]) -> None:
    """A refusal: a status and no detail."""
    await send({"type": "http.response.start", "status": status, "headers": [(b"content-length", b"0"), *headers]})
    await send({"type": "http.response.body", "body": b""})


def _retry_after(seconds: int) -> tuple[bytes, bytes]:
    return b"retry-after", str(seconds).encode("ascii")


class Gateway:
    """The ASGI app. A server that sends the lifespan events starts it; a host that mounts it gets none, and enters `run()` for as long as it serves.
    `run()` works once in the life of an app."""

    def __init__(
        self,
        verify: Verifier,
        *,
        allowed_hosts: Iterable[str] = LOOPBACK_HOSTS,
        allowed_origins: Iterable[str] = (),
        max_body_bytes: int = MAX_BODY_BYTES,
        requests_per_minute: int = REQUESTS_PER_MINUTE,
        calls_per_token: int = CALLS_PER_TOKEN,
        calls_in_all: int = CALLS_IN_ALL,
        failed_auths_per_minute: int = FAILED_AUTHS_PER_MINUTE,
        clock: Callable[[], float] = time.monotonic,
    ) -> None:
        if min(max_body_bytes, requests_per_minute, calls_per_token, calls_in_all, failed_auths_per_minute) < 1:
            raise ValueError("every limit has to be 1 or more")
        self._verify = verify
        self._allowed_hosts = frozenset(host.lower() for host in allowed_hosts)
        self._allowed_origins = frozenset(allowed_origins)
        self._max_body_bytes = max_body_bytes
        self._requests_per_minute = requests_per_minute
        self._clock = clock
        self._requests: dict[str, _Window] = {}
        self._failures = _Window(failed_auths_per_minute, clock)
        self._slots = _Slots(calls_per_token, calls_in_all)
        self._links: dict[tuple[str, str, int], agentchat_mcp.EditorLink] = {}

        self.server = agentchat_mcp.build_server(agentchat_mcp.REMOTE, lambda: _REQUEST.get().link)
        self.server.middleware.append(_log_tool_call)
        # Stateless: there is no session id to take over, or to outlive a revocation. The SDK's own Host and Origin check is off: ours runs before the
        # body is read, and the SDK's writes the header into the log
        self._app = self.server.streamable_http_app(
            streamable_http_path=MCP_PATH,
            stateless_http=True,
            json_response=True,
            max_request_body_size=max_body_bytes,
            transport_security=TransportSecuritySettings(enable_dns_rebinding_protection=False),
        )
        _scrub_sdk_logs()

    @contextlib.asynccontextmanager
    async def run(self) -> AsyncIterator[None]:
        try:
            async with self.server.session_manager.run():
                yield
        finally:
            with anyio.CancelScope(shield=True):
                for link in self._links.values():
                    await anyio.to_thread.run_sync(link.close)

    async def __call__(self, scope: dict, receive: Callable[..., Any], send: Callable[..., Any]) -> None:
        if scope["type"] == "lifespan":
            await receive()
            async with self.run():
                await send({"type": "lifespan.startup.complete"})
                await receive()
            await send({"type": "lifespan.shutdown.complete"})
        elif scope["type"] == "http":
            await self._serve(scope, receive, send)
        else:
            await send({"type": "websocket.close"})

    async def _serve(self, scope: dict, receive: Callable[..., Any], send: Callable[..., Any]) -> None:
        headers = scope["headers"]
        hosts = _values(headers, b"host")
        if len(hosts) != 1 or _host_name(hosts[0]) not in self._allowed_hosts:
            return await _answer(send, 421)
        origins = _values(headers, b"origin")
        if origins and (len(origins) != 1 or origins[0] not in self._allowed_origins):
            return await _answer(send, 403)

        token = _bearer(_values(headers, b"authorization"))
        record = self._verify(token) if token is not None else None
        if record is None:
            # A live token is never refused by this limit: one broken client must not lock the others out
            wait = self._failures.take()
            if wait is not None:
                return await _answer(send, 429, _retry_after(wait))
            return await _answer(send, 401, (b"www-authenticate", b"Bearer"))
        window = self._requests.setdefault(record.id, _Window(self._requests_per_minute, self._clock))
        wait = window.take()
        if wait is not None:
            return await _answer(send, 429, _retry_after(wait))
        if scope["method"] != "POST":  # without a session the server has nothing to stream
            return await _answer(send, 405, (b"allow", b"POST"))

        body = bytearray()
        more = True
        while more:
            message = await receive()
            if message["type"] != "http.request":
                return
            body.extend(message.get("body", b""))
            if len(body) > self._max_body_bytes:
                return await _answer(send, 413)
            more = message.get("more_body", False)
        await self._forward(record, scope, bytes(body), receive, send)

    async def _forward(self, record: TokenRecord, scope: dict, body: bytes, receive: Callable[..., Any], send: Callable[..., Any]) -> None:
        has_slot = _calls_a_tool(body)
        if has_slot and not self._slots.take(record.id):
            return await _answer(send, 429, _retry_after(BUSY_RETRY_S))
        key = (record.id, record.host, record.port)
        link = self._links.get(key)
        if link is None:
            link = self._links[key] = agentchat_mcp.EditorLink(record.host, record.port, profile=agentchat_mcp.REMOTE)

        unread = [{"type": "http.request", "body": body, "more_body": False}]

        async def replay() -> dict:
            return unread.pop() if unread else await receive()

        # Lower-cased ASCII names alone: the MCP app looks a name up in lower case and raises for one it cannot find that way
        named = ((name.lower(), value) for name, value in scope["headers"] if name.isascii())
        headers = [(name, value) for name, value in named if name in FORWARDED_HEADERS or name.startswith(b"mcp-")]
        request = _REQUEST.set(_Request(record.id, link, has_slot))
        try:
            await self._app({**scope, "headers": headers}, replay, send)
        finally:
            _REQUEST.reset(request)
            if has_slot:
                self._slots.free(record.id)


def create_app(verify: Verifier, **settings: Any) -> Gateway:
    """The gateway over a verifier; `settings` are the keyword arguments of Gateway: the allowed hosts and origins and the limits."""
    return Gateway(verify, **settings)
