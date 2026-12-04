"""What the runner asks of the OS (`tools/arena/CLAUDE.md`)."""

from __future__ import annotations

import os
import subprocess
import tempfile
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

# On Windows a file another process has open cannot be replaced, and one being replaced may refuse to open: both pass at
# once, so they are tried again for this long.
BUSY_RETRY_SECONDS = 5.0
BUSY_PAUSE_SECONDS = 0.02
# How often a portion in flight is asked about a stop: the stop must take effect within seconds.
POLL_SECONDS = 0.25


@dataclass(frozen=True)
class Finished:
    """A program that has run to its end."""

    returncode: int
    output: bytes
    errors: bytes


def run_portion(argv: list[str], cwd: Path, stop_requested: Callable[[], bool]) -> Finished | None:
    """Runs a portion's program to its end, or kills it and returns None once `stop_requested`, asked every `POLL_SECONDS`,
    says so. However this returns or raises, the program has ended."""
    # Files, not pipes: nothing blocks on a full pipe while the program is only waited for.
    with tempfile.TemporaryFile() as output, tempfile.TemporaryFile() as errors:
        process = subprocess.Popen(argv, cwd=cwd, stdin=subprocess.DEVNULL, stdout=output, stderr=errors)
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
                process.kill()
                process.wait()
        output.seek(0)
        errors.seek(0)
        return Finished(process.returncode, output.read(), errors.read())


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


def write_atomic(path: Path, text: str) -> None:
    """Replaces `path` by `text` in UTF-8 with the line ends as given: a reader sees the old file or the new one, whole."""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    handle, temporary = tempfile.mkstemp(dir=path.parent, prefix=f"{path.name}.", suffix=".tmp")
    try:
        with os.fdopen(handle, "wb") as file:
            file.write(text.encode("utf-8"))
            file.flush()
            os.fsync(file.fileno())
        _while_busy(lambda: os.replace(temporary, path))
    finally:
        Path(temporary).unlink(missing_ok=True)
