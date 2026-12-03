#!/usr/bin/env python3
"""Checks the room server image: builds it, runs it as a platform would and plays against it. Manual (the build takes minutes), not a ctest entry.

    python3 tools/rooms/docker_check.py                      # from the engine root: builds tools/rooms/Dockerfile, runs, checks
    python3 tools/rooms/docker_check.py --image bagi-room-server   # an image that exists: no build
    python3 tools/rooms/docker_check.py --postgres           # the server over a Postgres in a container of its own

The container gets PORT, BAGI_ROOMS_TEST_GAMES (the `cards` game), BAGI_ROOMS_ORIGINS and BAGI_ROOMS_SHUTDOWN_GRACE_MS; its port is published on a free
port of 127.0.0.1. Checks, in order: the listening line for PORT and the settings line in `docker logs`; GET /healthz is 200 `ok`; a foreign Origin
gets 403, the listed one and a program without one get in; a `cards` room is created (`joined`); `docker stop` ends the container with exit code 0 inside
its time and the connected client is closed with 1001 `server_stopping`. The container is always removed; the image stays (the next run builds from cache).
With --postgres the engine's server is checked over a database instead: a network and a `postgres:17-alpine` container with a password drawn for the
run; the contract of the store (an image of BagiRoomStoreCheck, built from the same Dockerfile; --check-image takes one that exists), twice; a hand of
two ticket users, stored and shown; the server restarted: the record is still there; Postgres stopped: a hand is played to the end and `get_record` is
`storage_unavailable`; Postgres back: that match arrives; Postgres hung (paused): the same, and `docker stop` of the server still ends it with exit code
0; no output of the server or the contract holds the password, the ticket secret, a ticket or an account id. The containers, their volumes and the
network are always removed.
Exit code: 0 passed, 1 failed (the message and the tail of the container log), 77 skipped (no docker, or no daemon).
Standard library only, Python 3.10+; the WebSocket client is tools/control/ (through smoke.py's Human).
"""

import argparse
import os
import secrets
import shutil
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path
from types import SimpleNamespace
from typing import Callable

import smoke
from smoke import ConnectionClosed, HandshakeError, Human, SmokeFailure, check

EXIT_PASSED = 0
EXIT_FAILED = 1
EXIT_SKIPPED = 77

ENGINE_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_DOCKERFILE = Path("tools/rooms/Dockerfile")
DEFAULT_TAG = "bagi-room-server-check"
CONTAINER_PORT = 9090  # not the image's 8080: the check proves that PORT is read
GOOD_ORIGIN = "https://a.example"
EVIL_ORIGIN = "https://evil.example"
SHUTDOWN_GRACE_MS = 3000
STOP_TIMEOUT_SECONDS = 10  # docker kills the container after this: an exit code of 137 means the server did not end in time
STARTUP_SECONDS = 30.0
LOG_POLL_SECONDS = 0.2
LOG_TAIL_LINES = 40
STOPPED_LINE = "Room server: stopped"
GAME = "cards"
LOOPBACK = "127.0.0.1"

POSTGRES_IMAGE = "postgres:17-alpine"
POSTGRES_USER = "postgres"  # the user and the database the image makes by itself
DATABASE_HOST = "database"  # the name the database has on the check's network
PASSWORD_BYTES = 16
STORE_CHECK_TARGET = "BagiRoomStoreCheck"
STORE_CHECK_TAG = "bagi-room-store-check"
STORE_CHECK_HOLDS = "every check holds"
RECORDS_POSTGRES = "records postgres"
UNAVAILABLE = "storage_unavailable"
ONE_MATCH_LOST = "stopped with 1 writes not stored"
DATABASE_READY_SECONDS = 60.0
RECORD_ANSWER_SECONDS = 60.0  # over a database that hangs, each request in line before this one waits out its time limit
RECORD_ARRIVAL_SECONDS = 90.0  # above the longest pause between two tries of a match that is not stored
RECORD_POLL_SECONDS = 2.5  # above the refill of a connection's record requests
HUNG_STOP_TIMEOUT_SECONDS = 40  # above the call that runs and the drain of the server's store

# (arguments of docker, whether its output is captured) -> something with returncode, stdout, stderr
Runner = Callable[..., "subprocess.CompletedProcess[str]"]


def run_docker(arguments: list[str], capture: bool = True) -> "subprocess.CompletedProcess[str]":
    """The one place that calls docker (a test passes a fake). Not captured, the output goes to this console (a build runs for minutes)."""
    return subprocess.run(["docker", *arguments], capture_output=capture, text=True, check=False)


def pick_free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as probe:
        probe.bind((LOOPBACK, 0))
        return probe.getsockname()[1]


def container_name() -> str:
    return f"bagi-room-check-{os.getpid()}-{time.time_ns() % 1_000_000}"


def combined_output(result: "subprocess.CompletedProcess[str]") -> str:
    return (result.stdout or "") + (result.stderr or "")


def listening_port(log: str) -> int | None:
    """The port of the server's `BagiRoomServer listening on ws://...` line, or None."""
    match = smoke.LISTENING_PATTERN.search(log)
    return int(match.group(1)) if match else None


class DockerCheck:
    def __init__(self, arguments: argparse.Namespace, runner: Runner = run_docker):
        self.arguments = arguments
        self.docker = runner
        self.name = container_name()
        self.host_port = 0

    def log_tail(self) -> str:
        lines = combined_output(self.docker(["logs", "--tail", str(LOG_TAIL_LINES), self.name])).splitlines()
        return "\n".join(lines[-LOG_TAIL_LINES:])

    def fail(self, message: str) -> SmokeFailure:
        return SmokeFailure(f"{message}\n--- container log (tail) ---\n{self.log_tail()}")

    def build_image(self, tag: str, extra: list[str]) -> str:
        print(f"building {tag} from {self.arguments.dockerfile} (context {self.arguments.context})", flush=True)
        built = self.docker(["build", "-f", str(self.arguments.dockerfile), *extra, "-t", tag, str(self.arguments.context)], capture=False)
        check(built.returncode == 0, f"docker build failed with exit code {built.returncode}")
        return tag

    def build(self) -> str:
        return self.arguments.image or self.build_image(DEFAULT_TAG, [])

    def environment(self) -> dict[str, str]:
        return {
            "PORT": str(CONTAINER_PORT),
            "BAGI_ROOMS_TEST_GAMES": "1",
            "BAGI_ROOMS_ORIGINS": GOOD_ORIGIN,
            "BAGI_ROOMS_SHUTDOWN_GRACE_MS": str(SHUTDOWN_GRACE_MS),
        }

    def network_flags(self) -> list[str]:
        return []

    def server_flags(self) -> list[str]:
        return []

    def start(self, image: str) -> None:
        self.host_port = pick_free_port()
        flags = [item for key, value in self.environment().items() for item in ("-e", f"{key}={value}")]
        publish = f"{LOOPBACK}:{self.host_port}:{CONTAINER_PORT}"
        started = self.docker(["run", "-d", "--name", self.name, *self.network_flags(), "-p", publish, *flags, image, *self.server_flags()])
        check(started.returncode == 0, f"docker run failed: {combined_output(started).strip()}")

    def is_running(self) -> bool:
        return self.docker(["inspect", "-f", "{{.State.Running}}", self.name]).stdout.strip() == "true"

    def wait_for_logs(self, starts: int = 1) -> None:
        """Waits for the listening line of the server's `starts`-th run: the log of a restarted container holds the ones before."""
        deadline = time.monotonic() + STARTUP_SECONDS
        while True:
            log = combined_output(self.docker(["logs", self.name]))
            if len(smoke.LISTENING_PATTERN.findall(log)) >= starts:
                break
            if not self.is_running():
                raise self.fail("the container ended before it printed its listening line")
            if time.monotonic() >= deadline:
                raise self.fail(f"no listening line in {STARTUP_SECONDS} s")
            time.sleep(LOG_POLL_SECONDS)
        check(listening_port(log) == CONTAINER_PORT, f"the server listens on {listening_port(log)}, not on PORT={CONTAINER_PORT}\n{log}")
        check(smoke.SETTINGS_LINE in log, f"the settings line is not in the log\n{log}")
        check(GOOD_ORIGIN in log, f"the settings line does not show BAGI_ROOMS_ORIGINS\n{log}")

    def check_health(self) -> None:
        status, text = smoke.http_get(self.host_port, smoke.HEALTH_PATH)
        check(status == smoke.HTTP_OK, f"GET {smoke.HEALTH_PATH} got {status}, not {smoke.HTTP_OK}: {text!r}")
        check(text.endswith("\r\n\r\nok"), f"the health answer has no body `ok`: {text!r}")

    def check_origins(self) -> None:
        try:
            smoke.BagiControlClient(port=self.host_port, timeout=smoke.IO_TIMEOUT_SECONDS, origin=EVIL_ORIGIN, host=LOOPBACK).connect()
        except HandshakeError as refused:
            check(refused.status == smoke.HTTP_FORBIDDEN, f"a foreign Origin got HTTP {refused.status}, not {smoke.HTTP_FORBIDDEN}")
        else:
            raise SmokeFailure("a foreign Origin was let in")
        for origin in (GOOD_ORIGIN, None):
            human = Human(self.host_port, origin)
            human.send({"type": "ping"})
            human.wait_for("pong")
            human.close()

    def open_room(self) -> Human:
        host = Human(self.host_port)
        host.send({"type": "create_room", "game": GAME, "name": "Host", "options": {}})
        joined = host.wait_for("joined")
        check(bool(joined.get("room")), f"`joined` names no room: {joined}")
        return host

    def stop_and_check(self, host: Human) -> None:
        """docker stop (SIGTERM) in a thread while this one watches the client: it has to be closed with 1001 before the container ends."""
        result = SimpleNamespace(stopped=None)
        started = time.monotonic()
        stopper = threading.Thread(target=lambda: setattr(result, "stopped", self.docker(["stop", "-t", str(STOP_TIMEOUT_SECONDS), self.name])))
        stopper.start()
        while host.closed is None and time.monotonic() - started < STOP_TIMEOUT_SECONDS:
            host.poll(0.05)
        stopper.join()
        elapsed = time.monotonic() - started
        check(host.closed is not None, f"the client was not closed by `docker stop`\n{self.log_tail()}")
        check(host.closed.code == smoke.CLOSE_GOING_AWAY and host.closed.reason == smoke.STOPPING_REASON, f"the client was closed with {host.closed}, not {smoke.CLOSE_GOING_AWAY} {smoke.STOPPING_REASON}")
        host.close()
        check(result.stopped is not None and result.stopped.returncode == 0, f"docker stop failed: {combined_output(result.stopped) if result.stopped else 'did not return'}")
        code = self.docker(["inspect", "-f", "{{.State.ExitCode}}", self.name]).stdout.strip()
        check(code == "0", f"the container ended with exit code {code}, not 0 (137 is a kill after {STOP_TIMEOUT_SECONDS} s)\n{self.log_tail()}")
        check(elapsed < STOP_TIMEOUT_SECONDS, f"the container took {elapsed:.1f} s to stop")
        check(STOPPED_LINE in combined_output(self.docker(["logs", self.name])), f"no `{STOPPED_LINE}` line: the server was not ended by its own shutdown\n{self.log_tail()}")

    def run(self) -> None:
        image = self.build()
        try:
            self.start(image)
            self.wait_for_logs()
            print("listening and settings lines: ok", flush=True)
            self.check_health()
            print("health: ok", flush=True)
            self.check_origins()
            print("origins: ok", flush=True)
            host = self.open_room()
            print("room: ok", flush=True)
            self.stop_and_check(host)
            print("stop: ok", flush=True)
        finally:
            self.docker(["rm", "-f", self.name])


class PostgresCheck(DockerCheck):
    """The server over a real Postgres: the contract of its store, records over a restart, and a database that stops, comes back and hangs."""

    def __init__(self, arguments: argparse.Namespace, runner: Runner = run_docker):
        super().__init__(arguments, runner)
        self.network = f"{self.name}-network"
        self.database = f"{self.name}-database"
        self.store_check = f"{self.name}-store"
        self.password = secrets.token_hex(PASSWORD_BYTES)
        self.url = f"postgres://{POSTGRES_USER}:{self.password}@{DATABASE_HOST}/{POSTGRES_USER}"
        self.records = smoke.RecordsRun()
        self.store_check_outputs: list[str] = []

    def environment(self) -> dict[str, str]:
        return {**super().environment(), smoke.TICKET_SECRET_VARIABLE: smoke.SMOKE_TICKET_SECRET, smoke.DATABASE_VARIABLE: self.url}

    def network_flags(self) -> list[str]:
        return ["--network", self.network]

    def server_flags(self) -> list[str]:
        return ["--computer-delay-ms", "0"]

    def must(self, arguments: list[str], what: str) -> None:
        result = self.docker(arguments)
        check(result.returncode == 0, f"{what} failed: {combined_output(result).strip()}")

    def build_store_check(self) -> str:
        return self.arguments.check_image or self.build_image(STORE_CHECK_TAG, ["--build-arg", f"SERVER_TARGET={STORE_CHECK_TARGET}"])

    def start_database(self) -> None:
        self.must(["network", "create", self.network], "docker network create")
        self.must(["run", "-d", "--name", self.database, "--network", self.network, "--network-alias", DATABASE_HOST,
                   "-e", f"POSTGRES_PASSWORD={self.password}", POSTGRES_IMAGE], "starting Postgres")
        self.wait_for_database()

    def wait_for_database(self) -> None:
        # Asked over TCP: while the image makes a new database, its first server listens on the Unix socket only
        deadline = time.monotonic() + DATABASE_READY_SECONDS
        while self.docker(["exec", self.database, "pg_isready", "-h", LOOPBACK, "-U", POSTGRES_USER]).returncode != 0:
            check(time.monotonic() < deadline, f"Postgres was not ready in {DATABASE_READY_SECONDS} s")
            time.sleep(LOG_POLL_SECONDS)

    def check_contract(self, image: str) -> None:
        for turn in (1, 2):  # the second over a database that holds what the first left
            result = self.docker(["run", "--rm", "--name", self.store_check, "--network", self.network, "-e", f"{smoke.DATABASE_VARIABLE}={self.url}", image])
            output = combined_output(result)
            self.store_check_outputs.append(output)
            check(result.returncode == 0 and STORE_CHECK_HOLDS in output, f"the contract of the store, run {turn}: exit code {result.returncode}\n{output}")

    def ask_record(self, reader: Human) -> dict:
        """The answer to a `get_record` for the first account."""
        taken = len(reader.messages)
        reader.send({"type": "get_record", "game": GAME, "ticket": self.records.ticket(0)})
        smoke.run_until(lambda: len(reader.messages) > taken or reader.closed is not None, reader.poll, "no answer to get_record", RECORD_ANSWER_SECONDS)
        check(len(reader.messages) > taken, f"the connection was closed ({reader.closed}) before it answered get_record")
        return reader.messages[taken]

    def wait_for_record(self, matches: int) -> None:
        """Until the record of the first account counts `matches` (the demo rule's `number`); a storage that is not back yet answers an error."""
        reader = Human(self.host_port)
        deadline = time.monotonic() + RECORD_ARRIVAL_SECONDS
        while True:
            answer = self.ask_record(reader)
            if answer.get("type") == "record" and answer.get("number") == matches:
                break
            check(time.monotonic() < deadline, f"the record did not come to count {matches} in {RECORD_ARRIVAL_SECONDS} s: {answer}")
            time.sleep(RECORD_POLL_SECONDS)
        reader.close()

    def play_without_the_database(self) -> None:
        humans = self.records.play_two_users(self.host_port)
        reader = Human(self.host_port)
        answer = self.ask_record(reader)
        check(answer.get("type") == "error" and answer.get("code") == UNAVAILABLE, f"a record asked for without a database is answered {answer}")
        for human in (*humans, reader):
            human.close()

    def restart_server(self) -> None:
        self.must(["restart", "-t", str(STOP_TIMEOUT_SECONDS), self.name], "restarting the server")
        self.wait_for_logs(starts=2)

    def stop_over_a_hung_database(self) -> None:
        """A database that keeps its connections and answers nothing: the server still ends, and says what it could not store."""
        self.must(["pause", self.database], "pausing Postgres")
        self.play_without_the_database()
        self.must(["stop", "-t", str(HUNG_STOP_TIMEOUT_SECONDS), self.name], "docker stop of the server")
        code = self.docker(["inspect", "-f", "{{.State.ExitCode}}", self.name]).stdout.strip()
        check(code == "0", f"the server ended with exit code {code} over a hung database, not 0 (137 is a kill after {HUNG_STOP_TIMEOUT_SECONDS} s)")
        check(ONE_MATCH_LOST in combined_output(self.docker(["logs", self.name])), f"no `{ONE_MATCH_LOST}` line")

    def check_nothing_secret(self) -> None:
        outputs = [*self.store_check_outputs, combined_output(self.docker(["logs", self.name]))]
        hidden = {"the database password": [self.password], "the ticket secret": [smoke.SMOKE_TICKET_SECRET],
                  "a ticket": self.records.tickets, "an account id": self.records.accounts}
        shown = [what for what, texts in hidden.items() if any(text in output for text in texts for output in outputs)]
        check(not shown, f"the output of a container holds {shown}")

    def run_over_the_database(self, image: str, store_check: str) -> None:
        self.start_database()
        print("postgres: ok", flush=True)
        self.check_contract(store_check)
        print("contract of the store, twice: ok", flush=True)
        self.start(image)
        self.wait_for_logs()
        check(RECORDS_POSTGRES in combined_output(self.docker(["logs", self.name])), f"the settings line does not say `{RECORDS_POSTGRES}`")
        self.records.play_a_hand(self.host_port)
        print("a hand is stored: ok", flush=True)
        self.restart_server()
        self.wait_for_record(1)
        print("the record after a restart: ok", flush=True)
        self.must(["stop", self.database], "stopping Postgres")
        self.play_without_the_database()
        self.must(["start", self.database], "starting Postgres again")
        self.wait_for_database()
        self.wait_for_record(2)
        print("a database that stopped and came back: ok", flush=True)
        self.stop_over_a_hung_database()
        print("a database that hangs: ok", flush=True)
        self.check_nothing_secret()
        print("nothing secret in the output: ok", flush=True)

    def run(self) -> None:
        image = self.build()
        store_check = self.build_store_check()
        try:
            self.run_over_the_database(image, store_check)
        except SmokeFailure as failure:
            raise self.fail(str(failure)) from None
        finally:
            for name in (self.name, self.store_check, self.database):
                self.docker(["rm", "-f", "-v", name])  # -v: the database image declares a volume for its data
            self.docker(["network", "rm", self.network])


def parse_arguments(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--image", help="an image that exists (no build); default: build tools/rooms/Dockerfile")
    parser.add_argument("--context", type=Path, default=ENGINE_ROOT, help="the build context (default: the engine root; a game's root with --dockerfile)")
    parser.add_argument("--dockerfile", type=Path, default=None, help="default: tools/rooms/Dockerfile of the context")
    parser.add_argument("--postgres", action="store_true", help="check the engine's server over a Postgres container: the store and the records")
    parser.add_argument("--check-image", help="with --postgres, an image of BagiRoomStoreCheck that exists (no build)")
    arguments = parser.parse_args(argv)
    if arguments.dockerfile is None:
        arguments.dockerfile = arguments.context / DEFAULT_DOCKERFILE
    return arguments


def run(argv: list[str], runner: Runner = run_docker, which: Callable[[str], str | None] = shutil.which) -> int:
    arguments = parse_arguments(argv)
    if which("docker") is None:
        print("SKIPPED: docker is not installed")
        return EXIT_SKIPPED
    try:
        daemon = runner(["info"])
    except OSError as error:
        print(f"SKIPPED: docker cannot be started: {error}")
        return EXIT_SKIPPED
    if daemon.returncode != 0:
        print("SKIPPED: the docker daemon does not answer")
        return EXIT_SKIPPED
    try:
        (PostgresCheck if arguments.postgres else DockerCheck)(arguments, runner).run()
    except (SmokeFailure, OSError, ConnectionClosed, HandshakeError, ValueError) as error:
        print(f"FAILED: {error}")
        return EXIT_FAILED
    print("PASSED")
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(run(sys.argv[1:]))
