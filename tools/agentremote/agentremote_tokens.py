"""The token store of the remote gateway: which bearer token may reach which editor (tools/agentremote/CLAUDE.md, "Tokens"). Standard library only."""

import contextlib
import hashlib
import hmac
import ipaddress
import json
import logging
import os
import secrets
import tempfile
import time
from dataclasses import asdict, dataclass, fields, replace
from datetime import datetime, timezone
from pathlib import Path
from typing import Any, Awaitable, Callable, Iterator

TOKEN_PREFIX = "bagi_"
TOKEN_BYTES = 32
ID_BYTES = 6
MAX_USER_LENGTH = 64
MAX_PORT = 65535
STORE_VERSION = 1
FILE_MODE = 0o600
LOCK_WAIT_S = 5.0
LOCK_POLL_S = 0.02
HEX_DIGITS = frozenset("0123456789abcdef")

LOG = logging.getLogger("agentremote")


class StoreError(Exception):
    """The store cannot be read or changed, or a value of a record is refused. The message never holds a token or a hash."""


@dataclass(frozen=True)
class TokenRecord:
    id: str
    user: str
    host: str | None  # None with `port`: the user's linked tab
    port: int | None
    created: str
    revoked: str | None
    sha256: str


# The gateway takes one of these, plain or async: the token text to its record, or None. The file store below is one; a site puts its accounts here
Verifier = Callable[[str], TokenRecord | None | Awaitable[TokenRecord | None]]


def digest(token: str) -> str:
    return hashlib.sha256(token.encode("utf-8", "surrogatepass")).hexdigest()


def check_editor(host: Any, port: Any) -> None:
    """A token reaches a control endpoint of this machine only, or with neither host nor port the user's linked tab: the gateway must not become a way
    into the network behind it."""
    if host is None and port is None:
        return
    loopback = host == "localhost"
    if isinstance(host, str) and not loopback:
        with contextlib.suppress(ValueError):
            loopback = ipaddress.ip_address(host).is_loopback
    if not loopback:
        raise StoreError(f"the editor's host has to be a loopback address, not {host!r}")
    if type(port) is not int or not 0 < port <= MAX_PORT:
        raise StoreError(f"the editor's port has to be 1 to {MAX_PORT}, not {port!r}")


def check_user(user: Any) -> None:
    if not isinstance(user, str) or not 0 < len(user) <= MAX_USER_LENGTH or not user.isprintable():
        raise StoreError(f"a user name is 1 to {MAX_USER_LENGTH} printable characters")


def parse(data: bytes) -> list[TokenRecord]:
    """The records of a store file; anything that is not exactly its shape is a StoreError."""
    try:
        document = json.loads(data)
        if document["version"] != STORE_VERSION:
            raise StoreError("the store has a version this code does not read")
        records = [TokenRecord(**entry) for entry in document["tokens"]]
    except (ValueError, KeyError, TypeError, RecursionError) as error:
        raise StoreError(f"the store does not parse ({type(error).__name__})") from error
    for record in records:
        texts = [getattr(record, field.name) for field in fields(record) if field.name not in ("host", "port", "revoked")]
        if not all(isinstance(text, str) for text in texts) or not isinstance(record.revoked, str | None):
            raise StoreError("a record of the store holds a value of the wrong kind")
        if len(record.sha256) != hashlib.sha256().digest_size * 2 or not HEX_DIGITS.issuperset(record.sha256):
            raise StoreError("a record of the store holds no SHA-256")
        check_user(record.user)
        check_editor(record.host, record.port)
    return records


def now_text() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="seconds")


class TokenStore:
    """A JSON file of token records. It never holds a token, only its SHA-256."""

    def __init__(self, path: Path) -> None:
        self.path = Path(path)
        self._read_data: bytes | None = None
        self._accepted: list[TokenRecord] = []

    def records(self) -> list[TokenRecord]:
        """Every record, the revoked ones too; a file that is not there is an empty store."""
        try:
            data = self.path.read_bytes()
        except FileNotFoundError:
            return []
        except OSError as error:
            raise StoreError(f"{self.path} cannot be read ({type(error).__name__})") from error
        return parse(data)

    def issue(self, user: str, host: str | None = None, port: int | None = None) -> tuple[str, TokenRecord]:
        """A new token for a user's editor: the endpoint given, or their linked tab. The token is in the answer and nowhere else."""
        check_user(user)
        check_editor(host, port)
        token = TOKEN_PREFIX + secrets.token_urlsafe(TOKEN_BYTES)
        record = TokenRecord(secrets.token_hex(ID_BYTES), user, host, port, now_text(), None, digest(token))
        with self._locked():
            self._write([*self.records(), record])
        return token, record

    def revoke(self, token_id: str) -> bool:
        """False when no live token has this id."""
        with self._locked():
            records = self.records()
            revoked = [replace(record, revoked=now_text()) if record.id == token_id and record.revoked is None else record for record in records]
            if revoked == records:
                return False
            self._write(revoked)
        return True

    def verify(self, token: str) -> TokenRecord | None:
        """The live record of a token. The file is read on every call, so a revocation holds from the next one; a file that does not parse denies everyone."""
        try:
            data = self.path.read_bytes()
        except OSError:
            return None
        if data != self._read_data:
            try:
                self._accepted = parse(data)
            except StoreError as error:
                LOG.error("%s: every token is refused: %s", self.path, error)
                self._accepted = []
            self._read_data = data
        wanted = digest(token)
        found = None
        for record in self._accepted:
            if hmac.compare_digest(record.sha256, wanted) and record.revoked is None:
                found = record
        return found

    @contextlib.contextmanager
    def _locked(self) -> Iterator[None]:
        """One change at a time over processes: two that read the same file would lose a token, or bring a revoked one back."""
        lock = self.path.with_name(self.path.name + ".lock")
        deadline = time.monotonic() + LOCK_WAIT_S
        while True:
            try:
                handle = os.open(lock, os.O_CREAT | os.O_EXCL | os.O_WRONLY, FILE_MODE)
                break
            except FileExistsError as error:
                if time.monotonic() > deadline:
                    raise StoreError(f"{lock} is held by another command; delete it when none is running") from error
                time.sleep(LOCK_POLL_S)
            except OSError as error:
                raise StoreError(f"{lock} cannot be made ({type(error).__name__})") from error
        try:
            yield
        finally:
            os.close(handle)
            lock.unlink(missing_ok=True)

    def _write(self, records: list[TokenRecord]) -> None:
        """Atomically: a reader sees the old file or the new one."""
        document = {"version": STORE_VERSION, "tokens": [asdict(record) for record in records]}
        handle, temporary = tempfile.mkstemp(dir=self.path.parent, prefix=self.path.name + ".", suffix=".tmp")
        try:
            with os.fdopen(handle, "w", encoding="utf-8") as file:
                json.dump(document, file, indent=2)
                file.flush()
                os.fsync(file.fileno())
            os.chmod(temporary, FILE_MODE)
            os.replace(temporary, self.path)
        finally:
            Path(temporary).unlink(missing_ok=True)
