#!/usr/bin/env python3
"""Smoke test of the room server: starts BagiRoomServer and plays hands against it from this process, over real sockets.

    python tools/rooms/smoke.py --exe <path of the built BagiRoomServer> [--probe <path of the built BagiRoomClientProbe>]
    python tools/rooms/smoke.py --preset macos-debug            # build/macos-debug/bin/BagiRoomServer and BagiRoomClientProbe

Scenarios, on a server with --test-apps --computer-delay-ms 0 --reconnect-grace-ms 300:
  * a room of two humans and two computers plays a hand to the end;
  * a human drops mid-hand, a computer plays its seat once the grace has passed, the human returns with its token and plays on;
  * the same hand on `cards-leaky` must make the judge report a leak (the negative control: a judge that cannot fail proves nothing);
  * a server started with --origin https://good.example answers 403 to another Origin and takes the listed one;
  * a server started with PORT=0 in the environment and no --port listens on a port of its own and takes a client (the variable is read);
  * a plain GET /healthz gets 200 and `ok`, GET / gets 400;
  * the log reaches a redirected stdout while the server runs: the settings line, which names the interval of --stats-interval-ms, and the line of a refused
    connection; output that is block-buffered fails this;
  * `list`: a public and a private `cards` room, a third socket lists them: only the public one is there (host, taken, seats), the private code is on no wire
    of the browser, `no-such-game` is `unknown_game`; the browser joins from the list and the hand is played to the end under the judge;
  * `turn-limit` (--turn-limit-ms 300): two humans and two computers, the humans only poll; the hand is finished by one computer move per silent turn, both are
    still `human` and connected in the lobby, every `view` with actions carries `timeLeftMs` within the limit and no other message does, and every `lobby`
    carries the server's limit as `turnLimitMs`;
  * `room-turn-limit` (--min-host-turn-limit-ms 300, no --turn-limit-ms): a host creates a public room asking for a limit of its own, a third socket's request
    below the floor is `turn_limit_refused` and its `rooms` names the host's room alone, with that limit; the same silent hand then runs at the room's limit,
    which both members' `lobby` carry;
  * `accounts` (BAGI_ROOMS_TICKET_SECRET in the environment): two humans show tickets made as tools/web/serve.py makes them: `joined` and both `lobby` seats
    carry `account`; a ticket shown again is `ticket_used`, a second ticket of the host's account is `account_in_room`; the log of the ended server holds no
    secret, ticket or account id;
  * SIGTERM with a client connected (--shutdown-grace-ms 60000): the client is closed with 1001 `server_stopping`, and once it has left the process exits 0
    without sitting the grace out (not on Windows, where a process is terminated without a signal handler).
With the probe (the C++ client of RoomClient, a process of its own; its scenarios are skipped with a line when there is none):
  * the probe hosts a room, plays it to the end and prints `PROBE OK`;
  * the same against a server whose --origin list names only a web page: the probe sends no Origin and gets in;
  * the server is killed after the probe's first view: the probe fails by itself, non-zero, on the lost connection and not on its own time limit;
  * `probe-load`: three clients of one probe process (`--clients 3 --messages 20`) play against a server without the address limits
    and print `PROBE LOAD OK`.
Outside that list, `records` (BAGI_ROOMS_DATABASE=sqlite:<a temporary file>, the ticket secret; skipped in a build without SQLite): two humans with
tickets play a hand: each is sent its `record` and both `lobby` seats carry `number`; the server is ended and another started over the file:
`get_record` with a fresh ticket answers the record, a room of the other account shows its number, `delete_account` is `account_deleted` and the record
is then empty; `--delete-account` of the other account exits 0 and a third server answers an empty record; a server whose database cannot be opened
starts and answers `storage_unavailable`; a database without the secret or of an unknown scheme, `--delete-account` without a database and on one that
cannot be opened exit 1; no output of any of these processes holds the secret, a ticket, an account id or the database's address.
And `trace`: the server (and the probe) started with `--trace=FILE`. A build without the profiler must refuse the flag before it
listens (exit 1 for the server, 2 for the probe, the profiler's message); a build with it writes, after SIGTERM, a trace that parses, names the
`Main` and `Room hub` threads (`Client poll` on `Main` for the probe), holds the zone `Room message` and has every zone closed.
The process is ended with SIGTERM and has to exit 0 in time (on Windows it is terminated, and its exit code is not checked).
A terminated server writes no trace, so on Windows the trace of the server is not checked, only that of the probe.

The judge is the rule of tests/BECore/Rooms/WireJudge.h, ported: change both together (tools/rooms/CLAUDE.md).
No time limit of a wait tells a passing run from a failing one: it only ends a hung one.
Exit code: 0 passed, 1 failed, 77 skipped (the executable does not exist; ctest reads 77 as "skipped").
"""

import argparse
import json
import os
import re
import secrets
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Any, Callable

TOOLS_CONTROL = Path(__file__).resolve().parents[1] / "control"
TOOLS_PERF = Path(__file__).resolve().parents[1] / "perf"
TOOLS_WEB = Path(__file__).resolve().parents[1] / "web"
sys.path.insert(0, str(TOOLS_CONTROL))
sys.path.insert(0, str(TOOLS_PERF))
sys.path.append(str(TOOLS_WEB))  # last: it holds a build_and_deploy.py of its own

from bagi_control_client import BagiControlClient, ConnectionClosed, HandshakeError  # noqa: E402
from app_process import log_tail, preset_executable  # noqa: E402
from serve import TICKET_SECRET_VARIABLE, TICKET_SECONDS, make_room_ticket  # noqa: E402
from trace_summary import load_trace, summarize  # noqa: E402

EXIT_PASSED = 0
EXIT_FAILED = 1
EXIT_SKIPPED = 77

PROTOCOL_VERSION = 1
SERVER_NAME = "BagiRoomServer"
LISTENING_PATTERN = re.compile(rf"{SERVER_NAME} listening on ws://[0-9.]+:(\d+)")
STARTUP_SECONDS = 30.0
SHUTDOWN_SECONDS = 30.0  # below SHUTDOWN_GRACE_MS: a server that sits its grace out fails the wait for its exit
STARTUP_POLL_SECONDS = 0.05
IO_TIMEOUT_SECONDS = 10.0
POLL_SECONDS = 0.01
STEP_LIMIT_SECONDS = 60.0  # ends a hung wait only
RECONNECT_GRACE_MS = 300
TURN_LIMIT_MS = 300
MIN_HOST_TURN_LIMIT_MS = 300
ROOM_TURN_LIMIT_MS = 400  # what a host asks for its own room, on a server without a limit
GUEST_SEAT = 1
SMOKE_TICKET_SECRET = "smoke-test-ticket-secret-of-no-deployment"
ID_BYTES = 16  # an account id and a nonce are this many random bytes, as hex
ACCOUNTS_ON = "accounts on"
DATABASE_VARIABLE = "BAGI_ROOMS_DATABASE"
RECORDS_SQLITE = "records sqlite"
NO_SQLITE_REFUSAL = "this build has no SQLite backend"
UNUSABLE_URL = "mysql://smoke:smoke-database-password@nowhere.invalid/records"
UNUSABLE_URL_PASSWORD = "smoke-database-password"
GUEST_DROP_TABLE_SIZE = 4  # guest, two computers, host have played: the guest's second turn
TOTAL_PLAYS = 12
GAME_SEATS = 4  # the seats of the demo game `cards`
GOOD_ORIGIN = "https://good.example"
EVIL_ORIGIN = "https://evil.example"
HTTP_FORBIDDEN = 403
HTTP_OK = 200
HTTP_BAD_REQUEST = 400
HEALTH_PATH = "/healthz"
STATS_INTERVAL_MS = 3_600_000  # no stats line during a run: the output stays far under a buffer, so a buffered server never shows its lines
SETTINGS_LINE = "Room server settings:"
REFUSED_LINE = "a connection was refused"
SHUTDOWN_GRACE_MS = 60000  # the longest the server takes
CLOSE_GOING_AWAY = 1001
STOPPING_REASON = "server_stopping"
DEFAULT_PORT = 8080  # what a server without --port and PORT would listen on
PROBE_EXE_NAME = "BagiRoomClientProbe"
PROBE_OK = "PROBE OK"
PROBE_FIRST_VIEW = "PROBE first view"
PROBE_FAILED = "PROBE FAILED"
PROBE_LOST = f"{PROBE_FAILED} connection lost"
PROBE_LOAD_OK = "PROBE LOAD OK"
PROBE_LOAD_CLIENTS = 3
PROBE_LOAD_MESSAGES = 20  # the probe paces a client below the hub's rate bucket
PROBE_LOAD_LIMIT_SECONDS = 60.0
PROBE_EXIT_USAGE = 2  # what the probe answers a flag it refuses
SERVER_EXIT_REFUSED = 1  # what the server answers a flag it refuses
PROFILER_REFUSAL = "Profiler:"  # the line both executables print when the build has no profiler (or the flag is wrong)
TRACE_SERVER_THREADS = ("Main", "Room hub")
TRACE_SERVER_ZONE = "Room message"
TRACE_PROBE_THREAD = "Main"
TRACE_PROBE_ZONE = "Client poll"
PROBE_LIMIT_SECONDS = 40.0  # the probe stops itself after 30 s
PROBE_GONE_COMPUTER_DELAY_MS = 1500  # slow computers keep the hand running while the server is taken away

# A card id is c<digit>_<digit>, a whole token (WireJudge.h, FindCardIds)
CARD_ID = re.compile(r"(?<![A-Za-z0-9_])c\d_\d(?![A-Za-z0-9_])")


class SmokeFailure(Exception):
    pass


def check(condition: bool, message: str) -> None:
    if not condition:
        raise SmokeFailure(message)


def find_card_ids(text: str) -> list[str]:
    return CARD_ID.findall(text)


def find_card_ids_in_names(message: object) -> list[str]:
    """The card ids inside the players' names of a message (`lobby.seats[].name`, `rooms.rooms[].host`), each as often as the names hold it."""
    if not isinstance(message, dict):
        return []
    places = {"lobby": ("seats", "name"), "rooms": ("rooms", "host")}
    kind = message.get("type")
    if not isinstance(kind, str) or kind not in places:
        return []
    member_of_list, member = places[kind]
    entries = message.get(member_of_list)
    if not isinstance(entries, list):
        return []
    names = [entry.get(member) for entry in entries if isinstance(entry, dict)]
    return [card for name in names if isinstance(name, str) for card in find_card_ids(name)]


def find_leaked_card_ids(text: str, seat: int) -> list[str]:
    """The ids a message may not name for the client of `seat`: not its own (`c<seat>_*`) and not in the message's own `view.table`.
    One occurrence per id inside a player's name is left out: a player chooses the name and may make it look like a card."""
    allowed_table: set[str] = set()
    message: object = None
    try:
        message = json.loads(text)
        table = message["view"]["table"]
        allowed_table = set(find_card_ids(json.dumps(table)))
    except (ValueError, KeyError, TypeError):
        pass
    own_prefix = f"c{seat}_" if seat >= 0 else None
    in_names = find_card_ids_in_names(message)
    leaked = []
    for card in find_card_ids(text):
        if card in in_names:
            in_names.remove(card)
        elif not (own_prefix and card.startswith(own_prefix)) and card not in allowed_table:
            leaked.append(card)
    return leaked


class ServerExitedEarly(SmokeFailure):
    """The server ended before it listened: `code` and `output` say why (for example the profiler flag it refused)."""

    def __init__(self, code: int, output: str, tail: str):
        super().__init__(f"the server exited with code {code} before it listened\n--- server log (tail) ---\n{tail}")
        self.code = code
        self.output = output


def server_environment(extra: dict[str, str] | None = None) -> dict[str, str]:
    """The environment of a server process: the server's own variables of the machine (PORT, BAGI_ROOMS_*) would change a scenario, so only what
    the scenario sets reaches it."""
    inherited = {key: value for key, value in os.environ.items() if key != "PORT" and not key.startswith("BAGI_ROOMS_")}
    return {**inherited, **(extra or {})}


class RoomServer:
    """One BagiRoomServer process on a port it picked itself (--port 0), its output in a temporary file."""

    def __init__(self, exe: Path, extra_args: list[str], environment: dict[str, str] | None = None):
        # A server given PORT in its environment gets no --port: the variable is what is tried
        port_flags = [] if environment and "PORT" in environment else ["--port", "0"]
        self.command = [str(exe), "--test-apps", *port_flags, "--computer-delay-ms", "0", "--reconnect-grace-ms", str(RECONNECT_GRACE_MS), "--bind", "loopback", *extra_args]
        self.environment = server_environment(environment)
        self.exe = exe
        self.port = 0
        self._log_dir = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        self.log_path = Path(self._log_dir.name) / "server.log"
        self._process: subprocess.Popen | None = None
        self._killed = False

    def __enter__(self) -> "RoomServer":
        with open(self.log_path, "wb") as log:
            self._process = subprocess.Popen(self.command, cwd=self.exe.parent, env=self.environment, stdout=log, stderr=subprocess.STDOUT)
        try:
            self.port = self._wait_for_listening()
        except SmokeFailure:
            # __exit__ does not run when __enter__ raises
            self._log_dir.cleanup()
            raise
        return self

    def __exit__(self, exc_type: object, *rest: object) -> None:
        # A failed scenario still ends the server; its exit code then only matters when nothing else failed
        code = self._stop(report=exc_type is None)
        self._log_dir.cleanup()
        if exc_type is None and code is not None:
            raise SmokeFailure(code)

    def output(self) -> str:
        return self.log_path.read_text(encoding="utf-8", errors="replace")

    def kill(self) -> None:
        """Takes the server away without a word (no close frames); its exit code is then no longer checked."""
        assert self._process is not None
        self._killed = True
        self._process.kill()
        self._process.wait()

    def terminate(self) -> None:
        """Sends SIGTERM and returns at once: the scenario watches what the server does about it, then calls wait_for_exit()."""
        assert self._process is not None
        self._process.terminate()

    def wait_for_exit(self, limit: float) -> int:
        """The exit code of the process after terminate(); it is no longer stopped by __exit__."""
        process = self._process
        assert process is not None
        self._process = None
        try:
            return process.wait(timeout=limit)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
            raise SmokeFailure(f"the server did not end within {limit} s of SIGTERM\n--- server log (tail) ---\n{log_tail(self.log_path)}") from None

    def _wait_for_listening(self) -> int:
        assert self._process is not None
        deadline = time.monotonic() + STARTUP_SECONDS
        while time.monotonic() < deadline:
            if self._process.poll() is not None:
                raise ServerExitedEarly(self._process.returncode, self.output(), log_tail(self.log_path))
            match = LISTENING_PATTERN.search(self.log_path.read_text(encoding="utf-8", errors="replace"))
            if match:
                return int(match.group(1))
            time.sleep(STARTUP_POLL_SECONDS)
        self._process.kill()
        raise SmokeFailure(f"the server did not print its listening line in {STARTUP_SECONDS} s\n--- server log (tail) ---\n{log_tail(self.log_path)}")

    def _stop(self, report: bool) -> str | None:
        """Ends the process with SIGTERM; a description of what was wrong with its exit, or None."""
        process = self._process
        if process is None:
            return None
        self._process = None
        if self._killed:
            return None
        process.terminate()
        try:
            process.wait(timeout=SHUTDOWN_SECONDS)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
            return f"the server did not end within {SHUTDOWN_SECONDS} s of SIGTERM" if report else None
        if report and not self._killed and sys.platform != "win32" and process.returncode != 0:
            return f"the server exited with code {process.returncode} after SIGTERM, not 0\n--- server log (tail) ---\n{log_tail(self.log_path)}"
        return None


class Probe:
    """One BagiRoomClientProbe process against a server, its output in a temporary file."""

    def __init__(self, exe: Path, port: int, extra_args: list[str] | None = None):
        self.command = [str(exe), "--url", f"ws://127.0.0.1:{port}", "--game", "cards", *(extra_args or [])]
        self.exe = exe
        self._log_dir = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        self.log_path = Path(self._log_dir.name) / "probe.log"
        self._process: subprocess.Popen | None = None

    def __enter__(self) -> "Probe":
        with open(self.log_path, "wb") as log:
            self._process = subprocess.Popen(self.command, cwd=self.exe.parent, stdout=log, stderr=subprocess.STDOUT)
        return self

    def __exit__(self, *rest: object) -> None:
        if self._process is not None and self._process.poll() is None:
            self._process.kill()
            self._process.wait()
        self._log_dir.cleanup()

    def output(self) -> str:
        return self.log_path.read_text(encoding="utf-8", errors="replace")

    def wait_for_line(self, text: str, limit: float = STEP_LIMIT_SECONDS) -> None:
        assert self._process is not None
        deadline = time.monotonic() + limit
        while text not in self.output():
            check(self._process.poll() is None, f"the probe ended before it printed '{text}'\n--- probe output ---\n{self.output()}")
            check(time.monotonic() < deadline, f"the probe did not print '{text}' in {limit} s\n--- probe output ---\n{self.output()}")
            time.sleep(STARTUP_POLL_SECONDS)

    def finish(self, limit: float) -> int:
        """Waits for the probe to end by itself and returns its exit code."""
        assert self._process is not None
        try:
            return self._process.wait(timeout=limit)
        except subprocess.TimeoutExpired:
            raise SmokeFailure(f"the probe did not end within {limit} s\n--- probe output ---\n{self.output()}") from None


class Human:
    """A player on its own socket: reads and judges every text the server sends, plays the first action of its view on its turn."""

    def __init__(self, port: int, origin: str | None = None):
        self.client = BagiControlClient(port=port, timeout=IO_TIMEOUT_SECONDS, origin=origin)
        self.client.connect()
        self.seat = -1
        self.room = ""
        self.token = ""
        self.messages: list[dict[str, Any]] = []
        self.leaks: list[str] = []
        self.closed: ConnectionClosed | None = None
        self.view: dict[str, Any] | None = None
        self._cursor = 0
        self._acted_version: int | None = None

    def send(self, message: dict[str, Any]) -> None:
        self.client.send_text(json.dumps({"v": PROTOCOL_VERSION, **message}))

    def poll(self, timeout: float = POLL_SECONDS) -> None:
        """Reads what has arrived (waits `timeout` for the first message)."""
        wait = timeout
        while self.closed is None:
            try:
                text = self.client.receive_text(wait)
            except TimeoutError:
                return
            except ConnectionClosed as closed:
                self.closed = closed
                return
            wait = POLL_SECONDS
            self._take(text)

    def _take(self, text: str) -> None:
        message = json.loads(text)
        kind = message.get("type")
        if kind == "joined":
            self.room, self.token, self.seat = message["room"], message["token"], message["seat"]
        elif kind == "view":
            self.view = message
            self.seat = message["seat"]
        self.leaks += find_leaked_card_ids(text, self.seat)
        self.messages.append(message)

    def wait_for(self, kind: str, limit: float = STEP_LIMIT_SECONDS) -> dict[str, Any]:
        """The next message of `kind` after the ones already taken by an earlier wait_for (the ones in between stay in `messages`)."""
        deadline = time.monotonic() + limit
        while True:
            while self._cursor < len(self.messages):
                message = self.messages[self._cursor]
                self._cursor += 1
                if message.get("type") == kind:
                    return message
            if self.closed is not None or time.monotonic() >= deadline:
                raise SmokeFailure(f"no '{kind}' arrived (closed: {self.closed}); got {[m.get('type') for m in self.messages]}")
            self.poll()

    def table_size(self) -> int:
        return len(self.view["view"]["table"]) if self.view else -1

    def has_actions(self) -> bool:
        return bool(self.view and self.view["actions"])

    def sees_the_end(self) -> bool:
        return bool(self.view and self.view["finished"])

    def act_if_its_turn(self) -> None:
        if not self.has_actions() or self.view["version"] == self._acted_version:
            return
        self._acted_version = self.view["version"]
        self.send({"type": "action", "version": self.view["version"], "action": self.view["actions"][0]})

    def close(self) -> None:
        self.client.close()


def run_until(done: Callable[[], bool], step: Callable[[], None], what: str, limit: float = STEP_LIMIT_SECONDS) -> None:
    deadline = time.monotonic() + limit
    while not done():
        check(time.monotonic() < deadline, f"timed out: {what}")
        step()


def play_to_the_end(humans: list[Human]) -> None:
    def step() -> None:
        for human in humans:
            human.poll()
            human.act_if_its_turn()

    run_until(lambda: all(human.sees_the_end() for human in humans), step, "the hand did not end")
    for human in humans:
        ids = find_card_ids(json.dumps(human.view["view"]["table"]))
        check(len(ids) == TOTAL_PLAYS and len(set(ids)) == TOTAL_PLAYS, f"the final table of seat {human.seat} shows {ids}, not the {TOTAL_PLAYS} cards")


def open_room(port: int, game: str, options: dict[str, Any] | None = None) -> tuple[Human, Human]:
    host = create_room_as(port, game, "Host", options=options)
    return host, join_room_as(port, host.room, "Guest")


def create_room_as(port: int, game: str, name: str, public: bool = False, options: dict[str, Any] | None = None, turn_limit_ms: int | None = None) -> Human:
    """A host in a room of its own; `public` lists it. `public` and `turnLimitMs` are sent only when asked: absent is the private room with the server's limit."""
    host = Human(port)
    asked: dict[str, Any] = {"public": True} if public else {}
    if turn_limit_ms is not None:
        asked["turnLimitMs"] = turn_limit_ms
    host.send({"type": "create_room", "game": game, "name": name, "options": options or {}, **asked})
    host.wait_for("joined")
    host.wait_for("lobby")
    return host


def join_room_as(port: int, code: str, name: str) -> Human:
    guest = Human(port)
    guest.send({"type": "join_room", "code": code, "name": name})
    guest.wait_for("joined")
    guest.wait_for("lobby")
    return guest


def exchange(human: Human, message: dict[str, Any]) -> dict[str, Any]:
    """Sends one message and returns the one answer it gets (every message of this protocol that the callers use is answered once, in order)."""
    taken = len(human.messages)
    human.send(message)
    run_until(lambda: len(human.messages) > taken or human.closed is not None, human.poll, f"no answer to {message.get('type')}")
    check(len(human.messages) > taken, f"the connection was closed ({human.closed}) before it answered {message.get('type')}")
    return human.messages[taken]


def check_no_error(humans: list[Human]) -> None:
    for human in humans:
        errors = [message for message in human.messages if message.get("type") == "error"]
        if errors:
            raise SmokeFailure(f"the server answered an error: {errors[0]}")


def check_turn_times(human: Human, limit_ms: int) -> int:
    """`timeLeftMs` is on every `view` with actions, within the limit, and on no other message; returns how many views had actions."""
    timed = 0
    for message in human.messages:
        if message.get("type") == "view" and message["actions"]:
            left = message.get("timeLeftMs")
            check(isinstance(left, int) and 0 <= left <= limit_ms, f"seat {human.seat} has to act and was told {left!r} of {limit_ms} ms: {message}")
            timed += 1
        else:
            check("timeLeftMs" not in message, f"seat {human.seat} was sent a turn time with nothing to do: {message}")
    return timed


def shows_away_human(message: dict[str, Any]) -> bool:
    """A `lobby` that lists a human whose connection is down."""
    return message.get("type") == "lobby" and any(seat.get("kind") == "human" and seat.get("connected") is False for seat in message.get("seats", []))


def scenario_hand(port: int) -> None:
    host, guest = open_room(port, "cards")
    host.send({"type": "start"})
    play_to_the_end([host, guest])
    check_no_error([host, guest])
    for human in (host, guest):
        check(not human.leaks, f"seat {human.seat} was sent hidden cards: {human.leaks}")
        human.close()


def scenario_reconnect(port: int) -> None:
    host, guest = open_room(port, "cards", {"firstSeat": GUEST_SEAT})
    check(guest.seat == GUEST_SEAT, f"the guest sits at seat {guest.seat}")
    host.send({"type": "start"})

    def step() -> None:
        host.poll()
        host.act_if_its_turn()
        guest.poll()
        if guest.table_size() < GUEST_DROP_TABLE_SIZE:
            guest.act_if_its_turn()

    run_until(lambda: guest.table_size() == GUEST_DROP_TABLE_SIZE and guest.has_actions(), step, "the guest never got its second turn")

    guest.close()
    dropped_at = len(host.messages)
    run_until(lambda: any(shows_away_human(message) for message in host.messages[dropped_at:]), host.poll, "the host was never told that the guest is away")
    # Past the grace a computer plays the seat: the table grows although nobody acts for it
    run_until(lambda: host.table_size() > GUEST_DROP_TABLE_SIZE, host.poll, "no computer took the seat after the grace")

    back = Human(port)
    back.send({"type": "join_room", "code": guest.room, "token": guest.token})
    back.wait_for("view")
    check([message["type"] for message in back.messages[:3]] == ["joined", "lobby", "view"], f"the returning human got {[m['type'] for m in back.messages]}")
    check(back.seat == GUEST_SEAT, f"the human came back to seat {back.seat}")
    play_to_the_end([host, back])
    check_no_error([host, back])
    for human in (host, guest, back):
        check(not human.leaks, f"seat {human.seat} was sent hidden cards: {human.leaks}")
        human.close()


def play_silent_hand(host: Human, guest: Human, limit_ms: int) -> None:
    """Starts the room of two humans who then only poll, in a room with a turn limit of `limit_ms`; checks the hand and closes both."""
    humans = [host, guest]
    started = time.monotonic()
    host.send({"type": "start"})

    def step() -> None:
        for human in humans:
            human.poll()

    run_until(lambda: all(human.sees_the_end() for human in humans), step, "the hand of two silent humans did not end")
    elapsed = time.monotonic() - started
    turns_each = TOTAL_PLAYS // GAME_SEATS
    # The computers have no delay here, so the hand takes at least the humans' turns, each waited out
    silent_seconds = len(humans) * turns_each * limit_ms / 1000.0
    check(elapsed >= silent_seconds, f"the hand ended after {elapsed:.2f} s, the silent turns alone take {silent_seconds:.2f} s")
    check_no_error(humans)
    for human in humans:
        timed = check_turn_times(human, limit_ms)
        check(timed == turns_each, f"seat {human.seat} was told its turn {timed} times, not {turns_each}")
        lobbies = [message for message in human.messages if message.get("type") == "lobby"]
        check(all(message.get("turnLimitMs") == limit_ms for message in lobbies), f"a lobby of seat {human.seat} does not carry the limit of {limit_ms} ms: {lobbies}")
        lobby = lobbies[-1]
        check(lobby.get("phase") == "finished", f"the last lobby of seat {human.seat} is not the one of the finished hand: {lobby}")
        for other in humans:
            seat = lobby["seats"][other.seat]
            check(seat.get("kind") == "human" and seat.get("connected") is True, f"a silent human lost the seat: {lobby}")
        check(not human.leaks, f"seat {human.seat} was sent hidden cards: {human.leaks}")
        human.close()


def scenario_turn_limit(port: int) -> None:
    host, guest = open_room(port, "cards")
    play_silent_hand(host, guest, TURN_LIMIT_MS)


def scenario_room_turn_limit(port: int) -> None:
    host = create_room_as(port, "cards", "Host", public=True, turn_limit_ms=ROOM_TURN_LIMIT_MS)
    browser = Human(port)
    # Public, so a room that the refused request made after all would show in the list
    refused = exchange(browser, {"type": "create_room", "game": "cards", "name": "Hasty", "public": True, "turnLimitMs": MIN_HOST_TURN_LIMIT_MS - 1})
    check(refused.get("type") == "error" and refused.get("code") == "turn_limit_refused" and refused.get("ref") == "create_room", f"a limit below the floor got {refused}")
    listed = exchange(browser, {"type": "list_rooms", "game": "cards"})
    entries = [(entry.get("room"), entry.get("turnLimitMs")) for entry in listed.get("rooms", [])]
    check(entries == [(host.room, ROOM_TURN_LIMIT_MS)], f"the list should name the room {host.room} alone, with its {ROOM_TURN_LIMIT_MS} ms: {listed}")
    check(not browser.leaks, f"the browser was sent cards: {browser.leaks}")
    browser.close()
    play_silent_hand(host, join_room_as(port, host.room, "Guest"), ROOM_TURN_LIMIT_MS)


def scenario_leaky(port: int) -> None:
    host, guest = open_room(port, "cards-leaky")
    host.send({"type": "start"})
    play_to_the_end([host, guest])
    check(host.leaks and guest.leaks, "the judge did not notice that every hand was on the wire: it cannot fail, so the other scenarios prove nothing")
    check(find_leaked_card_ids('{"type":"view","view":{"hand":["c0_1"],"table":[],"allHands":[["c0_1"],["c1_0"]]}}', 0) == ["c1_0"], "the judge missed a leak in a hand-made text")
    check(find_leaked_card_ids('{"type":"lobby","seats":[{"name":"c2_2"}]}', 0) == [], "the judge took a player's name for a card")
    check(find_leaked_card_ids('{"type":"rooms","rooms":[{"host":"c2_2"}]}', -1) == [], "the judge took a host's name for a card")
    check(find_leaked_card_ids('{"type":"lobby","seats":[{"name":"c2_2"}],"options":{"card":"c2_2"}}', 0) == ["c2_2"], "the judge missed a card outside a name")
    check(find_leaked_card_ids('{"type":"rooms","rooms":[{"host":"c2_2","room":"c1_0"}]}', 0) == ["c1_0"], "the judge missed a card beside a host's name")
    check(find_card_ids("c1_20 xc1_2 c1_2x") == [], "the judge took part of a longer word for a card")
    host.close()
    guest.close()


def scenario_list(port: int) -> None:
    public = create_room_as(port, "cards", "OpenHost", public=True)
    private = create_room_as(port, "cards", "ClosedHost")
    prober = Human(port)
    unknown = exchange(prober, {"type": "list_rooms", "game": "no-such-game"})
    check(unknown.get("type") == "error" and unknown.get("code") == "unknown_game" and unknown.get("ref") == "list_rooms", f"a list for an unknown game got {unknown}")
    prober.close()

    browser = Human(port)
    listed = exchange(browser, {"type": "list_rooms", "game": "cards"})
    check(listed.get("type") == "rooms" and listed.get("game") == "cards" and listed.get("more") is False, f"the browser got {listed}")
    check([entry.get("room") for entry in listed["rooms"]] == [public.room], f"the list names {listed['rooms']}, not only the public room {public.room}")
    entry = listed["rooms"][0]
    check(entry.get("host") == "OpenHost" and entry.get("taken") == 1 and entry.get("seats") == GAME_SEATS and entry.get("started") is False, f"the entry is {entry}")
    check(private.room not in json.dumps(browser.messages), "the code of a private room reached the browser")

    # Join from the list is the ordinary join by code
    browser.send({"type": "join_room", "code": entry["room"], "name": "Browser"})
    browser.wait_for("joined")
    browser.wait_for("lobby")
    public.send({"type": "start"})
    play_to_the_end([public, browser])
    check_no_error([public, browser])
    for human in (public, browser, private):
        check(not human.leaks, f"seat {human.seat} was sent hidden cards: {human.leaks}")
    check(private.room not in json.dumps(browser.messages) + json.dumps(public.messages), "the code of a private room reached another room")
    for human in (public, browser, private):
        human.close()


def make_ticket(account: str) -> str:
    """A ticket of `account`, made by the page's own function, with a nonce of its own."""
    return make_room_ticket(SMOKE_TICKET_SECRET.encode("ascii"), account, secrets.token_hex(ID_BYTES), int(time.time()) + TICKET_SECONDS)


def check_ticket_refused(port: int, code: str, ticket: str, error: str) -> None:
    refused = Human(port)
    answer = exchange(refused, {"type": "join_room", "code": code, "name": "Again", "ticket": ticket})
    refused.close()
    check(answer.get("type") == "error" and answer.get("code") == error and answer.get("ref") == "join_room", f"expected {error}, got {answer}")


def end_and_read_log(server: RoomServer) -> str:
    """Ends the server with SIGTERM, which has to exit 0, and gives its whole log: all of it is there only once the process has ended."""
    server.terminate()
    code = server.wait_for_exit(SHUTDOWN_SECONDS)
    check(code == 0 or sys.platform == "win32", f"the server exited with {code} after SIGTERM, not 0\n--- server log (tail) ---\n{log_tail(server.log_path)}")
    return server.output()


def scenario_accounts(server: RoomServer) -> None:
    accounts = [secrets.token_hex(ID_BYTES), secrets.token_hex(ID_BYTES)]
    tickets = [make_ticket(account) for account in accounts]
    host = Human(server.port)
    host.send({"type": "create_room", "game": "cards", "name": "Host", "options": {}, "ticket": tickets[0]})
    joined = host.wait_for("joined")
    host.wait_for("lobby")
    guest = Human(server.port)
    guest.send({"type": "join_room", "code": host.room, "name": "Guest", "ticket": tickets[1]})
    guest_joined = guest.wait_for("joined")
    check(joined.get("account") is True and guest_joined.get("account") is True, f"`joined` should say `account`: {joined}, {guest_joined}")
    for human in (host, guest):
        lobby = human.wait_for("lobby")
        flags = [seat.get("account") for seat in lobby["seats"] if seat.get("kind") == "human"]
        check(flags == [True, True], f"both human seats should carry `account`: {lobby}")

    check_ticket_refused(server.port, host.room, tickets[0], "ticket_used")
    second = make_ticket(accounts[0])
    check_ticket_refused(server.port, host.room, second, "account_in_room")
    check_no_error([host, guest])
    received = json.dumps(host.messages + guest.messages)
    check(not any(secret in received for secret in [*accounts, *tickets]), "a client was sent an account id or a ticket")
    host.close()
    guest.close()

    log = end_and_read_log(server)
    check(sys.platform == "win32" or ACCOUNTS_ON in log, f"the settings line does not say '{ACCOUNTS_ON}'\n--- server log ---\n{log}")
    hidden = {"the secret": [SMOKE_TICKET_SECRET], "a ticket": [*tickets, second], "an account id": accounts}
    shown = [what for what, texts in hidden.items() if any(text in log for text in texts)]
    check(not shown, f"the server log holds {shown}")


def run_server_once(exe: Path, arguments: list[str], environment: dict[str, str]) -> tuple[int, str]:
    """A server process that is expected to end by itself: its exit code and everything it printed."""
    done = subprocess.run([str(exe), *arguments], cwd=exe.parent, env=server_environment(environment), capture_output=True, text=True, encoding="utf-8",
                          errors="replace", timeout=STARTUP_SECONDS)
    return done.returncode, done.stdout + done.stderr


def human_numbers(human: Human) -> list[int | None]:
    """The `number` beside each human seat of the last `lobby` of `human`."""
    lobbies = [message for message in human.messages if message.get("type") == "lobby"]
    return [seat.get("number") for seat in lobbies[-1]["seats"] if seat.get("kind") == "human"] if lobbies else []


class RecordsRun:
    """What the `records` scenario hands out and collects: its tickets, and every output of its processes for the check that none of it shows."""

    def __init__(self):
        self.accounts = [secrets.token_hex(ID_BYTES), secrets.token_hex(ID_BYTES)]
        self.tickets: list[str] = []
        self.outputs: list[str] = []

    def ticket(self, account: int) -> str:
        self.tickets.append(make_ticket(self.accounts[account]))
        return self.tickets[-1]

    def read_record(self, reader: Human, account: int) -> dict[str, Any]:
        answer = exchange(reader, {"type": "get_record", "game": "cards", "ticket": self.ticket(account)})
        check(answer.get("type") == "record" and answer.get("game") == "cards", f"expected a record, got {answer}")
        return answer

    def play_two_users(self, port: int) -> list[Human]:
        """A `cards` room of the two accounts, played to the end; its host and its guest, still connected."""
        host = Human(port)
        host.send({"type": "create_room", "game": "cards", "name": "Host", "options": {}, "ticket": self.ticket(0)})
        host.wait_for("joined")
        guest = Human(port)
        guest.send({"type": "join_room", "code": host.room, "name": "Guest", "ticket": self.ticket(1)})
        guest.wait_for("joined")
        host.send({"type": "start"})
        play_to_the_end([host, guest])
        return [host, guest]

    def play_a_hand(self, port: int) -> None:
        """A hand whose match is stored while its players are there: each is sent its record, and the lobby carries both numbers."""
        host, guest = self.play_two_users(port)
        for human in (host, guest):
            record = human.wait_for("record")
            check(record.get("number") == 1 and record.get("data", {}).get("matches") == 1, f"the record after one hand is {record}")
            check(human_numbers(human) == [1, 1], f"the lobby should carry both numbers: {human_numbers(human)}")
        check_no_error([host, guest])
        host.close()
        guest.close()

    def read_and_delete(self, server: RoomServer) -> None:
        reader = Human(server.port)
        record = self.read_record(reader, 0)
        check(record.get("number") == 1 and record.get("data", {}).get("matches") == 1, f"the record after a restart is {record}")
        host = Human(server.port)
        host.send({"type": "create_room", "game": "cards", "name": "Host", "options": {}, "ticket": self.ticket(1)})
        # The number is read from the storage after the member is in, so a later lobby brings it
        run_until(lambda: human_numbers(host) == [1], host.poll, "no lobby with the number of a returning account")
        host.send({"type": "leave"})
        host.wait_for("left")
        deleted = exchange(reader, {"type": "delete_account", "ticket": self.ticket(0)})
        check(deleted.get("type") == "account_deleted", f"expected account_deleted, got {deleted}")
        empty = self.read_record(reader, 0)
        check("number" not in empty and "data" not in empty, f"a deleted account still has {empty}")
        host.close()
        reader.close()


def scenario_records(exe: Path) -> bool:
    """False when the build has no SQLite, so there is nothing to run."""
    run = RecordsRun()
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
        url = f"sqlite:{Path(folder) / 'records.db'}"
        unopenable = f"sqlite:{Path(folder) / 'no-such-folder' / 'records.db'}"
        environment = {TICKET_SECRET_VARIABLE: SMOKE_TICKET_SECRET, DATABASE_VARIABLE: url}
        try:
            with RoomServer(exe, [], environment) as server:
                run.play_a_hand(server.port)
                run.outputs.append(end_and_read_log(server))
        except ServerExitedEarly as refused:
            if NO_SQLITE_REFUSAL in refused.output:
                return False
            raise
        check(sys.platform == "win32" or RECORDS_SQLITE in run.outputs[0], f"the settings line does not say '{RECORDS_SQLITE}'\n--- server log ---\n{run.outputs[0]}")

        with RoomServer(exe, [], environment) as server:
            run.read_and_delete(server)
            run.outputs.append(end_and_read_log(server))

        code, output = run_server_once(exe, ["--delete-account", run.accounts[1]], {DATABASE_VARIABLE: url})
        check(code == 0, f"--delete-account exited with {code}\n{output}")
        run.outputs.append(output)
        with RoomServer(exe, [], environment) as server:
            reader = Human(server.port)
            empty = run.read_record(reader, 1)
            check("number" not in empty and "data" not in empty, f"--delete-account left {empty}")
            reader.close()
            run.outputs.append(end_and_read_log(server))

        with RoomServer(exe, [], {**environment, DATABASE_VARIABLE: unopenable}) as server:
            reader = Human(server.port)
            answer = exchange(reader, {"type": "get_record", "game": "cards", "ticket": run.ticket(0)})
            check(answer.get("code") == "storage_unavailable", f"a database that cannot be opened answers {answer}")
            reader.close()
            run.outputs.append(end_and_read_log(server))

        start = ["--test-apps", "--port", "0", "--bind", "loopback"]
        refusals = [
            ("a database without the ticket secret", start, {DATABASE_VARIABLE: url}, DATABASE_VARIABLE),
            ("an unknown scheme", start, {**environment, DATABASE_VARIABLE: UNUSABLE_URL}, DATABASE_VARIABLE),
            ("a deletion without a database", ["--delete-account", run.accounts[0]], {}, DATABASE_VARIABLE),
            ("a deletion on a database that cannot be opened", ["--delete-account", run.accounts[0]], {DATABASE_VARIABLE: unopenable}, "storage_unavailable"),
        ]
        for what, arguments, variables, named in refusals:
            code, output = run_server_once(exe, arguments, variables)
            check(code == SERVER_EXIT_REFUSED and named in output, f"{what}: expected exit {SERVER_EXIT_REFUSED} naming {named}, got {code}\n{output}")
            run.outputs.append(output)

        hidden = {"the secret": [SMOKE_TICKET_SECRET], "a ticket": run.tickets, "an account id": run.accounts,
                  "the database": [url, unopenable, folder, UNUSABLE_URL_PASSWORD]}
        shown = [what for what, texts in hidden.items() if any(text in output for text in texts for output in run.outputs)]
        check(not shown, f"the output of a server holds {shown}")
    return True


def scenario_origin(port: int) -> None:
    try:
        BagiControlClient(port=port, timeout=IO_TIMEOUT_SECONDS, origin=EVIL_ORIGIN).connect()
    except HandshakeError as refused:
        check(refused.status == HTTP_FORBIDDEN, f"a foreign Origin got HTTP {refused.status}, not {HTTP_FORBIDDEN}")
    else:
        raise SmokeFailure("a foreign Origin was let in")
    for origin in (GOOD_ORIGIN, None):  # a program sends no Origin and is let in
        human = Human(port, origin)
        human.send({"type": "ping"})
        human.wait_for("pong")
        human.close()


def scenario_environment_port(port: int) -> None:
    check(port != DEFAULT_PORT, f"the server listens on {port}, the default: PORT=0 in its environment was not read")
    human = Human(port)
    human.send({"type": "ping"})
    human.wait_for("pong")
    human.close()


def http_get(port: int, path: str) -> tuple[int, str]:
    """A plain request over a raw socket (no Upgrade): the status of the answer and its text, read to the end of the stream."""
    with socket.create_connection(("127.0.0.1", port), timeout=IO_TIMEOUT_SECONDS) as connection:
        connection.sendall(f"GET {path} HTTP/1.1\r\nHost: localhost\r\n\r\n".encode())
        chunks = []
        while chunk := connection.recv(4096):
            chunks.append(chunk)
    text = b"".join(chunks).decode(errors="replace")
    status_line = text.split("\r\n", 1)[0].split(" ")
    check(len(status_line) >= 2 and status_line[1].isdigit(), f"GET {path} got no HTTP answer: {text!r}")
    return int(status_line[1]), text


def scenario_health(port: int) -> None:
    status, text = http_get(port, HEALTH_PATH)
    check(status == HTTP_OK, f"GET {HEALTH_PATH} got {status}, not {HTTP_OK}: {text!r}")
    check(text.endswith("\r\n\r\nok"), f"the health answer has no body `ok`: {text!r}")
    status, text = http_get(port, "/")
    check(status == HTTP_BAD_REQUEST, f"a plain GET / got {status}, not {HTTP_BAD_REQUEST}: {text!r}")


def scenario_logs(server: RoomServer) -> None:
    try:
        BagiControlClient(port=server.port, timeout=IO_TIMEOUT_SECONDS, origin=EVIL_ORIGIN).connect()
    except HandshakeError:
        pass
    else:
        raise SmokeFailure("a foreign Origin was let in")
    human = Human(server.port)
    human.send({"type": "ping"})
    human.wait_for("pong")

    # The human is still connected, the server still runs: the lines left the server's buffer by themselves
    run_until(lambda: SETTINGS_LINE in server.output() and REFUSED_LINE in server.output(), lambda: time.sleep(STARTUP_POLL_SECONDS),
              "the log of a running server has no settings line or no line of the refused connection")
    interval = f"stats interval {STATS_INTERVAL_MS} ms"
    check(interval in server.output(), f"the settings line does not say '{interval}'\n--- server log ---\n{server.output()}")
    human.close()


def scenario_shutdown(server: RoomServer) -> None:
    human = Human(server.port)
    human.send({"type": "ping"})
    human.wait_for("pong")
    server.terminate()
    # The client reads on: the close frame comes before the end of the stream (a close frame raises ConnectionClosed with its code)
    run_until(lambda: human.closed is not None, human.poll, "the client was not closed after SIGTERM")
    check(human.closed.code == CLOSE_GOING_AWAY, f"the client was closed with {human.closed.code}, not {CLOSE_GOING_AWAY}: {human.closed}")
    check(human.closed.reason == STOPPING_REASON, f"the close frame has no reason {STOPPING_REASON}: {human.closed}")
    # The client has left: the server ends without sitting its grace out
    code = server.wait_for_exit(SHUTDOWN_SECONDS)
    check(code == 0, f"the server exited with {code} after SIGTERM, not 0\n--- server log (tail) ---\n{log_tail(server.log_path)}")
    human.close()


def scenario_probe(server: RoomServer, probe: Path | None) -> None:
    assert probe is not None
    with Probe(probe, server.port) as running:
        code = running.finish(PROBE_LIMIT_SECONDS)
        check(code == 0 and PROBE_OK in running.output(), f"the probe exited with {code}\n--- probe output ---\n{running.output()}")


def scenario_probe_gone(server: RoomServer, probe: Path | None) -> None:
    assert probe is not None
    with Probe(probe, server.port) as running:
        running.wait_for_line(PROBE_FIRST_VIEW)
        server.kill()
        code = running.finish(PROBE_LIMIT_SECONDS)
        check(code != 0 and PROBE_LOST in running.output(), f"the probe exited with {code} after its server was killed, not on the lost connection\n--- probe output ---\n{running.output()}")
        check(PROBE_OK not in running.output(), "the probe reported a finished game although its server was killed")


def scenario_probe_load(server: RoomServer, probe: Path | None) -> None:
    assert probe is not None
    with Probe(probe, server.port, ["--clients", str(PROBE_LOAD_CLIENTS), "--messages", str(PROBE_LOAD_MESSAGES)]) as running:
        code = running.finish(PROBE_LOAD_LIMIT_SECONDS)
        check(code == 0 and PROBE_LOAD_OK in running.output(), f"the load probe exited with {code}\n--- probe output ---\n{running.output()}")


def check_trace(path: Path, who: str, threads: tuple[str, ...], zone: str) -> None:
    """The trace is a file that parses, names the threads, holds the zone and leaves no zone open."""
    check(path.is_file() and path.stat().st_size > 0, f"the {who} wrote no trace to {path}")
    try:
        summary = summarize(*load_trace(str(path)))
    except (OSError, ValueError, KeyError) as error:
        raise SmokeFailure(f"the trace of the {who} does not parse: {error}") from None
    known = set(summary["threads"].values())
    for thread in threads:
        check(thread in known, f"the trace of the {who} has no thread '{thread}' (it has {sorted(known)})")
    zones = {entry["name"]: entry for entry in summary["zones"]}
    check(zone in zones, f"the trace of the {who} has no zone '{zone}' (it has {sorted(zones)})")
    check(threads[-1] in zones[zone]["threads"], f"the zone '{zone}' of the {who} did not run on '{threads[-1]}': {zones[zone]['threads']}")
    check(summary["unclosedZones"] == 0, f"the trace of the {who} has {summary['unclosedZones']} zones that never end")


def check_refused(code: int, output: str, expected: int, who: str) -> None:
    check(code == expected and PROFILER_REFUSAL in output, f"the {who} answered a build without the profiler with code {code} and:\n{output}")


def run_probe_with_trace(probe: Path, port: int, trace: Path) -> tuple[int, str]:
    with Probe(probe, port, [f"--trace={trace}"]) as running:
        code = running.finish(PROBE_LIMIT_SECONDS)
        return code, running.output()


def scenario_trace(exe: Path, probe: Path | None) -> None:
    """The profiler flags of the server and of the probe: written in a profile build, refused in any other.

    It has no server of the common shape: a refusing server ends before it listens.
    """
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
        server_trace = Path(folder) / "server.json"
        probe_trace = Path(folder) / "probe.json"
        probe_result: tuple[int, str] | None = None
        try:
            with RoomServer(exe, [f"--trace={server_trace}"]) as server:
                scenario_hand(server.port)
                if probe is not None:
                    probe_result = run_probe_with_trace(probe, server.port, probe_trace)
        except ServerExitedEarly as early:
            check_refused(early.code, early.output, SERVER_EXIT_REFUSED, "server")
            if probe is not None:
                # Flags are read before the probe connects: no server is needed for its refusal
                check_refused(*run_probe_with_trace(probe, 1, probe_trace), PROBE_EXIT_USAGE, "probe")
            return
        # Windows ends the server without a signal it could write the trace on
        if sys.platform != "win32":
            check_trace(server_trace, "server", TRACE_SERVER_THREADS, TRACE_SERVER_ZONE)
        else:
            print("trace: server trace skipped (Windows has no SIGTERM)", flush=True)
        if probe_result is not None:
            probe_code, probe_output = probe_result
            check(probe_code == 0, f"the probe with --trace exited with {probe_code}\n--- probe output ---\n{probe_output}")
            check_trace(probe_trace, "probe", (TRACE_PROBE_THREAD,), TRACE_PROBE_ZONE)


def by_port(scenario: Callable[[int], None]) -> Callable[[RoomServer, Path | None], None]:
    return lambda server, _probe: scenario(server.port)


# (name, server arguments, scenario, whether it needs the probe, the server's extra environment)
SCENARIOS: list[tuple[str, list[str], Callable[[RoomServer, Path | None], None], bool, dict[str, str]]] = [
    ("hand", [], by_port(scenario_hand), False, {}),
    ("reconnect", [], by_port(scenario_reconnect), False, {}),
    ("turn-limit", ["--turn-limit-ms", str(TURN_LIMIT_MS)], by_port(scenario_turn_limit), False, {}),
    ("room-turn-limit", ["--min-host-turn-limit-ms", str(MIN_HOST_TURN_LIMIT_MS)], by_port(scenario_room_turn_limit), False, {}),
    ("leaky", [], by_port(scenario_leaky), False, {}),
    ("list", [], by_port(scenario_list), False, {}),
    ("accounts", [], lambda server, _probe: scenario_accounts(server), False, {TICKET_SECRET_VARIABLE: SMOKE_TICKET_SECRET}),
    ("origin", ["--origin", GOOD_ORIGIN], by_port(scenario_origin), False, {}),
    ("environment-port", [], by_port(scenario_environment_port), False, {"PORT": "0"}),
    ("health", [], by_port(scenario_health), False, {}),
    ("logs", ["--origin", GOOD_ORIGIN, "--stats-interval-ms", str(STATS_INTERVAL_MS)], lambda server, _probe: scenario_logs(server), False, {}),
    ("shutdown", ["--shutdown-grace-ms", str(SHUTDOWN_GRACE_MS)], lambda server, _probe: scenario_shutdown(server), False, {}),
    ("probe", [], scenario_probe, True, {}),
    # The probe sends no Origin, and a server that lists only a web page lets a program in
    ("probe-no-origin", ["--origin", GOOD_ORIGIN], scenario_probe, True, {}),
    ("probe-server-gone", ["--computer-delay-ms", str(PROBE_GONE_COMPUTER_DELAY_MS)], scenario_probe_gone, True, {}),
    # A load client sends faster than a person: the per-address limits are what the scenario would otherwise measure
    ("probe-load", ["--max-per-address", "0"], scenario_probe_load, True, {}),
]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", type=Path, help="the BagiRoomServer executable (or --preset)")
    parser.add_argument("--preset", help="the CMake preset that built it: the executable is build/<preset>/bin/BagiRoomServer")
    parser.add_argument("--probe", type=Path, help="the BagiRoomClientProbe executable; without it (or with --preset, when it is not built) the probe scenarios are skipped")
    parser.add_argument("--root", type=Path, help="the repository whose build/ folder --preset means (default: the one holding these tools)")
    args = parser.parse_args()

    if (args.exe is None) == (args.preset is None):
        parser.error("give the executable either as --exe or as --preset")
    exe = args.exe or preset_executable(args.preset, SERVER_NAME, args.root)
    if not exe.is_file():
        print(f"SKIPPED: {exe} does not exist")
        return EXIT_SKIPPED

    probe = args.probe or (preset_executable(args.preset, PROBE_EXE_NAME, args.root) if args.preset else None)
    if probe is not None and not probe.is_file():
        print(f"the probe {probe} does not exist")
        probe = None
    if probe is None:
        print("no probe: the probe scenarios are skipped")

    for name, flags, scenario, needs_probe, environment in SCENARIOS:
        if name == "shutdown" and sys.platform == "win32":
            print(f"{name}: skipped (Windows has no SIGTERM)", flush=True)
            continue
        if needs_probe and probe is None:
            print(f"{name}: skipped (no probe)", flush=True)
            continue
        print(f"{name}: running", flush=True)
        try:
            with RoomServer(exe.resolve(), flags, environment) as server:
                scenario(server, probe.resolve() if probe else None)
        except (SmokeFailure, OSError, ConnectionClosed, HandshakeError, ValueError) as error:
            print(f"FAILED ({name}): {error}")
            return EXIT_FAILED

    print("records: running", flush=True)
    try:
        if not scenario_records(exe.resolve()):
            print("records: skipped (the build has no SQLite)", flush=True)
    except (SmokeFailure, OSError, ConnectionClosed, HandshakeError, ValueError, subprocess.TimeoutExpired) as error:
        print(f"FAILED (records): {error}")
        return EXIT_FAILED

    print("trace: running", flush=True)
    try:
        scenario_trace(exe.resolve(), probe.resolve() if probe else None)
    except (SmokeFailure, OSError, ConnectionClosed, HandshakeError, ValueError) as error:
        print(f"FAILED (trace): {error}")
        return EXIT_FAILED

    print("PASSED")
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
