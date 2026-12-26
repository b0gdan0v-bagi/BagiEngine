"""
An exclusive lock on a file that works across processes, and the one the art jobs of a machine share so that only one of them uses
the GPU at a time (tools/artgen/ci/CLAUDE.md, "The pipeline"). Standard library only.

The operating system holds the lock for one open handle and drops it when the process dies, however it dies: a killed job leaves a
file behind and nothing to clean. The GPU's file is in the user's home, not under `BAGI_CI_HOME`, which a caller may move per job;
`BAGI_GPU_LOCK` names another one (two users of one machine must get the same).
"""

import errno
import os
import time
from pathlib import Path

if os.name == "nt":
    import msvcrt
else:
    import fcntl

GPU_LOCK_ENV = "BAGI_GPU_LOCK"
GPU_LOCK_NAME = ".bagi-gpu.lock"
POLL_SECONDS = 0.5


def gpu_lock_path():
    return Path(os.environ.get(GPU_LOCK_ENV) or Path.home() / GPU_LOCK_NAME)


def _lock(handle):
    """True when `handle` now holds the file, False when another handle does; any other failure is an OSError."""
    if os.name == "nt":
        try:
            msvcrt.locking(handle, msvcrt.LK_NBLCK, 1)  # one byte at the position, which stays at 0; it need not exist
        except OSError as error:
            if error.errno not in (errno.EACCES, errno.EDEADLK):
                raise
            return False
    else:
        try:
            fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            return False
    return True


class FileLock:
    """The lock of the file `path`, made when missing and never removed. Two objects exclude each other also within one process."""

    def __init__(self, path):
        self.path = Path(path)
        self._handle = None

    def try_acquire(self):
        """True when the lock is held by this object now; never waits. OSError when the file cannot be opened or locked at all."""
        if self._handle is not None:
            return True
        self.path.parent.mkdir(parents=True, exist_ok=True)
        handle = os.open(self.path, os.O_RDWR | os.O_CREAT, 0o666)  # not inheritable: a child that outlives us must not keep it
        try:
            if not _lock(handle):
                os.close(handle)
                return False
        except BaseException:
            os.close(handle)
            raise
        self._handle = handle
        return True

    def acquire(self, cancel=None, on_wait=None, poll_s=POLL_SECONDS):
        """Waits until the lock is held: True, or False once `cancel` (anything with `is_set()`) is set, also when the lock is free.
        `on_wait()` is called once, when the lock is found held."""
        waiting = False
        while cancel is None or not cancel.is_set():
            if self.try_acquire():
                return True
            if not waiting:
                waiting = True
                if on_wait:
                    on_wait()
            time.sleep(poll_s)
        return False

    def release(self):
        """Harmless when nothing is held."""
        handle, self._handle = self._handle, None
        if handle is None:
            return
        try:
            if os.name == "nt":
                msvcrt.locking(handle, msvcrt.LK_UNLCK, 1)  # a close alone unlocks only when Windows gets round to it
        finally:
            os.close(handle)


def is_held(path):
    """True when another handle holds the lock of `path` right now. The probe holds a free lock for an instant, so a waiter may find it
    held once and try again."""
    lock = FileLock(path)
    if not lock.try_acquire():
        return True
    lock.release()
    return False
