"""What the engine's Python tools share about files: a replace that survives a reader, a hash, the removal of a tree
(`tools/common/CLAUDE.md`). Standard library only."""

from __future__ import annotations

import contextlib
import hashlib
import os
import secrets
import shutil
import stat
import sys
import time
from pathlib import Path
from typing import BinaryIO, Callable, Iterator, TypeVar

# On Windows a file another process has open cannot be replaced, and one being replaced may refuse to open: both pass at
# once, so they are tried again for this long.
BUSY_RETRY_SECONDS = 5.0
BUSY_PAUSE_SECONDS = 0.02
HASH_PIECE_BYTES = 1 << 20

_Result = TypeVar("_Result")


def while_busy(action: Callable[[], _Result], seconds: float | None = None) -> _Result:
    """What `action` returns. A `PermissionError` of it is tried again for `seconds` (`BUSY_RETRY_SECONDS` when None), then
    raised."""
    deadline = time.monotonic() + (BUSY_RETRY_SECONDS if seconds is None else seconds)
    while True:
        try:
            return action()
        except PermissionError:
            if time.monotonic() >= deadline:
                raise
            time.sleep(BUSY_PAUSE_SECONDS)


def replace(source: str | os.PathLike, target: str | os.PathLike) -> None:
    """`os.replace` that waits for a target somebody has open, for a `source` somebody else wrote; it stays when this fails."""
    while_busy(lambda: os.replace(source, target))


@contextlib.contextmanager
def open_atomic(path: str | os.PathLike, mode: int | None = None, sync: bool = True) -> Iterator[BinaryIO]:
    """A new binary file to write, which replaces `path` when the block ends without an error: a reader sees the old file or
    the new one, whole. The parent folder is made. `mode` None keeps the mode of an existing `path` and gives a new file
    what the umask allows. `sync` False skips the flush to the disk, so a power cut may leave an empty file."""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    if mode is None:
        mode = _mode_of(path)
    temporary = path.with_name(f"{path.name}.{secrets.token_hex(8)}.tmp")
    # Not `tempfile.mkstemp`: its file is 0600 whatever the umask says
    flags = os.O_WRONLY | os.O_CREAT | os.O_EXCL | getattr(os, "O_BINARY", 0)
    handle = os.open(temporary, flags, 0o666 if mode is None else mode)
    try:
        with os.fdopen(handle, "wb") as file:
            if mode is not None:
                os.chmod(temporary, mode)  # before the first byte, so a private file is never open to others
            yield file
            file.flush()
            if sync:
                os.fsync(file.fileno())
        replace(temporary, path)
    except BaseException:
        _discard(temporary)
        raise


def write_atomic(path: str | os.PathLike, data: bytes | str, mode: int | None = None, sync: bool = True) -> None:
    """Replaces `path` by `data` as `open_atomic` does; text is written in UTF-8 with the line ends as given."""
    with open_atomic(path, mode, sync) as file:
        file.write(data.encode("utf-8") if isinstance(data, str) else data)


def file_sha256(path: str | os.PathLike) -> str:
    """The SHA-256 of the file's bytes, in hex; read in pieces, so the file may be larger than the memory."""
    digest = hashlib.sha256()
    with open(path, "rb") as file:
        while piece := file.read(HASH_PIECE_BYTES):
            digest.update(piece)
    return digest.hexdigest()


def remove_tree(folder: str | os.PathLike) -> None:
    """`shutil.rmtree` that also takes read-only files: git writes its pack files so, and Windows deletes no read-only file.
    What still cannot go (held open by another program) is an `OSError`."""
    if sys.version_info >= (3, 12):
        shutil.rmtree(folder, onexc=_make_writable_and_retry)
    else:
        shutil.rmtree(folder, onerror=_make_writable_and_retry)


def _make_writable_and_retry(function, path, _error) -> None:
    # Only a removal can be tried again with the path alone, and a link's mode is its target's, outside the tree
    if function not in (os.unlink, os.remove, os.rmdir) or os.path.islink(path):
        raise
    os.chmod(path, os.stat(path).st_mode | stat.S_IWRITE)
    function(path)


def _mode_of(path: Path) -> int | None:
    try:
        return stat.S_IMODE(while_busy(path.stat).st_mode)
    except FileNotFoundError:
        return None


def _discard(temporary: Path) -> None:
    """Removes a temporary file as far as the system lets it: the error that brought us here is the one to report."""
    with contextlib.suppress(OSError):
        os.chmod(temporary, stat.S_IREAD | stat.S_IWRITE)  # Windows removes no read-only file
    with contextlib.suppress(OSError):
        while_busy(lambda: temporary.unlink(missing_ok=True))
