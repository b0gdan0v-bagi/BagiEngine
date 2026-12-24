"""The gateway: the remote profile of the agent's tools over MCP Streamable HTTP, behind a bearer token (tools/agentremote/CLAUDE.md).

    app = create_app(TokenStore(path).verify)                # an ASGI app that serves MCP_PATH
    app = create_app(verify, session=user_of_scope)          # and LINK_PATH, where the editor page of a signed-in user links

Every request is checked before its body is read, and a token's calls go to that token's editor only. No model and no model key is part of it.
"""

import contextlib
import functools
import inspect
import json
import logging
import sys
import threading
import time
from collections import Counter
from contextvars import ContextVar
from dataclasses import dataclass
from pathlib import Path
from typing import Any, AsyncIterator, Awaitable, Callable, Iterable

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "control"))

import bagi_mcp_profiles  # noqa: E402
import anyio.to_thread  # noqa: E402
from bagi_mcp_tools import REMOTE_TOOLS  # noqa: E402
from agentremote_link import CLOSE_POLICY_VIOLATION, RateWindow, TabClient, TabHub, TabLimits  # noqa: E402
from agentremote_tokens import StoreError, TokenRecord, Verifier, check_editor  # noqa: E402
from mcp.server.transport_security import TransportSecuritySettings  # noqa: E402
from mcp.shared.exceptions import MCPError  # noqa: E402
from mcp_types import INVALID_REQUEST  # noqa: E402

MOUNT_PATH = "/agent"  # where a host mounts the app: the editor page dials MOUNT_PATH + LINK_PATH (ControlLinkQuery.cpp)
MCP_PATH = "/mcp"
LINK_PATH = "/link"  # the WebSocket of an editor page
REASON_SIGN_IN = "sign_in"
LOOPBACK_HOSTS = ("127.0.0.1", "localhost", "[::1]")
MAX_BODY_BYTES = 1024 * 1024  # the control API's limit of a request
REQUESTS_PER_MINUTE = 240  # of one token
CALLS_PER_TOKEN = 4
# A tool holds a worker thread while it runs, and anyio has 40: below that, hung editors never leave another token's call without a thread
CALLS_IN_ALL = 32
FAILED_AUTHS_PER_MINUTE = 30
BUSY_RETRY_S = 1
# Connected links of one editor. Below the clients the control bridge takes, so links of tokens that were revoked never keep a new one out
LINKS_PER_EDITOR = 2

# What the MCP app gets of a request, with every `mcp-` header of the protocol: no credential, cookie or key reaches it or a tool
FORWARDED_HEADERS = (b"content-type", b"accept")

LOG = logging.getLogger("agentremote")

# The host's second hook, plain or async: the ASGI scope of an upgrade to the id of the signed-in user, or None
Session = Callable[[dict], str | None | Awaitable[str | None]]


@dataclass(frozen=True)
class _Request:
    """What the tool call of one HTTP request needs. It has a link only when a place among the running calls was taken for it."""

    token_id: str
    link: bagi_mcp_profiles.EditorLink | None


_REQUEST: ContextVar[_Request] = ContextVar("agentremote_request")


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

    def is_running(self, token_id: str) -> bool:
        with self._lock:
            return self._running[token_id] > 0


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
        if request.link is None:  # the gateway and the SDK read the body differently: refused, not run uncounted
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


async def _awaited(value: Any) -> Any:
    """What a hook of the host answered; a hook that does I/O is async, so it does not stop the loop."""
    return await value if inspect.isawaitable(value) else value


def _route(scope: dict) -> str:
    """The path below the prefix a host mounted the app at."""
    path, root = scope["path"], scope.get("root_path", "")
    return path[len(root) :] if root and path.startswith(root + "/") else path


def _editor(key: tuple[str, str, str | None, int | None]) -> tuple:
    """The editor of a link's key: a control endpoint, or the tab of a user."""
    _, user, host, port = key
    return (user,) if host is None else (host, port)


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
        session: Session | None = None,
        allowed_hosts: Iterable[str] = LOOPBACK_HOSTS,
        allowed_origins: Iterable[str] = (),
        max_body_bytes: int = MAX_BODY_BYTES,
        requests_per_minute: int = REQUESTS_PER_MINUTE,
        calls_per_token: int = CALLS_PER_TOKEN,
        calls_in_all: int = CALLS_IN_ALL,
        failed_auths_per_minute: int = FAILED_AUTHS_PER_MINUTE,
        links_per_editor: int = LINKS_PER_EDITOR,
        tab_limits: TabLimits = TabLimits(),
        clock: Callable[[], float] = time.monotonic,
    ) -> None:
        if min(max_body_bytes, requests_per_minute, calls_per_token, calls_in_all, failed_auths_per_minute, links_per_editor) < 1:
            raise ValueError("every limit has to be 1 or more")
        self._verify = verify
        self._session = session
        self._links_per_editor = links_per_editor
        self.tabs = TabHub(tab_limits, clock)
        self._allowed_hosts = frozenset(host.lower() for host in allowed_hosts)
        self._allowed_origins = frozenset(allowed_origins)
        self._max_body_bytes = max_body_bytes
        self._requests_per_minute = requests_per_minute
        self._clock = clock
        self._requests: dict[str, RateWindow] = {}
        self._failures = RateWindow(failed_auths_per_minute, clock)
        self._slots = _Slots(calls_per_token, calls_in_all)
        # By token, user, host and port; the order is that of use, the most recent last
        self._links: dict[tuple[str, str, str | None, int | None], bagi_mcp_profiles.EditorLink] = {}

        self.server = bagi_mcp_profiles.build_server(bagi_mcp_profiles.REMOTE, lambda: _REQUEST.get().link)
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
                try:
                    yield
                finally:
                    self.tabs.close()  # first: a call that waits for a tab ends, and the close of its link waits for the call
        finally:
            with anyio.CancelScope(shield=True):
                for link in list(self._links.values()):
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
        elif scope["type"] == "websocket":
            await self._serve_link(scope, receive, send)

    def _allows_host(self, headers: Iterable[tuple[bytes, bytes]]) -> bool:
        hosts = _values(headers, b"host")
        return len(hosts) == 1 and _host_name(hosts[0]) in self._allowed_hosts

    async def _serve_link(self, scope: dict, receive: Callable[..., Any], send: Callable[..., Any]) -> None:
        """The upgrade of an editor page's WebSocket. A close before the accept is an HTTP refusal, and the page tries again; the query is never read."""
        if (await receive())["type"] != "websocket.connect":
            return
        headers = scope["headers"]
        origins = _values(headers, b"origin")
        # The Origin is required: the browser sends the session with an upgrade a foreign page asks for too
        if _route(scope) != LINK_PATH or not self._allows_host(headers) or len(origins) != 1 or origins[0] not in self._allowed_origins:
            return await send({"type": "websocket.close"})
        user = await _awaited(self._session(scope)) if self._session is not None else None
        if user and not self.tabs.has_room(user):
            return await send({"type": "websocket.close"})
        await send({"type": "websocket.accept"})
        if not user:  # accepted first: the page reads the reason and stops, where after a refused upgrade it would retry
            return await send({"type": "websocket.close", "code": CLOSE_POLICY_VIOLATION, "reason": REASON_SIGN_IN})
        await self.tabs.serve(user, receive, send)

    async def _serve(self, scope: dict, receive: Callable[..., Any], send: Callable[..., Any]) -> None:
        headers = scope["headers"]
        if not self._allows_host(headers):
            return await _answer(send, 421)
        origins = _values(headers, b"origin")
        if origins and (len(origins) != 1 or origins[0] not in self._allowed_origins):
            return await _answer(send, 403)

        token = _bearer(_values(headers, b"authorization"))
        record = await _awaited(self._verify(token)) if token is not None else None
        if record is None:
            # A live token is never refused by this limit: one broken client must not lock the others out
            wait = self._failures.take()
            if wait is not None:
                return await _answer(send, 429, _retry_after(wait))
            return await _answer(send, 401, (b"www-authenticate", b"Bearer"))
        try:
            # A host's own `verify` may answer anything, and the gateway must not become a way into the network behind it
            check_editor(record.host, record.port)
        except StoreError as error:
            LOG.warning("token %s is refused: %s", record.id, error)
            return await _answer(send, 403)
        window = self._requests.setdefault(record.id, RateWindow(self._requests_per_minute, self._clock))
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
        try:
            link = await self._link_of(record) if has_slot else None
            await self._run_mcp(_Request(record.id, link), scope, body, receive, send)
        finally:
            if has_slot:
                self._slots.free(record.id)

    async def _link_of(self, record: TokenRecord) -> bagi_mcp_profiles.EditorLink:
        """The token's link, now the most recently used of its editor. Over the cap the least recently used of a token with no call running is closed;
        such a token gets a new one at its next call."""
        key = (record.id, record.user, record.host, record.port)
        link = self._links.pop(key, None)
        if link is None and record.host is None:
            tab_client = functools.partial(TabClient, self.tabs, record.user)
            link = bagi_mcp_profiles.EditorLink("", 0, profile=bagi_mcp_profiles.REMOTE, client_factory=tab_client)
        elif link is None:
            link = bagi_mcp_profiles.EditorLink(record.host, record.port, profile=bagi_mcp_profiles.REMOTE)
        self._links[key] = link

        of_editor = [other for other in self._links if _editor(other) == _editor(key)]
        idle = [other for other in of_editor if not self._slots.is_running(other[0])]
        stale = [self._links.pop(other) for other in idle[: max(0, len(of_editor) - self._links_per_editor)]]
        with anyio.CancelScope(shield=True):
            for old in stale:
                await anyio.to_thread.run_sync(old.close)
        return link

    async def _run_mcp(self, request: _Request, scope: dict, body: bytes, receive: Callable[..., Any], send: Callable[..., Any]) -> None:
        unread = [{"type": "http.request", "body": body, "more_body": False}]

        async def replay() -> dict:
            return unread.pop() if unread else await receive()

        # Lower-cased ASCII names alone: the MCP app looks a name up in lower case and raises for one it cannot find that way
        named = ((name.lower(), value) for name, value in scope["headers"] if name.isascii())
        headers = [(name, value) for name, value in named if name in FORWARDED_HEADERS or name.startswith(b"mcp-")]
        context = _REQUEST.set(request)
        try:
            await self._app({**scope, "headers": headers}, replay, send)
        finally:
            _REQUEST.reset(context)


def create_app(verify: Verifier, **settings: Any) -> Gateway:
    """The gateway over a verifier; `settings` are the keyword arguments of Gateway: the session hook, the allowed hosts and origins and the limits."""
    return Gateway(verify, **settings)
