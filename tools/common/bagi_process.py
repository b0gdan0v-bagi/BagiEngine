"""How the engine's Python tools start a process group and kill a tree (`tools/common/CLAUDE.md`). Standard library only.
Every function that differs between systems takes the system's name, so each branch can be tested on any of them."""

from __future__ import annotations

import contextlib
import os
import platform
import signal
import subprocess
from typing import Callable

WINDOWS = "Windows"

# <winbase.h>; `subprocess` names these on Windows only
CREATE_NEW_PROCESS_GROUP = 0x00000200
CREATE_NO_WINDOW = 0x08000000

# For `taskkill` to do its work and for a killed process to end
KILL_SECONDS = 10.0


def group_options(creationflags: int = 0, system: str | None = None) -> dict:
    """What `Popen` needs for a child that `kill_tree` ends with what it started: a group of its own, except on Windows,
    where `taskkill` walks the tree and `creationflags` are what the caller wants of the child."""
    if (system or platform.system()) == WINDOWS:
        return {"creationflags": creationflags}
    return {"start_new_session": True}


def detached_options(system: str | None = None) -> dict:
    """What `Popen` needs for a process that outlives its starter and the terminal it was started from."""
    if (system or platform.system()) == WINDOWS:
        # A console of its own with no window, not DETACHED_PROCESS (no console at all): the venv's python.exe is a launcher
        # that starts the real interpreter as its child, and a console program started with no console to inherit gets a
        # new, visible window
        return {"creationflags": CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP}
    return {"start_new_session": True}


def kill_tree(process: subprocess.Popen, seconds: float = KILL_SECONDS, system: str | None = None,
              run: Callable | None = None, killpg: Callable[[int, int], None] | None = None,
              wait: bool = True) -> Exception | None:
    """Ends `process`, started with `group_options`, with everything it started; on Windows that misses the children of a
    process that has already ended. `process` itself is killed too when the system's means did not end it.

    `seconds` bounds `taskkill` and each wait for `process`, so a process that survives the kill never holds the caller:
    it is left behind, which `process.poll()` tells. `wait` False is for a caller that waits for it itself. Returns why
    the tree could not be killed, None when the system took the order or nothing was left to take it."""
    windows = (system or platform.system()) == WINDOWS
    failure = None
    ended_group = False
    try:
        if windows:
            # By its full path: a bare name is looked up in the current folder first
            taskkill = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32", "taskkill.exe")
            (run or subprocess.run)([taskkill, "/T", "/F", "/PID", str(process.pid)], stdin=subprocess.DEVNULL,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False, timeout=seconds)
        else:
            (killpg or os.killpg)(process.pid, getattr(signal, "SIGKILL", signal.SIGTERM))
    except (OSError, subprocess.TimeoutExpired) as error:
        failure = error
        # macOS refuses a group that holds zombies only. Asked before the kill below, which would hide a real refusal
        ended_group = not windows and isinstance(error, PermissionError) and process.poll() is not None
    if wait and failure is None:
        _wait(process, seconds)
    if process.poll() is None:
        process.kill()
        if wait:
            _wait(process, seconds)
    return None if ended_group or isinstance(failure, ProcessLookupError) else failure


def _wait(process: subprocess.Popen, seconds: float) -> None:
    with contextlib.suppress(subprocess.TimeoutExpired):
        process.wait(seconds)
