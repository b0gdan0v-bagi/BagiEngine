#!/usr/bin/env python3
"""Fuzzes the remote gateway: mutated HTTP requests into its ASGI app, then mutated tab links (agentremote_fuzz_link.py), in process
(tools/agentremote/CLAUDE.md, "Fuzzing"). ctest `BagiAgentRemoteFuzz`.

    .venv/bin/python tools/agentremote/tests/agentremote_fuzz.py [FILE ...]

Replays corpus/, then BAGI_FUZZ_ITERATIONS mutations of it (a link input counts for several); with files, only those. Exit 0; 1 for a finding, whose input is
written to a file; 77 without `mcp`.
"""

import concurrent.futures
import importlib.util
import json
import logging
import os
import random
import sys
import tempfile
from collections import Counter
from pathlib import Path
from urllib.parse import unquote_to_bytes

TESTS_DIR = Path(__file__).resolve().parent
TOOLS_DIR = TESTS_DIR.parents[1]
for folder in (TESTS_DIR.parent, TOOLS_DIR / "control", TOOLS_DIR / "control" / "tests"):
    sys.path.insert(0, str(folder))

EXIT_PASSED = 0
EXIT_FINDING = 1
EXIT_SKIPPED = 77

CORPUS_DIR = TESTS_DIR / "corpus"
REGRESSION_PREFIX = "fix-"  # a finding of an earlier run; every other seed is a client's request, with the token or without
NO_TOKEN_SUFFIX = ".no-token"
TOKEN_PLACEHOLDER = b"@TOKEN@"
GOOD_SEED = "tool-call"
SEED = 0x6261676972656D
DEFAULT_ITERATIONS = 10000
MAX_INPUT_BYTES = 16 * 1024
MAX_BODY_BYTES = 4 * 1024  # under the input's limit, so mutations reach the refusal of a large body
TOKEN_SEED_SHARE = 0.85
JSON_SHARE = 0.6
UNLIMITED = 10**9  # the per-minute limits would answer most mutations with 429
REQUEST_LIMIT_S = 20.0
SHOWN_BYTES = 600

PIECES = (
    b'"', b"{", b"}", b"[", b"]", b",", b":", b" ", b"\n", b"\r\n", b"\x00", b"\xff", b"null", b"true", b"-1", b"1e999", b"9" * 30, b"[" * 1500, b"\\ud800",
    b'"id"', b'"method"', b'"params"', b'"tools/call"', b'"notifications/cancelled"', b"@TOKEN@", b"Bearer ", b"?", b"/", b"DELETE", b"GET",
    b"\nauthorization: Bearer @TOKEN@", b"\nhost: localhost", b"\norigin: null", b"\nmcp-session-id: 1", b"\nmcp-method: tools/call",
    b"\nmcp-protocol-version: 2026-07-28", b"\ncontent-type: text/plain", b"\naccept: text/event-stream", b"\ncontent-length: -1",
)
# A value a parameter of this JSON type takes, so a mutated call gets past the check of its arguments
PLAUSIBLE = {"string": "A", "integer": 1, "number": 0.5, "boolean": True, "array": [], "object": {}}


class Finding(Exception):
    """An invariant of the gateway did not hold."""


def read_request(data: bytes) -> tuple[dict, bytes]:
    """`METHOD target`, header lines, an empty line and the body, as the scope a server would give the app and the body. Any bytes are a request."""
    head, _, body = data.partition(b"\n\n")
    first, *lines = head.split(b"\n")
    method, _, target = first.partition(b" ")
    path, _, query = target.partition(b"?")
    headers = []
    for line in lines:
        name, _, value = line.partition(b":")
        headers.append((name.strip().lower(), value.strip()))
    scope = {
        "type": "http", "asgi": {"version": "3.0"}, "http_version": "1.1", "method": method.decode("latin-1"), "scheme": "http",
        "path": unquote_to_bytes(path).decode("utf-8", "replace"), "raw_path": path, "query_string": query, "root_path": "", "headers": headers,
        "client": ("127.0.0.1", 50000), "server": ("127.0.0.1", 8767), "state": {},
    }  # fmt: skip
    return scope, body


async def drive(app, scope: dict, body: bytes) -> tuple[int | None, bytes]:
    """One request through the app; the status is None when no whole response was sent."""
    import anyio

    done = anyio.Event()
    unread = [{"type": "http.request", "body": body, "more_body": False}]
    statuses: list[int] = []
    answer = bytearray()

    async def receive() -> dict:
        if unread:
            return unread.pop()
        await done.wait()
        return {"type": "http.disconnect"}

    async def send(message: dict) -> None:
        if message["type"] == "http.response.start":
            statuses.append(message["status"])
        elif message["type"] == "http.response.body":
            answer.extend(message.get("body", b""))
            if not message.get("more_body", False):
                done.set()

    await app(scope, receive, send)
    return (statuses[0] if len(statuses) == 1 and done.is_set() else None), bytes(answer)


class LogWatch(logging.Handler):
    """Formats every line, so that one that cannot be formatted is seen, and notes those that hold one of the secrets."""

    def __init__(self, *secrets: str) -> None:
        super().__init__()
        self.secrets = secrets
        self.leaks: list[str] = []

    def emit(self, record: logging.LogRecord) -> None:
        line = self.format(record)
        if any(secret in line for secret in self.secrets):
            self.leaks.append(record.name)


class Target:
    def __init__(self, portal, app, editor, token: str, log: LogWatch) -> None:
        self.portal = portal
        self.app = app
        self.editor = editor
        self.token = token.encode("ascii")
        self.log = log

    def run(self, data: bytes) -> tuple[int, bytes]:
        """Sends the input as one request and answers the response; raises Finding when an invariant does not hold."""
        scope, body = read_request(data.replace(TOKEN_PLACEHOLDER, self.token))
        carried = any(name == b"authorization" and self.token in value for name, value in scope["headers"])
        before = len(self.editor.requests)
        try:
            status, answer = self.portal.start_task_soon(drive, self.app, scope, body).result(REQUEST_LIMIT_S)
        except concurrent.futures.TimeoutError as error:  # the builtin TimeoutError only from Python 3.11
            raise Finding(f"no answer in {REQUEST_LIMIT_S:.0f} s") from error
        except Exception as error:
            raise Finding(f"an exception left the app: {type(error).__name__}: {error}") from error
        if status is None:
            raise Finding("no whole response was sent")
        if status >= 500:
            raise Finding(f"status {status}")
        if not carried and len(self.editor.requests) != before:
            raise Finding("the editor was reached by a request without the token")
        if self.log.leaks:
            raise Finding(f"a log line of {self.log.leaks[0]} holds the token")
        return status, answer


def _value(rng: random.Random, schema: dict) -> object:
    kind = schema.get("type") or next((option.get("type") for option in schema.get("anyOf", [])), None)
    if kind in PLAUSIBLE and rng.random() < 0.8:
        return PLAUSIBLE[kind]
    return rng.choice((None, True, 0, -1, 2**63, 1e308, "", "A/B[2]", "x" * 2000, [], {}, [[[]]], {"a": {}}))


def _other_call(rng: random.Random, message: dict, tools: list) -> None:
    """A call of any served tool with arguments taken from its schema."""
    tool = rng.choice(tools)
    required = tool.input_schema.get("required", [])
    properties = tool.input_schema.get("properties", {})
    arguments = {name: _value(rng, schema) for name, schema in properties.items() if name in required or rng.random() < 0.2}
    params = message.get("params")
    meta = {"_meta": params["_meta"]} if isinstance(params, dict) and "_meta" in params else {}
    message["method"] = "tools/call"
    message["params"] = {"name": tool.name, "arguments": arguments, **meta}


def replace_member(rng: random.Random, message: object, tools: list) -> bool:
    """One member anywhere in the message replaced or removed; false when it has none."""
    places: list[tuple] = []
    pending = [message]
    while pending:
        value = pending.pop()
        members = value.items() if isinstance(value, dict) else enumerate(value) if isinstance(value, list) else ()
        for key, member in members:
            places.append((value, key))
            pending.append(member)
    if not places:
        return False
    container, key = rng.choice(places)
    if rng.random() < 0.2:
        del container[key]
    else:
        container[key] = _value(rng, {}) if rng.random() < 0.8 else rng.choice(("tools/call", rng.choice(tools).name))
    return True


def _with_routing_headers(head: bytes, message: object) -> bytes:
    """The 2026 protocol repeats the method and the tool's name in headers and refuses a body they do not match: they follow the message."""
    params = message.get("params") if isinstance(message, dict) else None
    repeated = {b"mcp-method": message.get("method") if isinstance(message, dict) else None, b"mcp-name": params.get("name") if isinstance(params, dict) else None}
    lines = head.split(b"\n")
    for index, line in enumerate(lines):
        name = line.partition(b":")[0]
        if isinstance(repeated.get(name), str):
            lines[index] = name + b": " + repeated[name].encode("utf-8", "replace")
    return b"\n".join(lines)


def mutate_json(rng: random.Random, data: bytes, tools: list) -> bytes:
    """A change that keeps the body JSON, to get past the parser: another tool with other arguments, or one member replaced or removed."""
    head, separator, body = data.partition(b"\n\n")
    try:
        message = json.loads(body)
        if isinstance(message, dict) and rng.random() < 0.6:
            _other_call(rng, message, tools)
        elif not replace_member(rng, message, tools):
            return data
        return _with_routing_headers(head, message) + separator + json.dumps(message).encode("utf-8")
    except (ValueError, RecursionError):
        return data


def mutate_bytes(rng: random.Random, data: bytes, seeds: list[bytes]) -> bytes:
    kind = rng.randrange(5)
    at = rng.randrange(len(data) + 1)
    end = min(len(data), at + 1 + rng.randrange(40))
    if kind == 0:
        return data[:at] + bytes([rng.randrange(256)]) + data[at + 1 :]
    if kind == 1:
        return data[:at] + rng.choice(PIECES) + data[at:]
    if kind == 2:
        return data[:at] + data[end:]
    if kind == 3:
        return data[:end] + data[at:end] * rng.choice((1, 2, 200)) + data[end:]
    other = rng.choice(seeds)
    return data[:at] + other[rng.randrange(len(other) + 1) :]


def mutate(rng: random.Random, seeds: list[bytes], tools: list) -> bytes:
    """One mutated request. Mostly of a seed with the token, and often with its JSON kept whole: a refused request tests little behind the gate."""
    with_token = [seed for seed in seeds if TOKEN_PLACEHOLDER in seed]
    data = rng.choice(with_token if rng.random() < TOKEN_SEED_SHARE else seeds)
    if rng.random() < JSON_SHARE:
        data = mutate_json(rng, data, tools)
        if rng.random() < 0.5:
            return data[:MAX_INPUT_BYTES]
    for _ in range(rng.randint(1, 3)):
        data = mutate_bytes(rng, data, seeds)
    return data[:MAX_INPUT_BYTES]


def check_seed(target: Target, name: str, data: bytes) -> None:
    """A client's request of the corpus keeps meaning what it says, or the mutations of it would test nothing."""
    status, _ = target.run(data)
    if name.startswith(REGRESSION_PREFIX):
        return
    if name.endswith(NO_TOKEN_SUFFIX):
        if status != 401:
            raise Finding(f"the seed {name} got {status}, not 401")
    elif status in (401, 403, 404, 405, 413, 421, 429):
        raise Finding(f"the seed {name} got {status}: it no longer gets through the gateway")


def check_good_request(target: Target, data: bytes) -> None:
    before = len(target.editor.requests)
    status, answer = target.run(data)
    if status != 200 or json.loads(answer)["result"].get("isError") or len(target.editor.requests) == before:
        raise Finding(f"a good tool call is no longer answered after the run: status {status}, {answer[:SHOWN_BYTES]!r}")


def report(finding: Finding, data: bytes, prefix: str = "agentremote-fuzz-") -> None:
    handle, path = tempfile.mkstemp(prefix=prefix)
    with os.fdopen(handle, "wb") as file:
        file.write(data)
    print(f"FINDING: {finding}\ninput ({len(data)} bytes, saved to {path}): {data[:SHOWN_BYTES]!r}", flush=True)


def main(argv: list[str]) -> int:
    if importlib.util.find_spec("mcp") is None:
        print("SKIPPED: no `mcp` package in this interpreter (tools/control/requirements.txt)")
        return EXIT_SKIPPED
    import agentremote_app
    from agentremote_fuzz_link import fuzz_link, is_link_input
    from agentremote_tokens import TokenStore
    from anyio.from_thread import start_blocking_portal
    from fake_control_server import FakeControlServer

    iterations = int(os.environ.get("BAGI_FUZZ_ITERATIONS", DEFAULT_ITERATIONS))
    link_files = [path for path in argv if is_link_input(path)]
    http_files = [path for path in argv if path not in link_files]
    files = sorted(path for path in CORPUS_DIR.iterdir() if path.is_file())
    seeds = [path.read_bytes() for path in files]
    editor = FakeControlServer(lambda method, params: {"games": []} if method == "list_games" else {"png_base64": "AAAA"})
    statuses: Counter[int] = Counter()
    data = b""
    with tempfile.TemporaryDirectory() as scratch:
        store = TokenStore(Path(scratch) / "tokens.json")
        token, _ = store.issue("fuzz", "127.0.0.1", editor.start())
        app = agentremote_app.create_app(
            store.verify, max_body_bytes=MAX_BODY_BYTES, requests_per_minute=UNLIMITED, failed_auths_per_minute=UNLIMITED
        )
        log = LogWatch(token)
        root = logging.getLogger()
        root.handlers = [log]  # in place of the handler the SDK set up: nothing is printed, everything is formatted
        root.setLevel(logging.DEBUG)
        try:
            with start_blocking_portal() as portal:
                with portal.wrap_async_context_manager(app.run()):
                    target = Target(portal, app, editor, token, log)
                    try:
                        if argv:
                            for path in http_files:
                                data = Path(path).read_bytes()
                                print(f"{path}: status {target.run(data)[0]}")
                        else:
                            for path, data in zip(files, seeds):
                                check_seed(target, path.name, data)
                            rng = random.Random(SEED)
                            tools = sorted(portal.call(app.server.list_tools), key=lambda tool: tool.name)
                            for _ in range(iterations):
                                data = mutate(rng, seeds, tools)
                                statuses[target.run(data)[0]] += 1
                            data = (CORPUS_DIR / GOOD_SEED).read_bytes()
                            check_good_request(target, data)
                    except Finding as finding:
                        report(finding, data)
                        sys.stdout.flush()
                        os._exit(EXIT_FINDING)  # a request that hangs would hold the portal's exit for ever
                linked = fuzz_link(portal, Path(scratch), iterations, SEED, link_files) if link_files or not argv else ""
        finally:
            editor.stop()
    if argv:
        return EXIT_PASSED
    answered = ", ".join(f"{status}: {count}" for status, count in sorted(statuses.items()))
    print(f"PASSED: {len(seeds)} seeds, {iterations} mutations ({answered}), {len(editor.requests)} requests reached the editor; {linked}")
    return EXIT_PASSED


if __name__ == "__main__":
    import agentremote_fuzz  # the link's half imports from this module by name, and a Finding has to be one class

    sys.exit(agentremote_fuzz.main(sys.argv[1:]))
