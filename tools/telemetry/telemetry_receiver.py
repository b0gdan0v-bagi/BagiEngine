"""The reading side of the receiver of Telemetry and its local mirror. The three reading calls and what a piece is:
`src/Modules/BECore/Telemetry/RECEIVER.md`. Standard library only.

Everything the receiver answers is untrusted: a stream id and an index are checked before they name a file, a body is read up to a
bound, and no text of the server goes into a message. The collect token goes into one header to one address and nowhere else: a
redirect is an error, never followed."""

import http.client
import json
import os
import re
import shutil
import sys
import tempfile
import time
import urllib.parse
from dataclasses import dataclass, field
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "common"))
from bagi_files import replace  # noqa: E402

STREAM_PATTERN = re.compile(r"[0-9a-f]{32}")
MAX_INDEX = 2**32 - 1
SUFFIXES = {"application/x-ndjson": ".jsonl", "application/octet-stream": ".bin", "application/json": ".json"}
PIECE_NAME = re.compile(r"(0|[1-9][0-9]{0,9})\.(?:jsonl|bin|json)")
# The limit of a post (RECEIVER.md)
MAX_PIECE_BYTES = 1024 * 1024
MAX_LISTING_BYTES = 16 * 1024 * 1024
# A receiver that is down is not asked for every piece it listed
MAX_FAILURES_IN_A_ROW = 5
SOCKET_TIMEOUT_SECONDS = 30
# One request as a whole: a body that trickles in passes every socket timeout
REQUEST_SECONDS = 120
READ_BYTES = 64 * 1024
LOOPBACK_HOSTS = ("127.0.0.1", "localhost", "::1")

# A folder is a mirror only with this file, which holds the address it mirrors: nothing is removed anywhere else
MARKER = ".bagi-telemetry-mirror"
STREAMS_FOLDER = "streams"
REPORT_FOLDER = "report"
TEMP_PREFIX = ".piece-"
# What a folder may hold and still count as empty
IGNORED_IN_EMPTY = (".DS_Store",)
MAX_NAME_CHARS = 100


class SettingsError(Exception):
    """The run cannot start as it was asked: the address, the token or the mirror folder."""


class ReceiverError(Exception):
    """The receiver cannot be read; the message holds no token and no text of the server."""


class PieceError(ReceiverError):
    """The receiver answered for a piece with what cannot be kept."""


@dataclass(frozen=True)
class Address:
    scheme: str
    host: str
    port: int | None
    path: str  # no trailing slash

    @property
    def url(self) -> str:
        host = f"[{self.host}]" if ":" in self.host else self.host
        port = "" if self.port is None else f":{self.port}"
        return f"{self.scheme}://{host}{port}{self.path}"

    @property
    def mirror_name(self) -> str:
        text = f"{self.host}-{self.port or ''}{self.path}".lower()
        return re.sub(r"[^a-z0-9.]+", "-", text).strip("-.")[:MAX_NAME_CHARS] or "receiver"


def parse_address(url: str) -> Address:
    """`https`, or `http` to the loopback. The message of a refusal never repeats the address: it may hold a secret."""
    try:
        parts = urllib.parse.urlsplit(url)
        port = parts.port
    except ValueError:
        raise SettingsError("the receiver's address is not a URL") from None
    if parts.username is not None or parts.password is not None or parts.query or parts.fragment:
        raise SettingsError("the receiver's address has no user, query or fragment: the token has its own variable")
    if not parts.hostname or not re.fullmatch(r"[!-~]+", url):
        raise SettingsError("the receiver's address is not a URL")
    if parts.scheme != "https" and not (parts.scheme == "http" and parts.hostname in LOOPBACK_HOSTS):
        raise SettingsError("the receiver's address must be https (plain http only to this machine)")
    return Address(parts.scheme, parts.hostname, port, parts.path.rstrip("/"))


@dataclass
class Listing:
    streams: dict[str, set[int]] = field(default_factory=dict)
    damaged: int = 0  # entries and indexes that were not taken; nothing is removed by a listing that has any


def parse_listing(body: bytes) -> Listing:
    try:
        document = json.loads(body)
    except (ValueError, RecursionError):
        raise ReceiverError("the listing is not JSON") from None
    entries = document.get("streams") if isinstance(document, dict) else None
    if not isinstance(entries, list):
        raise ReceiverError("the listing has no list of streams")
    listing = Listing()
    for entry in entries:
        stream = entry.get("id") if isinstance(entry, dict) else None
        pieces = entry.get("pieces") if isinstance(entry, dict) else None
        if not isinstance(stream, str) or not STREAM_PATTERN.fullmatch(stream) or not isinstance(pieces, list):
            listing.damaged += 1
            continue
        indexes = listing.streams.setdefault(stream, set())
        for index in pieces:
            # A bool is an int to Python
            if type(index) is int and 0 <= index <= MAX_INDEX:
                indexes.add(index)
            else:
                listing.damaged += 1
    return listing


class Receiver:
    def __init__(self, address: Address, token: str):
        self.address = address
        self._token = token

    def listing(self) -> Listing:
        status, _, body = self._get("/", MAX_LISTING_BYTES, "the listing")
        if status != http.HTTPStatus.OK:
            raise ReceiverError(_status_message("the listing", status))
        return parse_listing(body)

    def piece(self, stream: str, index: int) -> tuple[bytes, str] | None:
        """The bytes of a piece and the suffix of its `Content-Type`; None when the receiver no longer holds it."""
        what = f"piece {index} of stream {stream}"
        status, content_type, body = self._get(f"/{stream}/{index}", MAX_PIECE_BYTES, what)
        if status == http.HTTPStatus.NOT_FOUND:
            return None
        if status != http.HTTPStatus.OK:
            raise ReceiverError(_status_message(what, status))
        suffix = SUFFIXES.get(content_type)
        if suffix is None:
            raise PieceError(f"{what}: a Content-Type that no piece has")
        return body, suffix

    def _get(self, path: str, limit: int, what: str) -> tuple[int, str, bytes]:
        connection_type = http.client.HTTPSConnection if self.address.scheme == "https" else http.client.HTTPConnection
        connection = connection_type(self.address.host, self.address.port, timeout=SOCKET_TIMEOUT_SECONDS)
        deadline = time.monotonic() + REQUEST_SECONDS
        try:
            connection.request("GET", self.address.path + path, headers={"Authorization": f"Bearer {self._token}"})
            response = connection.getresponse()
            if response.status != http.HTTPStatus.OK:
                return response.status, "", b""
            # Without a length a cut body looks whole, and a piece is fetched once
            if response.length is None and not response.chunked:
                raise ReceiverError(f"{what}: the answer says no length")
            body = bytearray()
            while chunk := response.read1(READ_BYTES):
                body += chunk
                if len(body) > limit:
                    raise PieceError(f"{what}: over {limit} bytes")
                if time.monotonic() > deadline:
                    raise ReceiverError(f"{what}: not read within {REQUEST_SECONDS} s")
            if response.length:
                raise ReceiverError(f"{what}: the answer broke off")
            return response.status, response.getheader("Content-Type", ""), bytes(body)
        except (OSError, http.client.HTTPException) as error:
            raise ReceiverError(f"{what}: {type(error).__name__}: {getattr(error, 'strerror', None) or 'the request failed'}") from None
        finally:
            connection.close()


def _status_message(what: str, status: int) -> str:
    if 300 <= status < 400:
        return f"{what}: HTTP {status}, a redirect that is not followed: the token goes to one address only"
    if status in (http.HTTPStatus.UNAUTHORIZED, http.HTTPStatus.FORBIDDEN):
        return f"{what}: HTTP {status}, the collect token is refused"
    return f"{what}: HTTP {status}"


def repository_of(folder: Path) -> Path | None:
    """The repository that `folder` is inside of; None when it is in none."""
    resolved = folder.resolve()
    return next((parent for parent in (resolved, *resolved.parents) if (parent / ".git").exists()), None)


def _remove_tree(path: Path) -> None:
    if path.is_symlink() or path.is_file():
        path.unlink()
    elif path.is_dir():
        shutil.rmtree(path)


class Mirror:
    """`<folder>/streams/<stream>/<index><suffix>`; `<folder>/report/` is what was made of them."""

    def __init__(self, folder: Path):
        self.folder = folder
        self.streams = folder / STREAMS_FOLDER
        self.report = folder / REPORT_FOLDER

    @classmethod
    def open(cls, folder: Path, address: Address | None, create: bool) -> "Mirror":
        """The mirror of `address` in `folder`, made when `create` and the folder is missing or empty. Without an address whatever the
        folder mirrors is taken."""
        repository = repository_of(folder)
        if repository is not None:
            raise SettingsError(f"{folder} is inside the repository {repository}: downloaded data stays outside git (--mirror)")
        marker = folder / MARKER
        if not marker.is_file():
            if folder.exists() and (not folder.is_dir() or any(path.name not in IGNORED_IN_EMPTY for path in folder.iterdir())):
                raise SettingsError(f"{folder} is not empty and has no {MARKER}: it is not a mirror")
            if not create or address is None:
                raise SettingsError(f"there is no mirror in {folder}: run `download` first")
            folder.mkdir(mode=0o700, parents=True, exist_ok=True)
            marker.write_text(address.url + "\n", encoding="utf-8")
        elif address is not None and marker.read_text(encoding="utf-8", errors="replace").strip() != address.url:
            raise SettingsError(f"{folder} mirrors another address (see its {MARKER}): take another --mirror")
        return cls(folder)

    def pieces(self, stream: str) -> dict[int, Path]:
        folder = self.streams / stream
        if folder.is_symlink() or not folder.is_dir():
            return {}
        found = {}
        for path in folder.iterdir():
            match = PIECE_NAME.fullmatch(path.name)
            if match:
                found[int(match[1])] = path
        return found

    def stream_ids(self) -> list[str]:
        if not self.streams.is_dir():
            return []
        return sorted(path.name for path in self.streams.iterdir() if STREAM_PATTERN.fullmatch(path.name))

    def remove_report(self) -> None:
        _remove_tree(self.report)

    def store(self, stream: str, index: int, body: bytes, suffix: str) -> None:
        folder = self.streams / stream
        folder.mkdir(parents=True, exist_ok=True)
        handle, temp = tempfile.mkstemp(prefix=TEMP_PREFIX, dir=folder)
        try:
            with os.fdopen(handle, "wb") as file:
                file.write(body)
            replace(temp, folder / f"{index}{suffix}")
        finally:
            Path(temp).unlink(missing_ok=True)

    def keep_only(self, streams: dict[str, set[int]]) -> int:
        """Removes every piece that `streams` does not name, and with any of them the report, which holds what they said.
        Returns their number."""
        removed = 0
        for stream in self.stream_ids():
            folder = self.streams / stream
            pieces = self.pieces(stream)
            listed = streams.get(stream, set())
            gone = [path for index, path in pieces.items() if index not in listed]
            removed += len(gone)
            # Before the pieces: a run that stops between leaves them, so the next one still sees what to remove
            if gone or stream not in streams:
                self.remove_report()
            if stream not in streams:
                _remove_tree(folder)
                continue
            for path in gone:
                path.unlink()
            for leftover in folder.glob(f"{TEMP_PREFIX}*"):
                leftover.unlink(missing_ok=True)
        return removed


@dataclass
class Downloaded:
    fetched: int = 0
    present: int = 0
    removed: int = 0
    gone: int = 0  # listed, and no longer there when asked for
    failures: list[str] = field(default_factory=list)


def download(receiver: Receiver, mirror: Mirror) -> Downloaded:
    """Makes the mirror hold what the receiver lists. A listing that could not be read, or has a damaged entry, removes nothing.
    A piece that fails is left for a later run, and after `MAX_FAILURES_IN_A_ROW` failed requests so are the rest."""
    listing = receiver.listing()
    result = Downloaded()
    if listing.damaged:
        result.failures.append(f"the listing has {listing.damaged} damaged entries: nothing was removed from the mirror")
    else:
        result.removed = mirror.keep_only(listing.streams)
    failed_in_a_row = 0
    for stream, indexes in sorted(listing.streams.items()):
        present = mirror.pieces(stream)
        for index in sorted(indexes):
            if index in present:
                result.present += 1
                continue
            try:
                piece = receiver.piece(stream, index)
            except PieceError as error:
                result.failures.append(str(error))
                failed_in_a_row = 0
                continue
            except ReceiverError as error:
                result.failures.append(str(error))
                failed_in_a_row += 1
                if failed_in_a_row < MAX_FAILURES_IN_A_ROW:
                    continue
                result.failures.append(f"{failed_in_a_row} requests in a row failed: the other pieces are left for a later run")
                return result
            failed_in_a_row = 0
            if piece is None:
                result.gone += 1
                continue
            mirror.store(stream, index, *piece)
            result.fetched += 1
    return result
