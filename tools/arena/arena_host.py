"""What the runner asks of the OS (`tools/arena/CLAUDE.md`, "What a run does to the machine"). Every function that differs
between systems takes the system's name and its calls, so each branch can be tested on any of them."""

from __future__ import annotations

import contextlib
import ctypes
import functools
import importlib.util
import io
import os
import platform
import signal
import subprocess
import sys
import tempfile
import time
from dataclasses import dataclass
from pathlib import Path
from typing import BinaryIO, Callable, Iterator

WINDOWS = "Windows"
MACOS = "Darwin"

# On Windows a file another process has open cannot be replaced, and one being replaced may refuse to open: both pass at
# once, so they are tried again for this long.
BUSY_RETRY_SECONDS = 5.0
BUSY_PAUSE_SECONDS = 0.02
# How often a portion in flight is asked about a stop: the stop must take effect within seconds.
POLL_SECONDS = 0.25
# A probe of a lock holds it for a moment, so one refusal does not say that its owner lives.
PROBE_ATTEMPTS = 3
PROBE_PAUSE_SECONDS = 0.01
# A tree that was asked to end and has not by then loses at least its first process.
KILL_SECONDS = 10.0

# <winbase.h>; `subprocess` names these on Windows only
CREATE_NEW_PROCESS_GROUP = 0x00000200
NORMAL_PRIORITY_CLASS = 0x00000020
BELOW_NORMAL_PRIORITY_CLASS = 0x00004000
CREATE_BREAKAWAY_FROM_JOB = 0x01000000
CREATE_NO_WINDOW = 0x08000000
ES_SYSTEM_REQUIRED = 0x00000001
ES_CONTINUOUS = 0x80000000
# What a process on the other systems adds to its niceness
NICE_STEP = 10
# Left to the owner of the PC by a run that was not told how many threads to take
THREADS_LEFT_FREE = 2

LOG_PREFIX = "arena"
PS = "/bin/ps"
# The engine's helpers for a Mac; a run has a copy of the file beside its copy of the runner
ALLTESTS_HOST = Path(__file__).resolve().parent.parent / "alltests" / "alltests_host.py"


def _system(name: str | None) -> str:
    return name or platform.system()


@functools.lru_cache(maxsize=None)
def _alltests_host():
    spec = importlib.util.spec_from_file_location("arena_alltests_host", ALLTESTS_HOST)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


@contextlib.contextmanager
def _printed_into(log: Callable[[str], None]) -> Iterator[None]:
    """Passes what the block prints to `log`: those helpers print, and a worker has no output anybody reads."""
    printed = io.StringIO()
    try:
        with contextlib.redirect_stdout(printed):
            yield
    finally:
        for line in printed.getvalue().splitlines():
            log(line)


# Locks

if os.name == "nt":
    import msvcrt

    def _lock_file(handle: int) -> None:
        msvcrt.locking(handle, msvcrt.LK_NBLCK, 1)

    def _unlock_file(handle: int) -> None:
        os.lseek(handle, 0, os.SEEK_SET)
        msvcrt.locking(handle, msvcrt.LK_UNLCK, 1)
else:
    import fcntl

    def _lock_file(handle: int) -> None:
        fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)

    def _unlock_file(handle: int) -> None:
        fcntl.flock(handle, fcntl.LOCK_UN)


class FileLock:
    """A lock on a file until it is released or its process ends, however it ends. The file holds no data: on Windows
    nobody else could read what is locked."""

    def __init__(self, path: Path):
        self.path = Path(path)
        self._handle: int | None = None

    def take(self, wait: float = 0.0) -> bool:
        """Takes the lock, trying again for `wait` seconds; false when another holder keeps it that long."""
        if self._handle is not None:
            return True
        self.path.parent.mkdir(parents=True, exist_ok=True)
        handle = os.open(self.path, os.O_RDWR | os.O_CREAT, 0o666)
        deadline = time.monotonic() + wait
        while True:
            try:
                _lock_file(handle)
            except OSError:
                if time.monotonic() >= deadline:
                    os.close(handle)
                    return False
                time.sleep(BUSY_PAUSE_SECONDS)
            else:
                self._handle = handle
                return True

    def release(self) -> None:
        if self._handle is None:
            return
        try:
            _unlock_file(self._handle)
        finally:
            os.close(self._handle)
            self._handle = None

    def __enter__(self) -> FileLock:
        return self

    def __exit__(self, *error) -> None:
        self.release()


def is_held(path: Path) -> bool:
    """Whether somebody holds the lock `path`. Writes nothing; a file that is not there is held by nobody."""
    try:
        handle = os.open(path, os.O_RDWR)
    except FileNotFoundError:
        return False
    try:
        for attempt in range(PROBE_ATTEMPTS):
            if attempt:
                time.sleep(PROBE_PAUSE_SECONDS)
            try:
                _lock_file(handle)
            except OSError:
                continue
            _unlock_file(handle)
            return False
        return True
    finally:
        os.close(handle)


# Processes


def start_detached(argv: list[str], cwd: Path, log: Path, system: str | None = None,
                   spawn: Callable[..., subprocess.Popen] = subprocess.Popen) -> subprocess.Popen:
    """Starts a process that outlives its starter and the terminal it was started from, on Windows at the normal priority
    whatever the starter's: a busy PC may take very long to start a process of a low one, so it calls `lower_priority`
    once it is up. It inherits no stream of the starter, so one that reads the starter's output gets its end when the
    starter ends; what it writes to stderr goes to `log`."""
    log = Path(log)
    with log.open("ab") as errors:
        streams = {"cwd": cwd, "stdin": subprocess.DEVNULL, "stdout": subprocess.DEVNULL, "stderr": errors}
        if _system(system) != WINDOWS:
            return spawn(argv, start_new_session=True, **streams)
        flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | NORMAL_PRIORITY_CLASS
        try:
            # Out of the job of whoever starts it, which may end everything in it
            return spawn(argv, creationflags=flags | CREATE_BREAKAWAY_FROM_JOB, **streams)
        except PermissionError:  # the job does not let go
            return spawn(argv, creationflags=flags, **streams)


def append_errors(log: Path) -> None:
    """Makes this process's stderr append to `log` in UTF-8. On Windows the stream `start_detached` passes on writes at a
    position of its own, over the lines others have added since."""
    with Path(log).open("ab") as file:
        os.dup2(file.fileno(), sys.stderr.fileno())
    sys.stderr.reconfigure(encoding="utf-8", errors="backslashreplace")


def portion_options(system: str | None = None) -> dict:
    """What `Popen` of a portion's program needs: no window and a low priority on Windows, elsewhere a group of its own,
    which is what `kill_tree` ends."""
    if _system(system) == WINDOWS:
        return {"creationflags": CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS}
    return {"start_new_session": True}


def kill_tree(process: subprocess.Popen, system: str | None = None, run: Callable = subprocess.run,
              killpg: Callable[[int, int], None] | None = None) -> None:
    """Ends `process`, started with `portion_options`, with everything it started, and waits for it."""
    try:
        if _system(system) == WINDOWS:
            # By its full path: a bare name is looked up in the current folder first
            taskkill = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32", "taskkill.exe")
            run([taskkill, "/T", "/F", "/PID", str(process.pid)], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL, check=False, timeout=KILL_SECONDS)
        else:
            (killpg or os.killpg)(process.pid, getattr(signal, "SIGKILL", signal.SIGTERM))
        process.wait(KILL_SECONDS)
    except (OSError, subprocess.TimeoutExpired):
        pass
    if process.poll() is None:
        process.kill()
        process.wait()


@dataclass(frozen=True)
class Finished:
    """A program that has run to its end."""

    returncode: int
    output: bytes
    errors: bytes


def run_portion(argv: list[str], cwd: Path, stop_requested: Callable[[], bool]) -> Finished | None:
    """Runs a portion's program to its end, or kills it with what it started and returns None once `stop_requested`, asked
    every `POLL_SECONDS`, says so. However this returns or raises, the program has ended."""
    # Files, not pipes: nothing blocks on a full pipe while the program is only waited for.
    with tempfile.TemporaryFile() as output, tempfile.TemporaryFile() as errors:
        process = subprocess.Popen(argv, cwd=cwd, stdin=subprocess.DEVNULL, stdout=output, stderr=errors, **portion_options())
        try:
            while True:
                try:
                    process.wait(POLL_SECONDS)
                    break
                except subprocess.TimeoutExpired:
                    if stop_requested():
                        return None
        finally:
            if process.poll() is None:
                kill_tree(process)
        output.seek(0)
        errors.seek(0)
        return Finished(process.returncode, output.read(), errors.read())


# The machine


def default_threads(processors: Callable[[], int | None] = os.cpu_count) -> int:
    return max(1, (processors() or 1) - THREADS_LEFT_FREE)


def leave_background_band(command: list[str], log: Callable[[str], None], system: str | None = None, **calls) -> None:
    """Takes this process out of the macOS background band, which what starts it may have put it in; elsewhere nothing.
    `command` starts this process again for the last resort, which replaces it and keeps its pid, so it holds no lock
    yet. `calls` are those of `alltests_host.leave_background_band`."""
    if _system(system) != MACOS:
        return
    with _printed_into(log):
        _alltests_host().leave_background_band(command, MACOS, prefix=LOG_PREFIX, **calls)


def _set_priority_class(priority: int) -> None:
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.GetCurrentProcess.restype = ctypes.c_void_p
    kernel32.SetPriorityClass.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
    if not kernel32.SetPriorityClass(kernel32.GetCurrentProcess(), priority):
        raise ctypes.WinError(ctypes.get_last_error())


def lower_priority(log: Callable[[str], None], system: str | None = None, nice: Callable[[int], int] | None = None,
                   set_class: Callable[[int], None] = _set_priority_class) -> None:
    """Gives the PC's other work the way, for this process and what it starts from now on."""
    try:
        if _system(system) == WINDOWS:
            set_class(BELOW_NORMAL_PRIORITY_CLASS)
        else:
            (nice or os.nice)(NICE_STEP)
    except OSError as error:
        log(f"{LOG_PREFIX}: the priority stays as it was: {error}")


def _set_execution_state(flags: int) -> int:
    set_state = ctypes.WinDLL("kernel32").SetThreadExecutionState
    set_state.argtypes, set_state.restype = [ctypes.c_uint32], ctypes.c_uint32
    return set_state(flags)


@contextlib.contextmanager
def keep_awake(log: Callable[[str], None], system: str | None = None, set_state: Callable[[int], int] = _set_execution_state,
               spawn: Callable[..., subprocess.Popen] = subprocess.Popen) -> Iterator[None]:
    """Holds off the idle sleep of the PC while the block runs; a failure costs a line of `log`. Enter and leave it on one
    thread: Windows keeps the request per thread."""
    system = _system(system)
    with contextlib.ExitStack() as held:
        if system == WINDOWS:
            try:
                if set_state(ES_CONTINUOUS | ES_SYSTEM_REQUIRED):
                    held.callback(set_state, ES_CONTINUOUS)
                else:
                    log(f"{LOG_PREFIX}: the PC is not kept awake: Windows refused")
            except OSError as error:
                log(f"{LOG_PREFIX}: the PC is not kept awake: {error}")
        elif system == MACOS:
            with _printed_into(log):
                held.enter_context(_alltests_host().keep_awake(MACOS, spawn, prefix=LOG_PREFIX))
        yield


def _system_times() -> tuple[int, int, int]:
    """The idle, kernel and user time of all processors since the boot; the kernel's includes the idle one."""
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    idle, kernel, user = ctypes.c_uint64(), ctypes.c_uint64(), ctypes.c_uint64()
    if not kernel32.GetSystemTimes(ctypes.byref(idle), ctypes.byref(kernel), ctypes.byref(user)):
        raise ctypes.WinError(ctypes.get_last_error())
    return idle.value, kernel.value, user.value


class CpuLoad:
    """The load of the whole PC. On Windows it is that between a sample and the one before it."""

    def __init__(self, system: str | None = None, times: Callable[[], tuple[int, int, int]] = _system_times,
                 call: Callable[[list[str]], str] | None = None, processors: Callable[[], int | None] = os.cpu_count):
        self._system = _system(system)
        self._times = times
        self._call = call
        self._processors = processors
        self._before: tuple[int, int] | None = None

    def sample(self) -> float | None:
        """Percent, 0 .. 100, or None when it is not known."""
        try:
            if self._system == WINDOWS:
                idle, kernel, user = self._times()
                before, self._before = self._before, (idle, kernel + user)
                if before is None or kernel + user <= before[1]:
                    return None
                total = kernel + user - before[1]
                percent = 100.0 * (total - (idle - before[0])) / total
            elif self._system == MACOS:
                call = self._call or _alltests_host().call
                shares = call([PS, "-A", "-o", "%cpu="]).split()
                if not shares:
                    return None
                percent = sum(float(share.replace(",", ".")) for share in shares) / (self._processors() or 1)
            else:
                return None
        except (OSError, ValueError):
            return None
        return min(100.0, max(0.0, percent))


# Files


def _while_busy(action):
    deadline = time.monotonic() + BUSY_RETRY_SECONDS
    while True:
        try:
            return action()
        except PermissionError:
            if time.monotonic() >= deadline:
                raise
            time.sleep(BUSY_PAUSE_SECONDS)


def read_text(path: Path) -> str:
    """The UTF-8 text of a file that another process may be replacing."""
    return _while_busy(lambda: Path(path).read_text(encoding="utf-8"))


def read_head(path: Path, size: int = -1) -> bytes:
    """The first `size` bytes, or all, of a file that another process may be replacing."""

    def read() -> bytes:
        with Path(path).open("rb") as file:
            return file.read(size)

    return _while_busy(read)


def read_tail(path: Path, size: int) -> tuple[bytes, bool]:
    """The last `size` bytes of a file, and whether that is all of it."""

    def read() -> tuple[bytes, bool]:
        with Path(path).open("rb") as file:
            start = max(0, file.seek(0, os.SEEK_END) - size)
            file.seek(start)
            return file.read(size), start == 0

    return _while_busy(read)


@contextlib.contextmanager
def open_atomic(path: Path) -> Iterator[BinaryIO]:
    """A new file to write, which replaces `path` when the block ends without an error: a reader sees the old file or the new
    one, whole."""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    handle, temporary = tempfile.mkstemp(dir=path.parent, prefix=f"{path.name}.", suffix=".tmp")
    try:
        with os.fdopen(handle, "wb") as file:
            yield file
            file.flush()
            os.fsync(file.fileno())
        _while_busy(lambda: os.replace(temporary, path))
    finally:
        Path(temporary).unlink(missing_ok=True)


def write_atomic(path: Path, text: str) -> None:
    """Replaces `path` by `text` in UTF-8 with the line ends as given, as `open_atomic` does."""
    with open_atomic(path) as file:
        file.write(text.encode("utf-8"))
