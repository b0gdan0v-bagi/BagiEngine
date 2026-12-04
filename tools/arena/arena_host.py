"""What the runner asks of the OS (`tools/arena/CLAUDE.md`)."""

from __future__ import annotations

import os
import tempfile
import time
from pathlib import Path

# On Windows a file another process has open cannot be replaced, and one being replaced may refuse to open: both pass at
# once, so they are tried again for this long.
BUSY_RETRY_SECONDS = 5.0
BUSY_PAUSE_SECONDS = 0.02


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
