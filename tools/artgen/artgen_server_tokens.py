"""
The tokens of the generation service (tools/artgen/server/CLAUDE.md, "Tokens"): a JSON file that holds the SHA-256 of each and never
a token. Standard library only.
"""

import hashlib
import hmac
import json
import os
import re
import secrets
import sys
import tempfile
import time
from dataclasses import asdict, dataclass, replace
from datetime import datetime, timezone
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import artgen_gpu_lock  # noqa: E402

TOKEN_PREFIX = "bagi_art_"
TOKEN_BYTES = 32
ID_BYTES = 6
STORE_VERSION = 1
# `order` orders and sees the orders of its name; `choose` sees and chooses among everyone's and can neither order nor cancel
ORDER = "order"
CHOOSE = "choose"
KINDS = (ORDER, CHOOSE)
FILE_MODE = 0o600
# Windows refuses to rename over a file a reader has open, and the service reads it at every request
REPLACE_ATTEMPTS = 50
REPLACE_WAIT_SECONDS = 0.02
NAME = re.compile(r"[A-Za-z0-9_.-]{1,64}")


class TokenError(Exception):
    """The store cannot be read or changed, or a name is refused. The message never holds a token or a hash."""


@dataclass(frozen=True)
class TokenRecord:
    id: str
    name: str  # whose the orders are: a token issued again under the name has them
    kind: str
    created: str
    revoked: str | None
    sha256: str


def _digest(token):
    return hashlib.sha256(token.encode("utf-8", "surrogatepass")).hexdigest()


def _now():
    return datetime.now(timezone.utc).isoformat(timespec="seconds")


def _parse(data):
    """The records of a store file; anything that is not exactly its shape is a TokenError."""
    try:
        document = json.loads(data)
        if document["version"] != STORE_VERSION:
            raise TokenError("it has a version this code does not read")
        records = [TokenRecord(**entry) for entry in document["tokens"]]
        for record in records:
            texts = (record.id, record.name, record.created, record.sha256)
            if not all(isinstance(text, str) for text in texts) or not isinstance(record.revoked, str | None) \
                    or record.kind not in KINDS or not NAME.fullmatch(record.name) or not record.sha256.isascii():
                raise TokenError("a record holds a value of the wrong kind")
    except (ValueError, KeyError, TypeError, RecursionError) as error:
        raise TokenError(f"it does not parse ({type(error).__name__})") from error
    return records


class TokenStore:
    def __init__(self, path):
        self.path = Path(path)
        self._complaint = ""

    def records(self):
        """Every record, the revoked ones too; a file that is not there is an empty store."""
        try:
            data = self.path.read_bytes()
        except FileNotFoundError:
            return []
        except OSError as error:
            raise TokenError(f"{self.path} cannot be read ({type(error).__name__})") from error
        return _parse(data)

    def issue(self, name, kind=ORDER):
        """A new token of `name` and its record. The token is in the answer and nowhere else."""
        if not NAME.fullmatch(name):
            raise TokenError("a name is 1 to 64 of A-Z a-z 0-9 _ . -")
        if kind not in KINDS:
            raise TokenError(f"a kind is one of: {', '.join(KINDS)}")
        token = TOKEN_PREFIX + secrets.token_urlsafe(TOKEN_BYTES)
        record = TokenRecord(secrets.token_hex(ID_BYTES), name, kind, _now(), None, _digest(token))
        self._change(lambda records: [*records, record])
        return token, record

    def revoke(self, token_id):
        """False when no live token has this id."""
        def revoked(records):
            return [replace(record, revoked=_now()) if record.id == token_id and record.revoked is None else record for record in records]

        return self._change(revoked)

    def verify(self, token):
        """The live record of a token, else None. The file is read at every call, so a revocation holds from the next one; a file
        that cannot be read or does not parse denies everyone."""
        try:
            records = self.records()
        except TokenError as error:
            if str(error) != self._complaint:
                self._complaint = str(error)
                print(f"warning: every token is refused: {self.path}: {error}", file=sys.stderr, flush=True)
            return None
        self._complaint = ""
        wanted = _digest(token)
        found = None
        for record in records:
            if hmac.compare_digest(record.sha256, wanted) and record.revoked is None:
                found = record
        return found

    def _change(self, change):
        """Writes what `change` makes of the records, one command at a time: two that read the same file would lose a token or bring
        a revoked one back. False when it changed nothing."""
        self.path.parent.mkdir(parents=True, exist_ok=True)
        lock = artgen_gpu_lock.FileLock(self.path.with_name(self.path.name + ".lock"))
        lock.acquire()
        try:
            records = self.records()
            changed = change(records)
            if changed == records:
                return False
            self._write(changed)
            return True
        finally:
            lock.release()

    def _write(self, records):
        """Atomically: a reader sees the old file or the new one."""
        document = {"version": STORE_VERSION, "tokens": [asdict(record) for record in records]}
        handle, temporary = tempfile.mkstemp(dir=self.path.parent, prefix=self.path.name + ".", suffix=".tmp")
        try:
            with os.fdopen(handle, "w", encoding="utf-8") as file:
                json.dump(document, file, indent=2)
                file.flush()
                os.fsync(file.fileno())
            os.chmod(temporary, FILE_MODE)
            for attempt in range(1, REPLACE_ATTEMPTS + 1):
                try:
                    os.replace(temporary, self.path)
                    break
                except PermissionError:
                    if attempt == REPLACE_ATTEMPTS:
                        raise
                    time.sleep(REPLACE_WAIT_SECONDS)
        finally:
            Path(temporary).unlink(missing_ok=True)
