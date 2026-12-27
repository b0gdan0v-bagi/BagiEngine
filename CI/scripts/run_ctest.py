#!/usr/bin/env python3
"""Runs `ctest` with a deadline and names the children that would not die.

    python3 CI/scripts/run_ctest.py [--deadline <seconds>] [--root <dir>] -- <ctest arguments>
    python3 CI/scripts/run_ctest.py -- --preset macos-debug

Why: a shard whose child never exits (a process stuck in the kernel in state `UE`, see "Gotchas" of
`.claude/rules/build-project.md`) holds its ctest slot for ever, the test's `TIMEOUT` cannot end it, and a caller's own timeout kills
ctest without a word about the cause.

ctest runs in a session of its own (on Windows a process group of its own), its output passes through. When the deadline passes the
whole process group gets SIGKILL (on Windows `taskkill /T /F` ends the process tree) and the script waits up to `--grace` seconds for
ctest to go; then it scans for stuck processes under `--root` (`stuck_processes.py`, macOS only) and prints
`stuck: <pid> <age> <command>` for each.

Exit code: ctest's own (128 + the signal when a signal killed it); 128 + the signal when this script got SIGTERM, SIGHUP or (Windows)
SIGBREAK, after the group of ctest was killed (a signal the script started with ignored, as SIGHUP under `nohup`, stays ignored);
124 when the deadline passed; 125 when it passed and processes under `--root` are stuck (only a reboot clears them); 2 when ctest
cannot be started or the arguments are wrong. Standard library only.
"""

from __future__ import annotations

import argparse
import contextlib
import os
import signal
import subprocess
import sys
import time
from pathlib import Path
from typing import Callable, List, Optional

import stuck_processes

EXIT_ERROR, EXIT_DEADLINE, EXIT_STUCK = 2, 124, 125
DEFAULT_DEADLINE_SECONDS = 1800
DEFAULT_GRACE_SECONDS = 15
SEPARATOR = "--"
WINDOWS = os.name == "nt"
# A name of its own: the module `subprocess` has this flag only on Windows
CREATE_NEW_PROCESS_GROUP = 0x00000200
WINDOWS_WAIT_SLICE_SECONDS = 0.2
CALLER_SIGNALS = ("SIGTERM", "SIGHUP", "SIGBREAK")


def kill_group(process: subprocess.Popen) -> None:
    if WINDOWS:
        try:
            subprocess.run(["taskkill", "/T", "/F", "/PID", str(process.pid)], stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, check=False)
        except OSError as error:
            print(f"run_ctest: taskkill did not start, only ctest itself is killed: {error}", file=sys.stderr)
            process.kill()
        return
    try:
        os.killpg(process.pid, signal.SIGKILL)
    except ProcessLookupError:
        pass


def wait_within(process: subprocess.Popen, seconds: float) -> int:
    """`process.wait`. On Windows it holds the signal handlers back until it returns, and ctest, in a group of its own, gets no
    Ctrl-C itself: so the wait there is made of slices."""
    if not WINDOWS:
        return process.wait(timeout=seconds)
    until = time.monotonic() + seconds
    while True:
        try:
            return process.wait(timeout=max(0.0, min(WINDOWS_WAIT_SLICE_SECONDS, until - time.monotonic())))
        except subprocess.TimeoutExpired:
            if time.monotonic() >= until:
                raise


def wait_gone(process: subprocess.Popen, seconds: float) -> bool:
    try:
        process.wait(timeout=seconds)
        return True
    except subprocess.TimeoutExpired:
        return False


def default_scan(under: Path) -> List[stuck_processes.Stuck]:
    if sys.platform != "darwin":
        return []
    try:
        return stuck_processes.scan(str(under))
    except (OSError, subprocess.SubprocessError) as error:
        print(f"run_ctest: the scan for stuck processes failed: {error}", file=sys.stderr)
        return []


class Terminated(Exception):
    def __init__(self, signum: int):
        super().__init__(signum)
        self.signum = signum


def raise_terminated(signum, _frame) -> None:
    raise Terminated(signum)


def exit_code_of(code: int) -> int:
    """A child killed by a signal has a negative code; a shell reports it as 128 + signal."""
    return 128 - code if code < 0 else code


def run(ctest: str, ctest_args: List[str], root: Path, deadline: float, grace: float,
        scan: Callable[[Path], List[stuck_processes.Stuck]] = default_scan) -> int:
    # ctest has a group of its own, so a signal to this script would not reach it: what a caller's own timeout sends ends the
    # group the way Ctrl-C does
    numbers = [getattr(signal, name) for name in CALLER_SIGNALS if hasattr(signal, name)]
    previous = {number: signal.signal(number, raise_terminated) for number in numbers if signal.getsignal(number) != signal.SIG_IGN}
    group = {"creationflags": CREATE_NEW_PROCESS_GROUP} if WINDOWS else {"start_new_session": True}
    process = None
    try:
        process = subprocess.Popen([ctest, *ctest_args], cwd=root, **group)
        return exit_code_of(wait_within(process, deadline))
    except OSError as error:
        if process is None:
            print(f"run_ctest: cannot start {ctest}: {error}", file=sys.stderr)
            return EXIT_ERROR
        raise
    except subprocess.TimeoutExpired:
        pass
    except Terminated as signalled:
        if process is not None:
            kill_group(process)
            wait_gone(process, grace)
        # A hangup may have taken the terminal with it: the line is then lost, the exit code must not be
        with contextlib.suppress(OSError):
            print(f"run_ctest: got {signal.Signals(signalled.signum).name}, killed the process group of ctest", file=sys.stderr)
        return 128 + signalled.signum
    except KeyboardInterrupt:
        if process is not None:
            kill_group(process)
            wait_gone(process, grace)
        raise
    finally:
        for number, handler in previous.items():
            signal.signal(number, handler)

    print(f"run_ctest: the deadline of {deadline:g} s passed, killing the process group of ctest", file=sys.stderr)
    kill_group(process)
    if not wait_gone(process, grace):
        print(f"run_ctest: ctest is still there {grace:g} s after it was killed", file=sys.stderr)
    stuck = scan(root)
    for item in stuck:
        print(f"stuck: {stuck_processes.line_of(item)}", file=sys.stderr)
    if stuck:
        print(f"run_ctest: {len(stuck)} process(es) under {root} are stuck in the kernel: only a reboot clears them",
              file=sys.stderr)
    return EXIT_STUCK if stuck else EXIT_DEADLINE


def main(argv: Optional[List[str]] = None, scan: Callable[[Path], List[stuck_processes.Stuck]] = default_scan) -> int:
    argv = list(sys.argv[1:] if argv is None else argv)
    own, ctest_args = (argv[:argv.index(SEPARATOR)], argv[argv.index(SEPARATOR) + 1:]) if SEPARATOR in argv else (argv, [])
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0],
                                     usage="run_ctest.py [--deadline SECONDS] [--root DIR] -- <ctest arguments>")
    parser.add_argument("--deadline", type=float, default=DEFAULT_DEADLINE_SECONDS, help="seconds until ctest is killed")
    parser.add_argument("--root", type=Path, default=Path("."), help="where ctest runs; the scan is limited to it")
    parser.add_argument("--grace", type=float, default=DEFAULT_GRACE_SECONDS, help="seconds to wait for ctest after the kill")
    parser.add_argument("--ctest", default="ctest", help=argparse.SUPPRESS)
    args = parser.parse_args(own)
    if args.deadline <= 0:
        print("run_ctest: --deadline must be positive", file=sys.stderr)
        return EXIT_ERROR
    return run(args.ctest, ctest_args, args.root.resolve(), args.deadline, args.grace, scan)


if __name__ == "__main__":
    sys.exit(main())
