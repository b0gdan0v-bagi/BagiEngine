#!/usr/bin/env python3
"""Compiles every source of a configured and built tree on its own, each under a time limit, and names those the compiler does not finish
(tools/mobile/CLAUDE.md).

    compile_limit.py --build build/android-release [--limit 120] [--match <substring>] [--jobs <n>]

The commands come from `<build>/compile_commands.json` and run from their `directory` with the output sent to a temporary folder, so the
build is not touched. The precompiled headers they read are the build's own, so the preset is built first. Standard library only.
Exit codes: 0 ok, 1 a source over the limit or a failed compile (named), 2 a bad argument, 77 no compile_commands.json.
"""

from __future__ import annotations

import argparse
import json
import os
import shlex
import signal
import subprocess
import sys
import tempfile
import threading
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from dataclasses import dataclass
from pathlib import Path
from typing import Sequence

DATABASE_NAME = "compile_commands.json"
# Far above what any source takes on a loaded machine, far below a compiler that never ends
DEFAULT_LIMIT_SECONDS = 120.0

EXIT_OK = 0
EXIT_FAIL = 1
EXIT_USAGE = 2
EXIT_SKIP = 77


@dataclass(frozen=True)
class Source:
    file: str
    directory: Path
    arguments: tuple[str, ...]


@dataclass(frozen=True)
class Outcome:
    source: Source
    seconds: float
    slow: bool = False
    error: str | None = None


def split_command(command: str) -> list[str]:
    """The arguments of a `command` string, quoted the way the host's shell reads it."""
    if os.name != "nt":
        return shlex.split(command)
    import ctypes
    from ctypes import wintypes

    parse = ctypes.windll.shell32.CommandLineToArgvW
    parse.argtypes = [wintypes.LPCWSTR, ctypes.POINTER(ctypes.c_int)]
    parse.restype = ctypes.POINTER(wintypes.LPWSTR)
    count = ctypes.c_int()
    words = parse(command, ctypes.byref(count))
    try:
        return [words[i] for i in range(count.value)]
    finally:
        ctypes.windll.kernel32.LocalFree(words)


def read_sources(database: Path) -> list[Source]:
    entries = json.loads(database.read_text(encoding="utf-8"))
    return [Source(entry["file"], Path(entry["directory"]), tuple(entry.get("arguments") or split_command(entry["command"])))
            for entry in entries]


def redirect_output(arguments: Sequence[str], output: Path) -> list[str]:
    redirected = list(arguments)
    named = [i for i, argument in enumerate(redirected[:-1]) if argument == "-o"]
    for i in named:
        redirected[i + 1] = str(output)
    if not named:
        redirected += ["-o", str(output)]
    return redirected


def precompiled_headers(source: Source) -> list[Path]:
    """The files the command reads with `-include-pch`, which CMake passes through `-Xclang`."""
    words = [argument for argument in source.arguments if argument != "-Xclang"]
    return [source.directory / words[i + 1] for i, word in enumerate(words[:-1]) if word == "-include-pch"]


def kill_tree(process: subprocess.Popen) -> None:
    """The compiler driver starts the compiler as a child, which outlives a kill of the driver alone."""
    if os.name == "nt":
        subprocess.run(["taskkill", "/F", "/T", "/PID", str(process.pid)], capture_output=True, check=False)
        return
    try:
        os.killpg(process.pid, signal.SIGKILL)
    except ProcessLookupError:
        pass


class Compilers:
    """The running compilers. Each has a process group of its own, so an interrupt of the script does not reach them by itself."""

    def __init__(self) -> None:
        self._lock = threading.Lock()
        self._running: set[subprocess.Popen] = set()
        self._stopped = False

    def compile(self, source: Source, output: Path, limit: float) -> Outcome:
        log = output.with_suffix(".log")
        started = time.monotonic()
        with log.open("wb") as stream:
            with self._lock:
                if self._stopped:
                    return Outcome(source, 0.0, error="interrupted")
                try:
                    process = subprocess.Popen(redirect_output(source.arguments, output), cwd=source.directory, stdin=subprocess.DEVNULL,
                                               stdout=stream, stderr=stream, start_new_session=True)
                except OSError as error:
                    return Outcome(source, 0.0, error=str(error))
                self._running.add(process)
            try:
                code = process.wait(timeout=limit)
                slow = False
            except subprocess.TimeoutExpired:
                kill_tree(process)
                code = process.wait()
                slow = True
            finally:
                with self._lock:
                    self._running.discard(process)
        seconds = time.monotonic() - started
        error = None if slow or code == 0 else first_error(log.read_text(encoding="utf-8", errors="replace"), code)
        output.unlink(missing_ok=True)
        log.unlink()
        return Outcome(source, seconds, slow, error)

    def stop(self) -> None:
        with self._lock:
            self._stopped = True
            for process in self._running:
                kill_tree(process)


def first_error(log: str, code: int) -> str:
    lines = [line.strip() for line in log.splitlines() if line.strip()]
    errors = [line for line in lines if "error:" in line]
    if errors:
        return errors[0]
    return lines[-1] if lines else f"exit code {code}"


def compile_all(sources: Sequence[Source], limit: float, jobs: int) -> list[Outcome]:
    """Prints each source over the limit and each failed compile as soon as it is known."""
    compilers = Compilers()
    outcomes = []
    with tempfile.TemporaryDirectory(prefix="compile_limit-") as folder, ThreadPoolExecutor(max_workers=jobs) as pool:
        futures = [pool.submit(compilers.compile, source, Path(folder) / f"{i}.o", limit) for i, source in enumerate(sources)]
        try:
            for future in as_completed(futures):
                outcome = future.result()
                if outcome.slow:
                    print(f"over the limit of {limit:g} s: {outcome.source.file}", flush=True)
                elif outcome.error is not None:
                    print(f"failed to compile: {outcome.source.file}: {outcome.error}", flush=True)
                outcomes.append(outcome)
        except KeyboardInterrupt:
            for future in futures:
                future.cancel()
            compilers.stop()
            raise
    return outcomes


def positive(kind):
    def parse(text: str):
        value = kind(text)
        if not value > 0:
            raise argparse.ArgumentTypeError(f"{text} is not above 0")
        return value

    parse.__name__ = kind.__name__
    return parse


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--build", required=True, type=Path, help="a configured and built folder, for example build/android-release")
    parser.add_argument("--limit", type=positive(float), default=DEFAULT_LIMIT_SECONDS, help="seconds each source may take")
    parser.add_argument("--match", default="", help="only the sources whose path holds this text")
    parser.add_argument("--jobs", type=positive(int), default=os.cpu_count() or 1, help="compilers at once (default one per core)")
    args = parser.parse_args(argv)

    database = args.build / DATABASE_NAME
    if not database.is_file():
        print(f"compile_limit: no {database}: configure and build the preset first", file=sys.stderr)
        return EXIT_SKIP
    try:
        sources = [source for source in read_sources(database) if args.match in source.file]
    except (OSError, ValueError, KeyError) as error:
        print(f"compile_limit: {database} cannot be read: {error!r}", file=sys.stderr)
        return EXIT_FAIL
    if not sources:
        print(f"compile_limit: no source of {database} matches '{args.match}'", file=sys.stderr)
        return EXIT_USAGE
    missing = next((header for source in sources for header in precompiled_headers(source) if not header.is_file()), None)
    if missing is not None:
        print(f"compile_limit: no precompiled header {missing}: build the preset first", file=sys.stderr)
        return EXIT_FAIL

    print(f"compile_limit: {len(sources)} sources, {args.limit:g} s each, {args.jobs} at once", flush=True)
    outcomes = compile_all(sources, args.limit, args.jobs)
    slow = sum(outcome.slow for outcome in outcomes)
    failed = sum(outcome.error is not None for outcome in outcomes)
    slowest = max(outcomes, key=lambda outcome: outcome.seconds)
    print(f"compile_limit: {slow} over the limit, {failed} failed to compile; the longest {slowest.seconds:.1f} s: {slowest.source.file}")
    return EXIT_FAIL if slow or failed else EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
