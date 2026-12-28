"""What a full test run asks of the machine it runs on (alltests.py). On macOS only; elsewhere nothing here does anything.
Standard library only, Python 3.10+.
"""

from __future__ import annotations

import contextlib
import os
import platform
import subprocess
import sys
from typing import Callable, Iterator, MutableMapping

MACOS = "Darwin"
PS = "/bin/ps"
TASKPOLICY = "/usr/sbin/taskpolicy"
CAFFEINATE = "/usr/bin/caffeinate"
# <sys/resource.h>; `os` names it only from Python 3.12
PRIO_DARWIN_PROCESS = 4
# The highest scheduling priority (`ps -o pri`) the kernel leaves a process of the background band; an ordinary one is far above it
BACKGROUND_PRIORITY = 4
# `ps` and `taskpolicy` answer at once; one that hangs must not hang the run
CALL_TIMEOUT_S = 30
# A `caffeinate` that has not ended this long after being asked to is killed
HELPER_STOP_TIMEOUT_S = 5
# Set for the one restart, as "<pid> <priority before>": `exec` keeps the pid, so no other process takes it for its own
RESTARTED_VARIABLE = "BAGI_ALLTESTS_RESTARTED"
UNKNOWN = "unknown"


def call(command: list[str]) -> str:
    """The output of a system tool; an OSError says why there is none."""
    try:
        done = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace", check=False, timeout=CALL_TIMEOUT_S)
    except subprocess.TimeoutExpired:
        raise OSError(f"{command[0]} gave no answer within {CALL_TIMEOUT_S} s") from None
    if done.returncode:
        raise OSError(f"{command[0]} failed with exit code {done.returncode}: {done.stderr.strip()}")
    return done.stdout


def read_priority(pid: int) -> int:
    text = call([PS, "-o", "pri=", "-p", str(pid)]).strip()
    try:
        return int(text)
    except ValueError:
        raise OSError(f"{PS} printed no priority: {text!r}") from None


def clear_own_background() -> None:
    """Drop the background state the process holds on itself, which it inherits from its parent."""
    os.setpriority(PRIO_DARWIN_PROCESS, 0, 0)


def clear_outside_background() -> None:
    """Drop the background state set on the process from outside, which the process cannot drop by itself."""
    call([TASKPOLICY, "-B", "-p", str(os.getpid())])


def restart_as_application(command: list[str]) -> None:
    """Replace this process with `command` under the resource policies of an application. The only way out of the band a launchd
    job of `ProcessType` `Background` puts its processes in: they cannot clear it for themselves. Returns only by raising."""
    # A refusal has to show while this process can still go on: after the `exec` it would end the run
    call([TASKPOLICY, "-a", "/usr/bin/true"])
    sys.stdout.flush()
    sys.stderr.flush()
    os.execv(TASKPOLICY, [TASKPOLICY, "-a", *command])


def leave_background_band(command: list[str] | None = None, system: str | None = None,
                          priority: Callable[[int], int] = read_priority, own: Callable[[], None] = clear_own_background,
                          outside: Callable[[], None] = clear_outside_background,
                          restart: Callable[[list[str]], None] = restart_as_application,
                          environ: MutableMapping[str, str] = os.environ, prefix: str = "alltests") -> None:
    """Take this process, and so every process it starts from now on, out of the macOS background band, and print one line, led
    by `prefix:`, with the priority it had and has. `command` runs this process again for the last resort, a restart that keeps
    the pid; without it the process is never replaced. Never raises: a run in the band is slow, not wrong."""
    if (system or platform.system()) != MACOS:
        return
    failures: list[str] = []

    def read() -> str:
        try:
            return str(priority(os.getpid()))
        except OSError as error:
            failures.append(str(error))
            return UNKNOWN

    def left(value: str) -> bool:
        return value != UNKNOWN and int(value) > BACKGROUND_PRIORITY

    def say(before: str, after: str, how: str = "") -> None:
        if left(after):
            end = f"left the background band{how}"
        else:
            end = "whether it left the background band is unknown" if after == UNKNOWN else "still in the background band"
        reasons = f" ({'; '.join(dict.fromkeys(failures))})" if failures else ""
        print(f"{prefix}: priority {before} before, {after} after: {end}{reasons}", flush=True)

    # Taken out of the environment, so the build and the tests do not inherit it
    pid, _, restarted_from = environ.pop(RESTARTED_VARIABLE, "").partition(" ")
    if pid == str(os.getpid()):
        say(restarted_from, read(), " by a restart through taskpolicy -a")
        return
    before = read()
    if left(before):
        print(f"{prefix}: priority {before}, not in the background band", flush=True)
        return
    # Each state keeps the process in the band by itself, nothing tells which a parent left, and each call clears only its own
    for clear in (own, outside):
        try:
            clear()
        except OSError as error:
            failures.append(str(error))
    after = read()
    if not left(after) and command:
        environ[RESTARTED_VARIABLE] = f"{os.getpid()} {before}"
        try:
            restart(command)
            return
        except OSError as error:
            del environ[RESTARTED_VARIABLE]
            failures.append(str(error))
    say(before, after)


@contextlib.contextmanager
def keep_awake(system: str | None = None, spawn: Callable[..., subprocess.Popen] = subprocess.Popen,
               prefix: str = "alltests") -> Iterator[None]:
    """Hold off the idle sleep of a Mac while the block runs, through a `caffeinate` process that lives no longer than the block,
    or than this process when it is killed inside it. A `caffeinate` that cannot be started costs only that: one line led by
    `prefix:`."""
    helper = None
    if (system or platform.system()) == MACOS:
        try:
            # None of this process's streams: a helper that held the caller's pipe would keep its reader waiting for the end
            helper = spawn([CAFFEINATE, "-i", "-w", str(os.getpid())], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL)
        except OSError as error:
            print(f"{prefix}: the Mac is not kept awake: cannot start {CAFFEINATE}: {error}", flush=True)
    try:
        yield
    finally:
        if helper is not None:
            helper.terminate()
            try:
                helper.wait(timeout=HELPER_STOP_TIMEOUT_S)
            except subprocess.TimeoutExpired:
                helper.kill()
                helper.wait()
