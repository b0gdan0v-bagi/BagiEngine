"""The tab link's half of agentremote_fuzz.py: mutated upgrades and page messages into `/link`, in process, while a tool call of the page's user waits
(tools/agentremote/CLAUDE.md, "Fuzzing"). No socket and no WebSocket library: the page is the ASGI receive / send of the upgrade.

A seed of corpus/link/ is the upgrade as `GET /link` and header lines, an empty line, then one message of the page a line. The header `x-call` names the
tool its user calls meanwhile. A line with `@CHANNEL@` or `"@ID@"` answers the gateway's next request; a line that answers none goes right after the one
before it. `@SESSION@` is the user's session cookie, `@OTHER@` the channel a second user's call waits on.
"""

import asyncio
import concurrent.futures
import contextlib
import json
import logging
import os
import random
import sys
from collections import deque
from pathlib import Path

from agentchat_tools import REMOTE_TOOLS
from agentremote_fuzz import (
    CORPUS_DIR, EXIT_FINDING, MAX_INPUT_BYTES, REGRESSION_PREFIX, REQUEST_LIMIT_S, SHOWN_BYTES, TOKEN_PLACEHOLDER, UNLIMITED, Finding, LogWatch,
    drive, mutate_bytes, read_request, replace_member, report,
)  # fmt: skip
from agentremote_link import TabLimits
from agentremote_tokens import TokenStore
from bagi_control_client import ConnectionClosed, ControlError
from bagi_session import GameSession, SessionError

LINK_CORPUS_DIR = CORPUS_DIR / "link"
FINDING_PREFIX = "agentremote-fuzz-link-"
REFUSED_SUFFIX = ".refused"  # a seed that must not link; every other one but a finding's must
GOOD_SEED = "good"
ORIGIN = b"https://editor.example"  # the one origin the fuzzed gateway admits
ALICE, BOB = "alice", "bob"
ALICE_SESSION = b"session-of-alice-4f1d9c"
BOB_SESSION = b"session-of-bob-7a20e5"  # in no seed, so no mutation links as the second user
SESSION_PLACEHOLDER = b"@SESSION@"
CHANNEL_PLACEHOLDER = b"@CHANNEL@"
OTHER_PLACEHOLDER = b"@OTHER@"
ID_PLACEHOLDER = b'"@ID@"'  # a JSON string, so a line with it can be changed as JSON
CALL_HEADER = b"x-call"
CALL_ARGUMENTS = {"scene_add_node": {"name": "A"}}
HANDSHAKE_METHODS = ("client_hello", "list_games", "status")
BOB_TOOL = "history"
BOB_ANSWER = "the second user's own tab"
# Small, so that mutations reach the refusals of a long message and of a flood
LIMITS = TabLimits(page_message_bytes=4096, unasked_per_minute=4)
ITERATION_SHARE = 5  # a link input makes several round trips, so it gets this share of the run's iterations
HEAD_SHARE = 0.2
PIECES = (
    b"@CHANNEL@ ", b"0 ", b"@OTHER@ ", b'"@ID@"', b'{"id":"@ID@","ok":true,"result":', b'"ok":false', b'"event":"x",', b'"games":', b'"active":',
    b'{"bagiControlLink":1}', b"\\ud800", b"[" * 900 + b"]" * 900,
)  # fmt: skip


def _headers_of(scope: dict, name: bytes) -> list[bytes]:
    return [value for other, value in scope["headers"] if other == name]


def _session(scope: dict) -> str | None:
    cookies = _headers_of(scope, b"cookie")
    for user, secret in ((ALICE, ALICE_SESSION), (BOB, BOB_SESSION)):
        if cookies == [b"session=" + secret]:
            return user
    return None


def _post(token: str, tool: str) -> tuple[dict, bytes]:
    body = {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": tool, "arguments": CALL_ARGUMENTS.get(tool, {})}}
    head = f"POST /mcp\nhost: localhost\nauthorization: Bearer {token}\ncontent-type: application/json\naccept: application/json, text/event-stream"
    return read_request(head.encode("ascii"))[0], json.dumps(body).encode("utf-8")


class Socket:
    """One upgrade through the app: what the page sends, and what the gateway sends it."""

    def __init__(self, app, scope: dict) -> None:
        self.incoming: asyncio.Queue[dict] = asyncio.Queue()
        self.outgoing: asyncio.Queue[dict | None] = asyncio.Queue()  # None: something else happened, look again
        self.incoming.put_nowait({"type": "websocket.connect"})
        self.served = asyncio.create_task(app(scope, self.incoming.get, self.outgoing.put))
        self.served.add_done_callback(self.wake)

    def wake(self, _=None) -> None:
        self.outgoing.put_nowait(None)

    def send(self, line: bytes) -> None:
        try:
            message = {"type": "websocket.receive", "text": line.decode("utf-8")}
        except UnicodeDecodeError:
            message = {"type": "websocket.receive", "bytes": line}
        self.incoming.put_nowait(message)

    def leave(self) -> None:
        self.incoming.put_nowait({"type": "websocket.disconnect", "code": 1001})


def _request_of(message: dict | None) -> tuple[bytes, dict] | None:
    """The channel and the request of a message of the gateway; None for anything else, the notice of a channel that ended included."""
    if message is None or message["type"] != "websocket.send":
        return None
    channel, space, text = message["text"].partition(" ")
    return (channel.encode("ascii"), json.loads(text)) if space else None


class SecondUser:
    """Another user with a linked tab and a call of its own waiting in it while the first user's page talks."""

    def __init__(self, app, token: str) -> None:
        self.app = app
        self.token = token
        self.socket: Socket | None = None

    async def link(self) -> None:
        head = b"GET /link\nhost: localhost\norigin: " + ORIGIN + b"\ncookie: session=" + BOB_SESSION
        self.socket = Socket(self.app, {**read_request(head)[0], "type": "websocket"})
        self.socket.send(b'{"bagiControlLink":1}')
        while not self.app.tabs.is_linked(BOB):
            await asyncio.sleep(0)

    async def ask(self) -> tuple[asyncio.Task, bytes, int]:
        """Starts a call and takes its request at the tab: (the call, the channel, the request's id)."""
        call = asyncio.create_task(drive(self.app, *_post(self.token, BOB_TOOL)))
        call.add_done_callback(self.socket.wake)
        while True:
            if call.done():
                raise Finding(f"the call of the second user ended before its tab got it: {call.result()[1][:SHOWN_BYTES]!r}")
            asked = _request_of(await self.socket.outgoing.get())
            if asked is None:
                continue
            channel, request = asked
            if request["method"] not in HANDSHAKE_METHODS:
                return call, channel, request["id"]
            result = {"active": "Fake", "games": [{"name": "Fake"}]} if request["method"] == "list_games" else {}
            self.socket.send(channel + b" " + json.dumps({"id": request["id"], "ok": True, "result": result}).encode("utf-8"))

    async def answer(self, call: asyncio.Task, channel: bytes, request_id: int) -> None:
        while not self.socket.outgoing.empty():
            if _request_of(self.socket.outgoing.get_nowait()) is not None:
                raise Finding("the second user's tab got a request that is not of its own call")
        answer = {"id": request_id, "ok": True, "result": {"of": BOB_ANSWER}}
        self.socket.send(channel + b" " + json.dumps(answer).encode("utf-8"))
        status, body = await call
        if status != 200 or BOB_ANSWER.encode() not in body:
            raise Finding(f"the second user's call did not get its own tab's answer: {status}, {body[:SHOWN_BYTES]!r}")


async def play(app, alice_token: str, bob: SecondUser, data: bytes) -> tuple[bool, int | None, bytes]:
    """One input: the upgrade and the page's messages, with a call of its user once it has linked. Answers (whether it linked, the status and the
    body of the call)."""
    head, _, rest = data.partition(b"\n\n")
    scope = {**read_request(head.replace(SESSION_PLACEHOLDER, ALICE_SESSION))[0], "type": "websocket"}
    named = _headers_of(scope, CALL_HEADER)
    tool = named[0].decode("latin-1") if named else ""
    tool = tool if tool in REMOTE_TOOLS and tool != BOB_TOOL else "scene_tree"
    script = deque(rest.removesuffix(b"\n").split(b"\n") if rest else ())

    bob_call, other, bob_id = await bob.ask()
    socket = Socket(app, scope)
    channel, request_id = b"1", 0

    def next_line() -> bytes:
        line = script.popleft().replace(OTHER_PLACEHOLDER, other)
        return line.replace(CHANNEL_PLACEHOLDER, channel).replace(ID_PLACEHOLDER, str(request_id).encode("ascii"))

    message = await socket.outgoing.get()
    if message is not None and message["type"] == "websocket.accept":
        if script:
            socket.send(next_line())
            while not app.tabs.is_linked(ALICE) and socket.outgoing.empty() and not socket.served.done():
                await asyncio.sleep(0)
        else:
            socket.leave()
    linked = app.tabs.is_linked(ALICE)
    if linked and (_headers_of(scope, b"origin") != [ORIGIN] or _session(scope) != ALICE):
        raise Finding("a page linked without the session and the allowed Origin")

    call = asyncio.create_task(drive(app, *_post(alice_token, tool)))
    call.add_done_callback(socket.wake)
    while not call.done():
        asked = _request_of(await socket.outgoing.get())
        if asked is None:
            continue
        channel, request_id = asked[0], asked[1]["id"]
        answered = False
        while script and not answered:
            line = next_line()
            socket.send(line)
            answered = line.startswith(channel + b" ")
        if not answered:  # the page has nothing more to say to this request: it leaves, and the call has to end
            socket.leave()
    status, body = call.result()

    while script:  # what comes late: pushes, second answers, answers of channels that are gone
        socket.send(next_line())
    socket.leave()
    await socket.served
    if app.tabs.is_linked(ALICE):
        raise Finding("the tab stayed linked after its page left")
    await bob.answer(bob_call, other, bob_id)
    # The call finds the connection the page left behind, so the next input starts from none
    status_after, _ = await drive(app, *_post(alice_token, "scene_tree"))
    if status != 200 or status_after != 200:
        raise Finding(f"a call of the page's user got status {status}, the next one {status_after}")
    return linked, status, body


@contextlib.contextmanager
def watched_client(failures: list[str]):
    """A tab's client raises its own errors only: anything else from a connect or a call is noted, though the SDK would turn it into a tool error."""
    originals = {name: getattr(GameSession, name) for name in ("connect", "call")}

    def watched(original):
        def run(self, *args, **kwargs):
            try:
                return original(self, *args, **kwargs)
            except (SessionError, ControlError, ConnectionClosed, OSError):
                raise
            except Exception as error:
                failures.append(f"{type(error).__name__}: {error}")
                raise

        return run

    for name, original in originals.items():
        setattr(GameSession, name, watched(original))
    try:
        yield
    finally:
        for name, original in originals.items():
            setattr(GameSession, name, original)


def mutate_message(rng: random.Random, line: bytes, tools: list) -> bytes:
    """One member of the message's JSON replaced or removed; the line as it is when it is no `<channel> <JSON>`."""
    prefix, space, text = line.partition(b" ")
    if not space:
        prefix, text = b"", line
    try:
        message = json.loads(text)
        if not replace_member(rng, message, tools):
            return line
        return prefix + space + json.dumps(message).encode("utf-8")
    except (ValueError, RecursionError):
        return line


def mutate(rng: random.Random, seeds: list[bytes], tools: list) -> bytes:
    """One mutated link session. Mostly the upgrade of the seed is kept, or few inputs would get past the gate."""
    head, _, body = rng.choice(seeds).partition(b"\n\n")
    if rng.random() < HEAD_SHARE:
        head = mutate_bytes(rng, head, [seed.partition(b"\n\n")[0] for seed in seeds])
    lines = body.removesuffix(b"\n").split(b"\n")
    for _ in range(rng.randint(1, 3)):
        kind = rng.randrange(7)
        at = rng.randrange(len(lines))
        if kind == 0:
            lines[at] = mutate_message(rng, lines[at], tools)
        elif kind == 1:
            lines[at] = mutate_bytes(rng, lines[at], lines)
        elif kind == 2:
            cut = rng.randrange(len(lines[at]) + 1)
            lines[at] = lines[at][:cut] + rng.choice(PIECES) + lines[at][cut + rng.choice((0, 1, 4)) :]
        elif kind == 3:
            lines[at:at] = [lines[at]] * rng.choice((1, 8))
        elif kind == 4 and len(lines) > 1:
            del lines[at]
        elif kind == 5:
            lines.insert(at, rng.choice(rng.choice(seeds).partition(b"\n\n")[2].split(b"\n")))
        else:
            other = rng.randrange(len(lines))
            lines[at], lines[other] = lines[other], lines[at]
    return (head + b"\n\n" + b"\n".join(lines))[:MAX_INPUT_BYTES]


def is_link_input(path: str) -> bool:
    file = Path(path)
    return file.parent.name == LINK_CORPUS_DIR.name or file.name.startswith(FINDING_PREFIX)


class Target:
    def __init__(self, portal, app, token: str, bob: SecondUser, log: LogWatch, failures: list[str]) -> None:
        self.portal = portal
        self.app = app
        self.token = token
        self.bob = bob
        self.log = log
        self.failures = failures

    def run(self, data: bytes) -> tuple[bool, int | None, bytes]:
        """Plays one input; raises Finding when an invariant does not hold."""
        data = data.replace(TOKEN_PLACEHOLDER, self.token.encode("ascii"))
        try:
            outcome = self.portal.start_task_soon(play, self.app, self.token, self.bob, data).result(REQUEST_LIMIT_S)
        except Finding:
            raise
        except concurrent.futures.TimeoutError as error:
            raise Finding(f"a call or a link did not end in {REQUEST_LIMIT_S:.0f} s") from error
        except Exception as error:
            raise Finding(f"an exception left the app: {type(error).__name__}: {error}") from error
        if self.failures:
            raise Finding(f"the client of a tab raised {self.failures[0]}")
        if self.log.leaks:
            raise Finding(f"a log line of {self.log.leaks[0]} holds a token or a session")
        return outcome


def check_seed(target: Target, name: str, data: bytes) -> None:
    linked, _, body = target.run(data)
    if not name.startswith(REGRESSION_PREFIX) and linked == name.endswith(REFUSED_SUFFIX):
        raise Finding(f"the seed {name} {'linked' if linked else 'did not link'}")
    if name == GOOD_SEED and (not linked or json.loads(body)["result"].get("isError")):
        raise Finding(f"a good link is no longer served: {body[:SHOWN_BYTES]!r}")


def fuzz_link(portal, scratch: Path, iterations: int, seed: int, files: list[str]) -> str:
    """Replays corpus/link/ and then mutations of it, or only `files`. Answers the line of a pass; a finding ends the process."""
    import agentremote_app

    store = TokenStore(scratch / "link-tokens.json")
    (alice_token, _), (bob_token, _) = store.issue(ALICE), store.issue(BOB)
    app = agentremote_app.create_app(
        store.verify, session=_session, allowed_origins=[ORIGIN.decode("ascii")], requests_per_minute=UNLIMITED, tab_limits=LIMITS
    )
    log = LogWatch(alice_token, bob_token, ALICE_SESSION.decode("ascii"), BOB_SESSION.decode("ascii"))
    logging.getLogger().handlers = [log]
    seeds = {path.name: path.read_bytes() for path in sorted(LINK_CORPUS_DIR.iterdir())}
    failures: list[str] = []
    linked = 0
    data = b""
    with watched_client(failures), portal.wrap_async_context_manager(app.run()):
        bob = SecondUser(app, bob_token)
        target = Target(portal, app, alice_token, bob, log, failures)
        try:
            portal.start_task_soon(bob.link).result(REQUEST_LIMIT_S)
            if files:
                for path in files:
                    data = Path(path).read_bytes()
                    print(f"{path}: linked {target.run(data)[0]}")
                return ""
            for name, data in seeds.items():
                check_seed(target, name, data)
            rng = random.Random(seed)
            tools = sorted(portal.call(app.server.list_tools), key=lambda tool: tool.name)
            mutated = [data for name, data in seeds.items() if not name.endswith(REFUSED_SUFFIX)]
            for _ in range(iterations // ITERATION_SHARE):
                data = mutate(rng, mutated, tools)
                linked += target.run(data)[0]
            data = seeds[GOOD_SEED]
            check_seed(target, GOOD_SEED, data)
        except Finding as finding:
            report(finding, data, FINDING_PREFIX)
            sys.stdout.flush()
            os._exit(EXIT_FINDING)  # a call that hangs would hold the portal's exit for ever
    return f"{len(seeds)} link seeds, {iterations // ITERATION_SHARE} mutated links ({linked} linked)"
