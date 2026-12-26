"""The static server of the web build, the process the Railway service runs. Standard library only, and this file imports none of the
others of tools/web: the Docker image copies only it.

    python serve.py --root dist                      # PORT from the environment, 8080 without it
    python serve.py --root dist --port 9000 --no-cross-origin-isolation

It serves the folder made by package.py. For a file `x` it answers with `x.br` or `x.gz` when one exists and the request accepts that
encoding (Content-Encoding, Vary: Accept-Encoding, the Content-Length of the encoded body). The names are not hashed (<App>.wasm
is the same name in every build), so nothing is `immutable` and nothing is reused without asking: every file is `no-cache` (the browser
asks every time, and an ETag makes the answer a 304), so a new deploy reaches the next load, page, .js, .wasm and .data together.
GET /healthz answers 200 `ok` for the health check of the platform.

Cross-origin isolation adds Cross-Origin-Opener-Policy: same-origin and Cross-Origin-Embedder-Policy: require-corp to every answer.
A threaded page (the default web build) needs it: its workers share the wasm memory through a SharedArrayBuffer, which a page gets
only when it is cross-origin isolated. The single-thread page needs neither, and the headers break a page that embeds other origins.
So the server decides, first match wins (the start line says which):
  1. --cross-origin-isolation / --no-cross-origin-isolation
  2. the environment variable COOP_COEP=1 / COOP_COEP=0
  3. `"threads": true|false` in manifest.json of the root (package.py writes it; --single-thread there makes false)
  4. no manifest, or no `threads` in it: on (threaded is the default build)

Access control is optional HTTP Basic: with BASIC_AUTH_USER and BASIC_AUTH_PASSWORD both set in the environment every request but
GET /healthz needs them (401 and `WWW-Authenticate` otherwise, the isolation headers included); with neither set the server is open;
with one only, it does not start. The secret lives in the variables of the service, never in a file of the image.

An editor page (`manifest_editor`) can change everything, so the server does not start with it unless Basic
auth or sign-in with SIGNIN_ALLOW is on, or --host is a loopback address outside Railway.

Match logs (off unless MATCH_STORE names a folder; behind the same Basic auth when it is set, without it every endpoint below is open
to anybody, post, list, read and delete, and the start line says so; with it, anyone who holds the shared password may read and delete
every log): a page posts a match log piece by piece,
`POST /matches/<id>/<index>` with <id> 32 lower-case hex digits, <index> a decimal number without leading zeros, and the body the
lines of the piece (JSON objects, one per line, each ending in a newline; at most 1 MiB; the first piece starts with the `start` event
whose `version` is inside MATCH_LOG_VERSIONS, `N` or `N-M`, which the app owns). The body is stored as it came in
<MATCH_STORE>/<id>/<index>.jsonl and nothing else is: no address, user agent or time (the mtime of the file is the only time), and the
access log never prints a /matches/ line. The same bytes again are 200, other bytes for a stored piece are 409.
At most 60 posts an hour per client address (429 and Retry-After; the address is the socket peer, or with MATCH_FORWARDED_FOR=1 the last
entry of X-Forwarded-For, which the edge of the platform is expected to append; not checked on Railway), and the pieces together stay within MATCH_STORE_MAX_MB (default 1024; 507).
GET /matches/ lists {"matches": [{"id", "pieces"}]}, GET /matches/<id>/<index>.jsonl returns a piece, DELETE /matches/<id> removes a match;
a match whose newest piece is 90 days old is removed at start and every hour. The variables are MATCH_STORE, MATCH_STORE_MAX_MB,
MATCH_LOG_VERSIONS and MATCH_FORWARDED_FOR; without MATCH_STORE the server is as it was.

Sign-in instead of the password (tools/web/ACCESS.md): with PUBLIC_URL, SESSION_SECRET and the client of at least one provider of
PROVIDERS (Google: GOOGLE_CLIENT_ID and GOOGLE_CLIENT_SECRET) a visitor signs in on /signin with an account of any provider configured
(the OpenID Connect authorization-code flow), or goes on as a guest (unless SIGNIN_GUESTS=0), and gets a session cookie signed by the
server; every other path but /healthz needs it (a page is redirected to /signin, the rest is 401). SIGNIN_ALLOW (emails) closes the
door: only those accounts get a session, guests are off, and the list is checked on every request. A match posted by a signed-in visitor
is stamped with the provider and the email (<id>/tester.json, listed as `tester`), and only the same account may add to it; a guest's
match has no stamp. Listing, reading and deleting matches then needs MATCH_COLLECT_TOKEN as `Authorization: Bearer`, never a session.
SIGNIN_FAKE_EMAIL adds a provider `fake` that signs in as that address at once, for local tests only: refused unless --host is a loopback
address and outside Railway.

Tickets for online rooms (off unless BAGI_ROOMS_TICKET_SECRET and ACCOUNT_ID_SECRET are set, which needs sign-in): GET /ticket gives
a signed-in visitor a short-lived ticket that a room server holding the same ticket secret turns into an account id
(.claude/rules/rooms-accounts.md is the contract, tools/web/ACCESS.md the settings). No ticket, id or secret is ever logged.
"""

import argparse
import base64
import binascii
import contextlib
import hashlib
import hmac
import html
import ipaddress
import json
import math
import os
import posixpath
import re
import secrets
import shutil
import socket
import sys
import threading
import time
import urllib.request
from collections import deque
from email.utils import formatdate
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import NamedTuple
from urllib.parse import parse_qs, unquote, urlencode, urlsplit

DEFAULT_PORT = 8080
# Railway reaches the service from outside the container
DEFAULT_HOST = "0.0.0.0"
INDEX_NAME = "index.html"
MANIFEST_NAME = "manifest.json"
# The build writes <game>.editor beside a page that has the editor (cmake/BagiWeb.cmake)
EDITOR_MARKER_SUFFIX = ".editor"
COOP_COEP_VARIABLE = "COOP_COEP"
BASIC_AUTH_USER_VARIABLE = "BASIC_AUTH_USER"
BASIC_AUTH_PASSWORD_VARIABLE = "BASIC_AUTH_PASSWORD"
BASIC_AUTH_REALM = "BagiWeb"
HEALTH_PATH = "/healthz"
NO_CACHE = "no-cache"
COPY_CHUNK = 1 << 20
# Encodings in the order the server prefers them: brotli is smaller than gzip
ENCODINGS = (("br", ".br"), ("gzip", ".gz"))
VARIANT_SUFFIXES = tuple(suffix for _, suffix in ENCODINGS)
STATIC_ALLOW = "GET, HEAD"

MATCH_STORE_VARIABLE = "MATCH_STORE"
MATCH_STORE_MAX_MB_VARIABLE = "MATCH_STORE_MAX_MB"
MATCH_LOG_VERSIONS_VARIABLE = "MATCH_LOG_VERSIONS"
MATCH_FORWARDED_FOR_VARIABLE = "MATCH_FORWARDED_FOR"
MATCH_STORE_MAX_MB_DEFAULT = 1024
MATCH_SEGMENT = "matches"
MATCH_PREFIX = "/" + MATCH_SEGMENT
MATCH_ALLOW = "GET, HEAD, POST, DELETE"
# The ids are made by the game (random 128 bits as hex); a piece number has no leading zero, so a piece has one name only
MATCH_ID_PATTERN = re.compile(r"[0-9a-f]{32}")
MATCH_INDEX_PATTERN = re.compile(r"0|[1-9][0-9]{0,5}")
MATCH_VERSIONS_PATTERN = re.compile(r"([0-9]{1,6})(?:-([0-9]{1,6}))?")
MATCH_BODY_MAX_BYTES = 1 << 20
MATCH_BODY_TIMEOUT_SECONDS = 30
MATCH_TMP_PREFIX = ".tmp-"
MATCH_PIECE_SUFFIX = ".jsonl"
MATCH_CONTENT_TYPE = "application/x-ndjson"
# Posts per client address and window; the sliding window is in memory only
MATCH_RATE_LIMIT = 60
MATCH_RATE_WINDOW_SECONDS = 3600
# Addresses the limiter remembers; beyond it the expired ones go, then the oldest quarter
MATCH_RATE_MAX_ADDRESSES = 10000
# A match whose newest piece is older goes; the sweep runs at start and every hour; a .tmp-* file older than an hour is a crash's leftover
MATCH_RETENTION_SECONDS = 90 * 24 * 3600
MATCH_SWEEP_INTERVAL_SECONDS = 3600
MATCH_TMP_RETENTION_SECONDS = 3600
# The signed-in account a match belongs to, beside its pieces (Google sign-in only)
MATCH_TESTER_NAME = "tester.json"
MATCH_COLLECT_TOKEN_VARIABLE = "MATCH_COLLECT_TOKEN"

PUBLIC_URL_VARIABLE = "PUBLIC_URL"
SESSION_SECRET_VARIABLE = "SESSION_SECRET"
SESSION_DAYS_VARIABLE = "SESSION_DAYS"
SIGNIN_GUESTS_VARIABLE = "SIGNIN_GUESTS"
SIGNIN_ALLOW_VARIABLE = "SIGNIN_ALLOW"
SIGNIN_ALLOW_SEPARATORS = re.compile(r"[,;\s]+")
SIGNIN_FAKE_EMAIL_VARIABLE = "SIGNIN_FAKE_EMAIL"
# Any of them in the environment means the process runs on Railway, where the fake sign-in must never be on
RAILWAY_MARKERS = ("RAILWAY_ENVIRONMENT", "RAILWAY_PROJECT_ID", "RAILWAY_SERVICE_ID")
LOOPBACK_HOSTS = ("127.0.0.1", "::1", "localhost")
PROVIDER_TIMEOUT_SECONDS = 10
PROVIDER_ANSWER_MAX_BYTES = 1 << 16
SIGNIN_PATH = "/signin"
# The privacy statement: open to everybody (an OAuth consent screen links it), whatever the door
PRIVACY_PATH = "/privacy"
PRIVACY_CONTACT_VARIABLE = "PRIVACY_CONTACT"
# The terms of use: open like the privacy page (a consent screen may link them too)
TERMS_PATH = "/terms"
AUTH_PREFIX = "/auth/"
# /auth/<provider>/start and /auth/<provider>/callback; /auth/guest and /auth/signout
AUTH_START = "start"
AUTH_CALLBACK = "callback"
AUTH_GUEST_PATH = "/auth/guest"
AUTH_SIGNOUT_PATH = "/auth/signout"
SESSION_COOKIE = "bagi_session"
STATE_COOKIE = "bagi_signin"
GUEST = "guest"
FAKE_PROVIDER = "fake"
SESSION_DAYS_DEFAULT = 30
SESSION_DAYS_MAX = 365
STATE_SECONDS = 600
# A secret shorter than this is refused at start: it signs every session, and the collect token opens every match
SECRET_MIN_CHARS = 32
EMAIL_MAX_CHARS = 254
PROVIDER_ID_PATTERN = re.compile(r"[a-z][a-z0-9]{0,15}")
# Sign-in requests (start, callback, guest) per client address and hour
AUTH_RATE_LIMIT = 30
AUTH_RATE_WINDOW_SECONDS = 3600
# The longest `sub` OpenID Connect allows (Core 2)
SUBJECT_MAX_CHARS = 255

# Tickets for online rooms. The room server verifies them (Rooms/RoomTicket.h): the form of a ticket and of an account id is the
# contract of .claude/rules/rooms-accounts.md, changed on both sides together
TICKET_SECRET_VARIABLE = "BAGI_ROOMS_TICKET_SECRET"
ACCOUNT_ID_SECRET_VARIABLE = "ACCOUNT_ID_SECRET"
TICKET_PATH = "/ticket"
TICKET_PREFIX = "bt1"
# Long enough to open a connection and send the first message; the room server accepts no ticket that reaches much further
TICKET_SECONDS = 120
TICKET_NONCE_BYTES = 16
# Part of the signed text of an account id: changing it, like the secret, makes every account a new one
ACCOUNT_ID_DOMAIN = "bagi-account.v1"
ACCOUNT_ID_BYTES = 16
# Tickets per account and hour; a player needs one for each room hosted or joined
TICKET_RATE_LIMIT = 120
TICKET_RATE_WINDOW_SECONDS = 3600

# Named here, not left to mimetypes: on Windows it reads the registry and has answered text/plain for .js
CONTENT_TYPES = {
    ".html": "text/html; charset=utf-8",
    ".js": "text/javascript",
    ".mjs": "text/javascript",
    ".wasm": "application/wasm",
    ".data": "application/octet-stream",
    ".json": "application/json",
    ".webmanifest": "application/manifest+json",
    ".css": "text/css; charset=utf-8",
    ".txt": "text/plain; charset=utf-8",
    ".png": "image/png",
    ".jpg": "image/jpeg",
    ".jpeg": "image/jpeg",
    ".webp": "image/webp",
    ".svg": "image/svg+xml",
    ".ico": "image/x-icon",
    ".map": "application/json",
}
DEFAULT_CONTENT_TYPE = "application/octet-stream"


def content_type_of(name: str) -> str:
    return CONTENT_TYPES.get(posixpath.splitext(name)[1].lower(), DEFAULT_CONTENT_TYPE)


def resolve_path(root: Path, url_path: str) -> Path | None:
    """The file below `root` that the URL path names (the path of the request, query cut off already), or None for anything that leaves it (.., a backslash, a NUL, a symlink out).

    The path is cleaned segment by segment before it touches the file system; the final check also catches a link that points out."""
    path = unquote(url_path)
    if "\0" in path or "\\" in path:
        return None
    segments = [segment for segment in path.split("/") if segment not in ("", ".")]
    if any(segment == ".." for segment in segments):
        return None
    candidate = root.joinpath(*segments) if segments else root
    try:
        resolved = candidate.resolve()
    except (OSError, ValueError):
        return None
    if resolved != root and root not in resolved.parents:
        return None
    return resolved


def accepted_encodings(header: str | None) -> set[str]:
    """The content codings an Accept-Encoding header allows (a coding with q=0 is refused; `*` allows every coding we serve)."""
    allowed = set()
    refused = set()
    for item in (header or "").split(","):
        name, _, params = item.strip().partition(";")
        name = name.strip().lower()
        if not name:
            continue
        quality = 1.0
        for param in params.split(";"):
            key, _, value = param.strip().partition("=")
            if key.strip().lower() == "q":
                try:
                    quality = float(value)
                except ValueError:
                    quality = 0.0
        (allowed if quality > 0 else refused).add(name)
    if "*" in allowed:
        allowed |= {coding for coding, _ in ENCODINGS}
    return allowed - refused - {"*"}


def etag_matches(header: str | None, etag: str) -> bool:
    """If-None-Match: a list of tags or `*`; the comparison is the weak one (a W/ prefix is ignored)."""
    if not header:
        return False
    if header.strip() == "*":
        return True
    wanted = etag.removeprefix("W/")
    return any(tag.strip().removeprefix("W/") == wanted for tag in header.split(","))


def _refuse_constant(name: str) -> None:
    raise ValueError(name)


def check_piece(body: bytes, index: int, versions: tuple[int, int] | None) -> str | None:
    """Why a piece is refused (a short fixed text, nothing of the input), None when it is fine.

    The rules: UTF-8; empty, or lines ending in a newline (a line is whatever lies between two "\\n", so a blank line inside is refused);
    every line a JSON object (NaN, Infinity and -Infinity are not JSON and are refused; a CRLF line ending is accepted, the "\\r" is
    whitespace to the parser). An empty piece is fine after the first: the app sends one as the marker of a match given up before any
    settlement. The first piece (index 0) starts with the `start` event whose `version` is an int inside `versions`; with no range
    configured every first piece is refused, because the format is the app's and the server does not guess it."""
    try:
        text = body.decode("utf-8")
    except UnicodeDecodeError:
        return "not UTF-8"
    if not text:
        return "the first piece is empty" if index == 0 else None
    if not text.endswith("\n"):
        return "the last line has no newline"
    first = None
    for number, line in enumerate(text[:-1].split("\n")):
        if not line:
            return "blank line"
        try:
            value = json.loads(line, parse_constant=_refuse_constant)
        except (ValueError, RecursionError):
            return "a line is not JSON"
        if not isinstance(value, dict):
            return "a line is not an object"
        if number == 0:
            first = value
    if index == 0:
        version = first.get("version")
        if first.get("event") != "start" or type(version) is not int:
            return "the first line is not the start event"
        if versions is None or not versions[0] <= version <= versions[1]:
            return "version not accepted"
    return None


def is_piece_name(name: str) -> bool:
    return name.endswith(MATCH_PIECE_SUFFIX) and MATCH_INDEX_PATTERN.fullmatch(name[:-len(MATCH_PIECE_SUFFIX)]) is not None


def sweep_match(folder: Path, now: float, retention: float) -> int:
    """One match folder: old `.tmp-*` files go; the whole folder goes when its newest piece is older than `retention` (with everything
    in it, files of other names too); a folder with nothing in it goes. Returns the bytes of the pieces removed. In a folder that is
    not expired, files of other names are not ours and are left (they keep the folder)."""
    pieces = []
    left = 0
    for item in os.scandir(folder):
        info = item.stat(follow_symlinks=False)
        if not item.is_file(follow_symlinks=False):
            left += 1
        elif item.name.startswith(MATCH_TMP_PREFIX):
            if now - info.st_mtime > MATCH_TMP_RETENTION_SECONDS:
                os.unlink(item.path)
            else:
                left += 1
        elif is_piece_name(item.name):
            pieces.append((info.st_size, info.st_mtime))
        elif item.name != MATCH_TESTER_NAME:
            left += 1
    if pieces and now - max(mtime for _, mtime in pieces) > retention:
        shutil.rmtree(folder)
        return sum(size for size, _ in pieces)
    if not pieces and not left:
        # A stamp alone is what a failed first write left
        shutil.rmtree(folder)
    return 0


def sweep_matches(store: Path, now: float, retention: float = MATCH_RETENTION_SECONDS) -> int:
    """Removes what is out of date from the match store (`now` is a time in seconds like the mtime of a file): matches whose newest
    piece is older than `retention`, `.tmp-*` files older than an hour (also in the folder of the store), empty match folders.
    A folder that does not look like an id is not touched. Returns the bytes of the pieces removed; the caller keeps its counter."""
    freed = 0
    for entry in sorted(os.scandir(store), key=lambda item: item.name):
        try:
            if entry.is_file(follow_symlinks=False) and entry.name.startswith(MATCH_TMP_PREFIX):
                if now - entry.stat(follow_symlinks=False).st_mtime > MATCH_TMP_RETENTION_SECONDS:
                    os.unlink(entry.path)
            elif entry.is_dir(follow_symlinks=False) and MATCH_ID_PATTERN.fullmatch(entry.name):
                freed += sweep_match(Path(entry.path), now, retention)
        except OSError:
            continue  # one folder that cannot be cleaned does not stop the rest
    return freed


class MatchStoreError(Exception):
    """The match store cannot be used (the server then does not start)."""


class MatchStore:
    """The folder of match logs: `<folder>/<id>/<index>.jsonl`, written whole and never changed. One server process owns the folder; a lock
    serialises every decision, write, delete and sweep (a piece is at most 1 MiB and the posts are rate limited, so it is not a
    bottleneck; the sweep holds it during the whole walk, so a post waits for it), and under it `_bytes` (the size of all pieces, counted once at start) stays equal to what is on disk."""

    def __init__(self, folder: Path, versions: tuple[int, int] | None, max_bytes: int):
        self.folder = folder.resolve()
        self.versions = versions
        self.max_bytes = max_bytes
        self._lock = threading.Lock()
        try:
            self.folder.mkdir(parents=True, exist_ok=True)
            probe = self.folder / f"{MATCH_TMP_PREFIX}probe-{secrets.token_hex(4)}"
            probe.write_bytes(b"")
            probe.unlink()
            self._bytes = self._count_bytes()
        except OSError as error:
            raise MatchStoreError(f"match store is not writable: {folder} ({error.strerror or error})") from error

    def _count_bytes(self) -> int:
        total = 0
        for name, _ in self._match_folders():
            for item in os.scandir(self.folder / name):
                if is_piece_name(item.name) and item.is_file(follow_symlinks=False):
                    total += item.stat(follow_symlinks=False).st_size
        return total

    def _match_folders(self) -> list[tuple[str, list[str]]]:
        """(id, names of its pieces) of every folder named like an id, sorted by id; a folder that vanishes meanwhile is skipped."""
        found = []
        for name in sorted(os.listdir(self.folder)):
            if MATCH_ID_PATTERN.fullmatch(name):
                try:
                    found.append((name, [piece for piece in os.listdir(self.folder / name) if is_piece_name(piece)]))
                except OSError:
                    continue
        return found

    def read_tester(self, match_id: str) -> dict | None:
        """The stamp of a match ({"provider", "email"}), None when it has none or it cannot be read."""
        try:
            value = json.loads((self.folder / match_id / MATCH_TESTER_NAME).read_bytes())
        except (OSError, ValueError):
            return None
        return value if isinstance(value, dict) else None

    def put(self, match_id: str, index: int, body: bytes, tester: dict | None = None) -> tuple[HTTPStatus, str]:
        """Stores a checked piece. The first write and a repeat of the same bytes are both 200 (a client that lost the answer posts again
        and must get the same one, and a repeat never counts against the cap); other bytes for a stored piece are 409, the stored file
        stays. A new piece that would take the store over its cap is 507. Two equal posts at once give two 200s: under the lock the
        second one finds the file the first one has finished (the rename is atomic, a reader never sees half a file).

        `tester` is the signed-in account that posts ({"provider", "email"}, None for a guest or a server without sign-in): a match
        stamped with another account is 403, and the first piece a signed-in account posts to a match with no stamp writes the stamp
        before the piece."""
        target = self.folder / match_id / f"{index}{MATCH_PIECE_SUFFIX}"
        with self._lock:
            stamp = self.read_tester(match_id)
            if stamp is not None and stamp != tester:
                return HTTPStatus.FORBIDDEN, "the match belongs to another account"
            try:
                stored = target.read_bytes()
            except FileNotFoundError:
                if self._bytes + len(body) > self.max_bytes:
                    return HTTPStatus.INSUFFICIENT_STORAGE, "the store is full"
                if tester is not None and stamp is None:
                    status = self._write(self.folder / match_id / MATCH_TESTER_NAME, json.dumps(tester).encode("utf-8"))
                    if status[0] != HTTPStatus.OK:
                        return status
                status = self._write(target, body)
                if status[0] == HTTPStatus.OK:
                    self._bytes += len(body)
                return status
            except OSError:
                return HTTPStatus.INSUFFICIENT_STORAGE, "store failed"
            if stored == body:
                return HTTPStatus.OK, "already stored"
            return HTTPStatus.CONFLICT, "the piece is stored with other bytes"

    def _write(self, target: Path, body: bytes) -> tuple[HTTPStatus, str]:
        directory = target.parent
        temp = directory / f"{MATCH_TMP_PREFIX}{secrets.token_hex(8)}"
        try:
            directory.mkdir(exist_ok=True)
            with open(temp, "xb") as stream:
                stream.write(body)
                stream.flush()
                os.fsync(stream.fileno())
            os.replace(temp, target)
        except OSError:
            # No half file and no .tmp-* after a failure; rmdir takes only a folder that is empty
            with contextlib.suppress(OSError):
                temp.unlink()
            with contextlib.suppress(OSError):
                directory.rmdir()
            return HTTPStatus.INSUFFICIENT_STORAGE, "store failed"
        return HTTPStatus.OK, "stored"

    def list_matches(self) -> list[dict]:
        """[{"id", "pieces"}] sorted by id, plus "tester" ({"provider", "email"}) for a stamped match; a folder with no piece is not a
        match."""
        try:
            found = []
            for name, pieces in self._match_folders():
                if pieces:
                    entry = {"id": name, "pieces": len(pieces)}
                    stamp = self.read_tester(name)
                    if stamp is not None:
                        entry["tester"] = stamp
                    found.append(entry)
            return found
        except OSError:
            return []

    def read_piece(self, match_id: str, index: int) -> bytes | None:
        try:
            return (self.folder / match_id / f"{index}{MATCH_PIECE_SUFFIX}").read_bytes()
        except OSError:
            return None

    def delete(self, match_id: str) -> bool | None:
        """Removes a match. True when it was there, False when not, None when the folder could not be removed (the counter is then
        counted again from the disk)."""
        folder = self.folder / match_id
        with self._lock:
            try:
                if not folder.is_dir() or folder.is_symlink():
                    return False
                freed = sum(item.stat().st_size for item in os.scandir(folder) if is_piece_name(item.name))
                shutil.rmtree(folder)
            except OSError:
                with contextlib.suppress(OSError):
                    self._bytes = self._count_bytes()
                return None
            self._bytes -= freed
            return True

    def sweep(self, now: float, retention: float = MATCH_RETENTION_SECONDS):
        with self._lock:
            try:
                self._bytes -= sweep_matches(self.folder, now, retention)
            except OSError:
                pass  # tried again at the next sweep


class RateLimiter:
    """At most `limit` events per key (a client address) in any `window` seconds: a sliding window of the times, in memory only and never
    written. A key's times are purged when it is used; when too many keys are held the expired ones go, then the oldest quarter."""

    def __init__(self, limit: int, window: float, clock, max_keys: int = MATCH_RATE_MAX_ADDRESSES):
        self.limit = limit
        self.window = window
        self.max_keys = max_keys
        self._clock = clock
        self._lock = threading.Lock()
        self._times: dict[str, deque] = {}

    def check(self, key: str) -> int:
        """0 when the event is allowed (and counted), else the whole seconds to wait for the next free place (at least 1)."""
        with self._lock:
            now = self._clock()
            times = self._times.get(key)
            if times is None:
                if len(self._times) >= self.max_keys:
                    self._make_room(now)
                times = self._times[key] = deque()
            while times and times[0] <= now - self.window:
                times.popleft()
            if len(times) >= self.limit:
                return max(1, math.ceil(times[0] + self.window - now))
            times.append(now)
            return 0

    def _make_room(self, now: float):
        for key in [key for key, times in self._times.items() if not times or times[-1] <= now - self.window]:
            del self._times[key]
        if len(self._times) >= self.max_keys:
            for key in list(self._times)[:max(1, self.max_keys // 4)]:
                del self._times[key]


def sweep_loop(store: MatchStore, clock, stop: threading.Event, interval: float = MATCH_SWEEP_INTERVAL_SECONDS):
    """Sweeps the store every `interval` seconds until `stop` is set; wait() returns True then, and is the only sleep."""
    while not stop.wait(interval):
        store.sweep(clock())


# How long a connection that ends waits on Windows for what its client still sends
UNREAD_BODY_SECONDS = 1.0


class MatchServer(ThreadingHTTPServer):
    """The server; with a match store a daemon thread sweeps it, and server_close() stops that thread."""

    daemon_threads = True
    # On Windows SO_REUSEADDR takes a port another server listens on, and which of the two gets a connection is left to chance
    allow_reuse_address = os.name != "nt"
    sweeper: threading.Thread | None = None
    sweeper_stop: threading.Event | None = None

    def start_sweeper(self, store: MatchStore, clock):
        self.sweeper_stop = threading.Event()
        self.sweeper = threading.Thread(target=sweep_loop, args=(store, clock, self.sweeper_stop), name="match-sweep", daemon=True)
        self.sweeper.start()

    def shutdown_request(self, request):
        if os.name == "nt":
            self.take_unread_body(request)
        super().shutdown_request(request)

    @staticmethod
    def take_unread_body(connection: socket.socket):
        """A close with a body unread resets the connection, and Windows then drops the answer its client has not read yet."""
        deadline = time.monotonic() + UNREAD_BODY_SECONDS
        try:
            connection.shutdown(socket.SHUT_WR)
            while (left := deadline - time.monotonic()) > 0:
                connection.settimeout(left)
                if not connection.recv(COPY_CHUNK):
                    return
        except OSError:
            pass

    def server_close(self):
        if self.sweeper_stop is not None:
            self.sweeper_stop.set()
            self.sweeper.join(timeout=10)
        super().server_close()


def b64url(data: bytes) -> str:
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode("ascii")


def unb64url(text: str) -> bytes | None:
    try:
        return base64.urlsafe_b64decode(text + "=" * (-len(text) % 4))
    except (binascii.Error, ValueError):
        return None


def account_id(secret: bytes, provider: str, subject: str) -> str:
    """The opaque id of the account `subject` of `provider`, 32 lower-case hex digits: the same for every sign-in, and nobody without
    `secret` can tell whose it is or make one from an email or a `sub`."""
    text = f"{ACCOUNT_ID_DOMAIN}\n{provider}\n{subject}"
    return hmac.new(secret, text.encode("utf-8"), hashlib.sha256).digest()[:ACCOUNT_ID_BYTES].hex()


def make_room_ticket(secret: bytes, account: str, nonce: str, expiry: int) -> str:
    """The ticket `bt1.<claims>.<signature>` that a room server with the same `secret` admits once, until `expiry` (unix seconds).
    `account` and `nonce` are 32 lower-case hex digits; they are not checked here."""
    claims = json.dumps({"a": account, "n": nonce, "x": expiry}, separators=(",", ":")).encode("utf-8")
    signed = f"{TICKET_PREFIX}.{b64url(claims)}"
    return f"{signed}.{b64url(hmac.new(secret, signed.encode('ascii'), hashlib.sha256).digest())}"


class TicketSecrets(NamedTuple):
    """What a server that issues tickets holds: `ticket` signs them and is shared with the room server, `account` makes the account ids
    and stays here."""

    ticket: bytes
    account: bytes


def decode_id_token(token: str) -> dict | None:
    """The claims of a JWT (its middle part), None when it is not one. The signature is not checked here: the token comes straight from
    the provider's token endpoint over TLS, which OpenID Connect Core 3.1.3.7 (6) accepts in place of the signature."""
    parts = token.split(".") if isinstance(token, str) else []
    payload = unb64url(parts[1]) if len(parts) == 3 else None
    try:
        claims = json.loads(payload) if payload is not None else None
    except ValueError:
        return None
    return claims if isinstance(claims, dict) else None


def post_form(url: str, fields: dict) -> dict | None:
    """POSTs a form and returns the JSON object of the answer, None on any failure (network, status, not JSON)."""
    request = urllib.request.Request(url, urlencode(fields).encode("ascii"), {"Content-Type": "application/x-www-form-urlencoded",
                                                                               "Accept": "application/json"})
    try:
        with urllib.request.urlopen(request, timeout=PROVIDER_TIMEOUT_SECONDS) as answer:
            value = json.loads(answer.read(PROVIDER_ANSWER_MAX_BYTES))
    except (OSError, ValueError):
        return None
    return value if isinstance(value, dict) else None


class Identity(NamedTuple):
    """The account a provider verified: its lower-case email, and `subject`, the provider's own number of it (the `sub` of an ID token),
    which stays when the email changes."""

    email: str
    subject: str


class Provider:
    """One way to sign in. `id` names it in the routes (/auth/<id>/start), in the stamp of a match and in the account id of a ticket,
    `title` is the button. A provider sends the visitor away (authorize_url) and turns what came back into a verified Identity
    (identity), or None. A provider that is not OpenID Connect subclasses this one."""

    id = ""
    title = ""

    def authorize_url(self, state: str, nonce: str, redirect_uri: str) -> str:
        raise NotImplementedError

    def identity(self, query: dict, nonce: str, redirect_uri: str, now: float) -> Identity | None:
        raise NotImplementedError


class OidcProvider(Provider):
    """An OpenID Connect provider over the authorization-code flow with a client secret: the code is exchanged on the server, and the ID
    token's issuer, audience, expiry, nonce, `sub` and `email_verified` are checked. `exchange(fields) -> dict | None` posts to the
    token endpoint (tests hand a fake)."""

    def __init__(self, id: str, title: str, auth_url: str, token_url: str, issuers: tuple[str, ...], client_id: str, client_secret: str,
                 scope: str = "openid email", extra: dict | None = None, exchange=None):
        self.id = id
        self.title = title
        self.auth_url = auth_url
        self.token_url = token_url
        self.issuers = issuers
        self.client_id = client_id
        self.client_secret = client_secret
        self.scope = scope
        self.extra = extra or {}
        self.exchange = exchange or (lambda fields: post_form(self.token_url, fields))

    def authorize_url(self, state: str, nonce: str, redirect_uri: str) -> str:
        query = {"client_id": self.client_id, "redirect_uri": redirect_uri, "response_type": "code", "scope": self.scope, "state": state,
                 "nonce": nonce, **self.extra}
        return f"{self.auth_url}?{urlencode(query)}"

    def identity(self, query: dict, nonce: str, redirect_uri: str, now: float) -> Identity | None:
        code = query.get("code")
        if not code or "error" in query:
            return None
        answer = self.exchange({"code": code, "client_id": self.client_id, "client_secret": self.client_secret,
                                "redirect_uri": redirect_uri, "grant_type": "authorization_code"})
        claims = decode_id_token(answer.get("id_token")) if answer else None
        return self.check_claims(claims, nonce, now) if claims else None

    def check_claims(self, claims: dict, nonce: str, now: float) -> Identity | None:
        audience = claims.get("aud")
        audiences = audience if isinstance(audience, list) else [audience]
        expiry = claims.get("exp")
        email = claims.get("email")
        subject = claims.get("sub")
        if (claims.get("iss") not in self.issuers or self.client_id not in audiences
                or (len(audiences) > 1 and claims.get("azp") != self.client_id)
                or not isinstance(expiry, (int, float)) or expiry <= now
                or not isinstance(claims.get("nonce"), str) or not hmac.compare_digest(claims["nonce"], nonce)
                or claims.get("email_verified") is not True
                or not isinstance(email, str) or not 3 <= len(email) <= EMAIL_MAX_CHARS or "@" not in email
                or not isinstance(subject, str) or not 0 < len(subject) <= SUBJECT_MAX_CHARS or not subject.isascii()):
            return None
        return Identity(email.lower(), subject)


# The providers a deployment can turn on by setting their client: (id, title, variable prefix, how to make it). A new one is a row here
# (an OpenID Connect provider) or a Provider subclass, and its two variables
PROVIDERS = (
    ("google", "Google", "GOOGLE", lambda client_id, secret: OidcProvider(
        "google", "Google", "https://accounts.google.com/o/oauth2/v2/auth", "https://oauth2.googleapis.com/token",
        ("https://accounts.google.com", "accounts.google.com"), client_id, secret, extra={"prompt": "select_account"})),
)


class FakeProvider(Provider):
    """Local tests only (SIGNIN_FAKE_EMAIL): the start goes straight back to the callback, which signs in as `email`, the account's
    number too."""

    id = FAKE_PROVIDER
    title = "Fake (local)"

    def __init__(self, email: str):
        self.email = email.lower()

    def authorize_url(self, state: str, nonce: str, redirect_uri: str) -> str:
        return f"{urlsplit(redirect_uri).path}?{urlencode({'state': state, 'code': 'fake'})}"

    def identity(self, query: dict, nonce: str, redirect_uri: str, now: float) -> Identity | None:
        return Identity(self.email, self.email) if query.get("code") == "fake" else None


class SignIn:
    """The sessions of a server with sign-in: the providers, guests or not, and the cookies signed with the secret (HMAC-SHA256). A
    session is {"p": provider id or "guest", "e": email, "s": the provider's number of the account (neither for a guest), "x": expiry};
    a new secret ends every session. A session made before `s` was kept is still good, but names no account for a ticket.
    `allow` (lower-case emails, None for any account) closes the door: guests are off whatever `guests` says, and session() checks the
    email on every request, so an email taken off the list loses access at its next request, not when its cookie expires."""

    def __init__(self, providers: list[Provider], public_url: str, secret: bytes, session_seconds: int, guests: bool, clock=time.time,
                 allow: frozenset[str] | None = None):
        self.providers = {provider.id: provider for provider in providers}
        self.public_url = public_url.rstrip("/")
        self.secure = self.public_url.startswith("https://")
        self.secret = secret
        self.session_seconds = session_seconds
        self.allow = allow
        self.guests = guests and allow is None
        self.clock = clock

    def redirect_uri(self, provider: Provider) -> str:
        return f"{self.public_url}{AUTH_PREFIX}{provider.id}/{AUTH_CALLBACK}"

    def sign(self, value: dict) -> str:
        data = b64url(json.dumps(value, separators=(",", ":")).encode("utf-8"))
        return f"{data}.{b64url(hmac.new(self.secret, data.encode('ascii'), hashlib.sha256).digest())}"

    def unsign(self, token: str | None) -> dict | None:
        """The value of a signed token that has not expired, None otherwise."""
        data, _, signature = (token or "").partition(".")
        expected = b64url(hmac.new(self.secret, data.encode("ascii", "replace"), hashlib.sha256).digest())
        if not data or not hmac.compare_digest(signature.encode("ascii", "replace"), expected.encode("ascii")):
            return None
        raw = unb64url(data)
        try:
            value = json.loads(raw) if raw is not None else None
        except ValueError:
            return None
        if not isinstance(value, dict) or not isinstance(value.get("x"), (int, float)) or value["x"] <= self.clock():
            return None
        return value

    def allows(self, email: str) -> bool:
        return self.allow is None or email.lower() in self.allow

    def session(self, cookies: dict) -> dict | None:
        value = self.unsign(cookies.get(SESSION_COOKIE))
        if value is None or (value.get("p") == GUEST and not self.guests):
            return None
        if value.get("p") != GUEST and (value.get("p") not in self.providers or not isinstance(value.get("e"), str)):
            return None
        if value.get("p") != GUEST and not self.allows(value["e"]):
            return None
        return value

    def cookie(self, name: str, value: str, max_age: int, path: str = "/") -> str:
        flags = "; Secure" if self.secure else ""
        return f"{name}={value}; Max-Age={max_age}; Path={path}; HttpOnly; SameSite=Lax{flags}"

    def session_cookie(self, provider: str, identity: Identity | None) -> str:
        """The cookie of a new session of `provider`; `identity` is None for a guest."""
        value = {"p": provider, "x": int(self.clock()) + self.session_seconds}
        if identity is not None:
            value["e"] = identity.email
            value["s"] = identity.subject
        return self.cookie(SESSION_COOKIE, self.sign(value), self.session_seconds)


def parse_cookies(header: str | None) -> dict:
    cookies = {}
    for item in (header or "").split(";"):
        name, sep, value = item.strip().partition("=")
        if sep and name and name not in cookies:
            cookies[name] = value.strip().strip('"')
    return cookies


SIGNIN_PAGE = """<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><title>Sign in</title>
<style>
body{{margin:0;min-height:100vh;display:flex;align-items:center;justify-content:center;background:#101114;color:#e8e6e1;
font:16px/1.5 system-ui,sans-serif}}
main{{max-width:22rem;padding:1.5rem;text-align:center}}
a.button{{display:block;margin:.75rem 0;padding:.8rem 1rem;border-radius:.6rem;background:#2d6a4f;color:#fff;text-decoration:none;
font-weight:600}}
a.quiet{{background:#2a2c31}}
p.note{{color:#a9a69f;font-size:.85rem}}
p.error{{color:#f2a3a3}}
</style></head>
<body><main>{body}</main></body></html>
"""


PRIVACY_TEXT = """<h1>Privacy / Конфиденциальность</h1>
<p>This server hosts an app for testers. When you sign in with an account (Google or another provider listed on the sign-in page),
it reads only your verified email address and the provider's number of your account. It keeps both in a signed cookie in your browser
for up to {days} days, and, if you agree in the app to send your finished matches, it stores those matches together with that email.
A guest's matches carry no email. This server stores nothing else about you: no name, no picture, no address or browser data with the
matches.</p>
<p>An app with online play gets from this server a ticket that lives for a short time and holds an opaque identifier made from that
account number, so that the app's room server knows you are the same player on every visit. The room server never gets your email
address.</p>
<p>Such an app may keep a record about you on its room server, under that identifier and with no name or email: for example a rating
and counts of the matches you played. It may show one number of the record, such as the rating, to the other players in your room. The
record is kept until it is deleted: from inside the app, where the app offers that, or on your request to {contact}. A deleted record
stays in backups of that database until they expire. So that a match is counted once, the room server also keeps random match numbers,
which hold no identifier.</p>
<p>Stored matches are deleted after 90 days at the latest. They are used only to improve the app's computer players and are not
shared with anyone. To have your matches deleted earlier, write to {contact}.</p>
<p>Этот сервер размещает игру для тестировщиков. Когда вы входите через аккаунт (Google или другого провайдера со страницы входа),
он читает только ваш подтверждённый адрес почты и номер вашей учётной записи у провайдера. Они хранятся в подписанной cookie в вашем
браузере до {days} дней, и, если в игре вы согласились отправлять сыгранные матчи, матчи хранятся вместе с этим адресом. Матчи гостя
адреса не содержат. Больше этот сервер ничего о вас не хранит: ни имени, ни фото, ни IP-адреса или данных браузера вместе с матчами.</p>
<p>Игра с сетевым режимом получает от этого сервера билет, который действует короткое время и содержит идентификатор, вычисленный из
этого номера учётной записи (сам номер по нему не узнать), чтобы сервер игровых комнат узнавал в вас того же игрока при каждом
визите. Адрес вашей почты сервер комнат не получает никогда.</p>
<p>Такая игра может хранить на своём сервере комнат запись о вас под этим идентификатором, без имени и почты: например, рейтинг и
счётчики сыгранных матчей. Одно число из записи, например рейтинг, она может показывать другим игрокам в вашей комнате. Запись хранится,
пока её не удалят: из самой игры, если игра это позволяет, или по вашей просьбе, для этого напишите на {contact}. Удалённая запись
остаётся в резервных копиях этой базы, пока они не устареют. Чтобы засчитать каждый матч один раз, сервер комнат хранит ещё случайные
номера матчей, в них нет никакого идентификатора.</p>
<p>Сохранённые матчи удаляются не позже чем через 90 дней. Они нужны только чтобы улучшать компьютерных игроков и никому не передаются.
Чтобы удалить ваши матчи раньше, напишите на {contact}.</p>
"""


TERMS_TEXT = """<h1>Terms of use / Условия использования</h1>
<p>This is a free app in testing, offered as it is, with no warranty and no promise that it works or stays available. Your progress
and matches may be lost at any update. Play fairly: do not attack the service, overload it or try to read other players' data. Access
may be withdrawn from anybody who does. What is kept about you is on the <a href="/privacy">privacy page</a>. Questions: {contact}.</p>
<p>Это бесплатная игра в стадии тестирования, предоставляется как есть, без гарантий того, что она работает или останется доступной.
Прогресс и матчи могут пропасть при любом обновлении. Играйте честно: не атакуйте сервис, не перегружайте его и не пытайтесь читать
данные других игроков; доступ может быть закрыт тому, кто это делает. Что о вас хранится, написано на
<a href="/privacy">странице о конфиденциальности</a>. Вопросы: {contact}.</p>
"""


def terms_page(contact: str | None) -> bytes:
    """The terms of use: plain HTML, both languages, no script; `contact` is PRIVACY_CONTACT."""
    who = html.escape(contact) if contact else "the operator of this service / владельцу сервиса"
    return SIGNIN_PAGE.format(body=TERMS_TEXT.format(contact=who)).replace("<title>Sign in</title>", "<title>Terms</title>").encode("utf-8")


def privacy_page(contact: str | None, session_days: int) -> bytes:
    """The privacy statement: plain HTML, both languages, no script; `contact` is PRIVACY_CONTACT (an email address or a link text)."""
    who = html.escape(contact) if contact else "the operator of this service / владельцу сервиса"
    return SIGNIN_PAGE.format(body=PRIVACY_TEXT.format(days=session_days, contact=who)).replace(
        "<title>Sign in</title>", "<title>Privacy</title>").encode("utf-8")


REFUSAL_BODY = """<p class="error">This account has no access to this service.<br>У этой учётной записи нет доступа к сервису.</p>
<a class="button quiet" href="/signin">Back / Назад</a>"""


def signin_page(sign_in: SignIn, session: dict | None, failed: bool) -> bytes:
    """The sign-in page: plain HTML of this server in both languages, no script and no resource of another origin."""
    parts = []
    if failed:
        parts.append('<p class="error">Sign-in failed. Try again.<br>Вход не удался. Попробуйте ещё раз.</p>')
    if session is not None and session.get("p") != GUEST:
        parts.append(f"<p>Signed in as / Вы вошли как<br><b>{html.escape(session['e'])}</b></p>")
        parts.append('<a class="button" href="/">Play / Играть</a>')
        parts.append(f'<a class="button quiet" href="{AUTH_SIGNOUT_PATH}">Sign out / Выйти</a>')
    else:
        parts.append("<p>Sign in to play<br>Войдите, чтобы играть</p>")
        for provider in sign_in.providers.values():
            title = html.escape(provider.title)
            parts.append(f'<a class="button" href="{AUTH_PREFIX}{provider.id}/{AUTH_START}">'
                         f"Sign in with {title} / Войти через {title}</a>")
        if sign_in.guests:
            parts.append(f'<a class="button quiet" href="{AUTH_GUEST_PATH}">Play without signing in / Играть без входа</a>')
        parts.append('<p class="note">Only your email address and account number are read.<br>'
                     'Читаются только ваш адрес почты и номер учётной записи.<br>'
                     f'<a href="{PRIVACY_PATH}" style="color:#a9a69f">Privacy / Конфиденциальность</a> · '
                     f'<a href="{TERMS_PATH}" style="color:#a9a69f">Terms / Условия</a></p>')
    return SIGNIN_PAGE.format(body="\n".join(parts)).encode("utf-8")


class StaticHandler(BaseHTTPRequestHandler):
    """GET and HEAD of the files below `root`, with a match store the /matches/ endpoint and with ticket secrets /ticket; `root`,
    `cross_origin_isolation`, `quiet` and the rest below are set by make_server()."""

    root: Path
    cross_origin_isolation = False
    quiet = False
    # b"user:password" a request must present as Basic credentials; None leaves the server open
    basic_credentials: bytes | None = None
    match_store: MatchStore | None = None
    rate_limiter: RateLimiter | None = None
    forwarded_for = False
    # With sign-in every path but /healthz needs a session (Basic is then off: make_server refuses both)
    sign_in: SignIn | None = None
    auth_limiter: RateLimiter | None = None
    # With them (and sign-in) /ticket answers; None: the path is like any other
    ticket_secrets: TicketSecrets | None = None
    ticket_limiter: RateLimiter | None = None
    # b"token" that GET and DELETE of /matches/ accept as `Authorization: Bearer`; None: no token opens them
    collect_token: bytes | None = None
    # PRIVACY_CONTACT: who to write to, named on /privacy
    privacy_contact: str | None = None
    protocol_version = "HTTP/1.1"
    server_version = "BagiWebServe"
    # The Server header names the program and not the Python version
    sys_version = ""

    def version_string(self):
        return self.server_version

    def log_message(self, format, *args):
        if self.quiet:
            return
        # The id of a match is the path of its requests; the line of a refused request (send_error) holds the request line too. A
        # line of sign-in holds the provider's code and the state
        line = format % args
        if (self.match_store is not None and MATCH_PREFIX in line) or AUTH_PREFIX in line:
            return
        super().log_message(format, *args)

    def end_headers(self):
        if self.cross_origin_isolation:
            self.send_header("Cross-Origin-Opener-Policy", "same-origin")
            self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        super().end_headers()

    def do_GET(self):
        self.serve(send_body=True)

    def do_HEAD(self):
        self.serve(send_body=False)

    def current_session(self) -> dict | None:
        """The session of the request (sign-in only). Not cached: one handler serves every request of a kept connection."""
        if self.sign_in is None:
            return None
        return self.sign_in.session(parse_cookies(self.headers.get("Cookie")))

    def tester(self) -> dict | None:
        """{"provider", "email"} of a signed-in visitor, None for a guest or a server without sign-in."""
        session = self.current_session()
        if session is None or session.get("p") == GUEST:
            return None
        return {"provider": session["p"], "email": session["e"]}

    def collector(self) -> bool:
        """True when the request carries MATCH_COLLECT_TOKEN as a bearer token."""
        if self.collect_token is None:
            return False
        scheme, _, token = (self.headers.get("Authorization") or "").strip().partition(" ")
        return scheme.lower() == "bearer" and hmac.compare_digest(token.strip().encode("utf-8", "replace"), self.collect_token)

    def may_collect(self) -> bool:
        """Listing, reading and deleting matches: the collect token, or on a server without sign-in whoever passes authorized() (with
        sign-in any visitor has a session, so a session never opens other people's matches)."""
        return self.collector() or (self.sign_in is None and self.authorized())

    def authorized(self) -> bool:
        """True when the server is open, the request carries the Basic credentials, or (with sign-in) a session. The comparison takes the
        same time whatever prefix is right."""
        if self.sign_in is not None:
            return self.current_session() is not None
        if self.basic_credentials is None:
            return True
        scheme, _, token = (self.headers.get("Authorization") or "").strip().partition(" ")
        if scheme.lower() != "basic":
            return False
        try:
            presented = base64.b64decode(token.strip(), validate=True)
        except (binascii.Error, ValueError):
            return False
        return hmac.compare_digest(presented, self.basic_credentials)

    def send_unauthorized(self, send_body: bool, close: bool = False):
        if self.sign_in is not None:
            path = urlsplit(self.path).path
            # A page the browser opens goes to the sign-in; a file the page loads, a post or a collector gets a plain 401
            if self.command in ("GET", "HEAD") and (path == "/" or path.endswith(".html")) and not self.collector_asked():
                self.send_redirect(SIGNIN_PATH, send_body, close=close)
                return
            self.send_text(HTTPStatus.UNAUTHORIZED, "sign in required", send_body, close=close)
            return
        body = b"authorization required"
        self.send_response(HTTPStatus.UNAUTHORIZED)
        self.send_header("WWW-Authenticate", f'Basic realm="{BASIC_AUTH_REALM}", charset="UTF-8"')
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        if close:
            self.send_header("Connection", "close")
        self.end_headers()
        if send_body:
            self.wfile.write(body)

    def match_segments(self) -> list[str] | None:
        """The segments after /matches/ of the request path (cut on "/" as they are, nothing decoded: `%2f` is then no separator and
        no hex digit), None for a path that is not below /matches or a server with no match store."""
        if self.match_store is None:
            return None
        parts = urlsplit(self.path).path.split("/")
        return parts[2:] if parts[:2] == ["", MATCH_SEGMENT] else None

    def do_unsupported(self):
        if not self.authorized():
            # The body of a POST is not read, as below
            self.send_unauthorized(send_body=True, close=True)
            return
        # The body of a POST is not read, so on a kept connection it would be parsed as the next request
        self.send_response(HTTPStatus.METHOD_NOT_ALLOWED)
        self.send_header("Allow", STATIC_ALLOW if self.match_segments() is None else MATCH_ALLOW)
        # send_header("Connection", "close") also sets close_connection
        self.send_header("Connection", "close")
        self.send_header("Content-Length", "0")
        self.end_headers()

    def __getattr__(self, name):
        # Every method other than GET and HEAD (TRACE and CONNECT included, and a made-up one) is 405, not the 501 page of the base class
        if name.startswith("do_"):
            return self.do_unsupported
        raise AttributeError(name)

    def do_POST(self):
        """POST /matches/<id>/<index>: one piece of a match log (check_piece(), MatchStore.put()). The answers are 200 (stored, or the same
        bytes again), 400 (path or body), 401, 409 (the piece is stored with other bytes), 411 (no Content-Length, or chunked), 413 (above
        MATCH_BODY_MAX_BYTES, refused before the body is read), 429 (the address posted MATCH_RATE_LIMIT times in the window), 507 (the
        cap is reached, or the store could not write). A refusal that leaves the body unread closes the connection, as a 405 does.
        Anything else is as for any other method."""
        segments = self.match_segments()
        if segments is None:
            self.do_unsupported()
            return
        if not self.authorized():
            self.send_unauthorized(send_body=True, close=True)
            return
        if len(segments) != 2 or not MATCH_ID_PATTERN.fullmatch(segments[0]) or not MATCH_INDEX_PATTERN.fullmatch(segments[1]):
            self.send_text(HTTPStatus.BAD_REQUEST, "bad path", True, close=True)
            return
        # Every post with a good path counts, whatever its body: a flood of bad bodies is limited too
        wait = self.rate_limiter.check(self.client_key())
        if wait:
            self.send_text(HTTPStatus.TOO_MANY_REQUESTS, "too many posts", True, close=True, headers=(("Retry-After", str(wait)),))
            return
        body = self.read_body()
        if body is None:
            return
        index = int(segments[1])
        problem = check_piece(body, index, self.match_store.versions)
        if problem is not None:
            self.send_text(HTTPStatus.BAD_REQUEST, problem, True)
            return
        status, text = self.match_store.put(segments[0], index, body, self.tester())
        self.send_text(status, text, True)

    def do_DELETE(self):
        """DELETE /matches/<id>: removes the match, 200 when it was there, 404 when not, 400 for a malformed id. Any other path below
        /matches/ (a piece, the list) is 405. The connection closes after the answer: a body sent with it is not read."""
        segments = self.match_segments()
        if segments is None or len(segments) != 1 or not segments[0]:
            self.do_unsupported()
            return
        if not self.may_collect():
            self.send_unauthorized(send_body=True, close=True)
            return
        if not MATCH_ID_PATTERN.fullmatch(segments[0]):
            self.send_text(HTTPStatus.BAD_REQUEST, "bad path", True, close=True)
            return
        removed = self.match_store.delete(segments[0])
        if removed is None:
            self.send_text(HTTPStatus.INSUFFICIENT_STORAGE, "store failed", True, close=True)
        elif removed:
            self.send_text(HTTPStatus.OK, "deleted", True, close=True)
        else:
            self.send_text(HTTPStatus.NOT_FOUND, "not found", True, close=True)

    def client_key(self) -> str:
        """The address the rate limit counts: the socket peer, or with MATCH_FORWARDED_FOR=1 the last entry of X-Forwarded-For when it is
        an address (the edge of the platform appends the client; an entry before it is whatever the client wrote, and a client that
        reaches the server directly would dodge the limit if the first one counted)."""
        if self.forwarded_for:
            hops = self.headers.get_all("X-Forwarded-For", [])
            try:
                return str(ipaddress.ip_address(hops[-1].split(",")[-1].strip())) if hops else self.client_address[0]
            except ValueError:
                pass
        return self.client_address[0]

    def serve_match(self, segments: list[str], send_body: bool):
        """GET and HEAD below /matches/: the list `/matches/` and a piece `/matches/<id>/<index>.jsonl`; any other name is 404."""
        store = self.match_store
        if segments == [""]:
            self.send_bytes(json.dumps({"matches": store.list_matches()}).encode("utf-8"), "application/json", send_body)
            return
        body = None
        if len(segments) == 2 and MATCH_ID_PATTERN.fullmatch(segments[0]) and is_piece_name(segments[1]):
            body = store.read_piece(segments[0], int(segments[1][:-len(MATCH_PIECE_SUFFIX)]))
        if body is None:
            self.send_text(HTTPStatus.NOT_FOUND, "not found", send_body)
            return
        self.send_bytes(body, MATCH_CONTENT_TYPE, send_body)

    def read_body(self) -> bytes | None:
        """The body of the request, or None after the refusal was sent (or the client left). Exactly Content-Length bytes are read."""
        if self.headers.get("Transfer-Encoding") is not None:
            self.send_text(HTTPStatus.LENGTH_REQUIRED, "chunked bodies are not taken", True, close=True)
            return None
        lengths = self.headers.get_all("Content-Length", [])
        if not lengths:
            self.send_text(HTTPStatus.LENGTH_REQUIRED, "Content-Length is required", True, close=True)
            return None
        if len(lengths) != 1 or not re.fullmatch(r"[0-9]{1,9}", lengths[0].strip()):
            self.send_text(HTTPStatus.BAD_REQUEST, "bad Content-Length", True, close=True)
            return None
        length = int(lengths[0])
        if length > MATCH_BODY_MAX_BYTES:
            self.send_text(HTTPStatus.REQUEST_ENTITY_TOO_LARGE, "too large", True, close=True)
            return None
        # A client that stops sending must not hold the thread for ever
        self.connection.settimeout(MATCH_BODY_TIMEOUT_SECONDS)
        try:
            body = self.rfile.read(length)
        except OSError:
            body = b""
        self.connection.settimeout(None)
        if len(body) != length:
            self.close_connection = True
            return None
        return body

    def serve(self, send_body: bool):
        url_path = urlsplit(self.path).path
        if url_path == HEALTH_PATH:
            self.send_text(HTTPStatus.OK, "ok", send_body)
            return
        if url_path == TERMS_PATH:
            self.send_bytes(terms_page(self.privacy_contact), "text/html; charset=utf-8", send_body,
                            headers=(("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; frame-ancestors 'none'"),))
            return
        if url_path == PRIVACY_PATH:
            days = self.sign_in.session_seconds // (24 * 3600) if self.sign_in is not None else SESSION_DAYS_DEFAULT
            self.send_bytes(privacy_page(self.privacy_contact, days), "text/html; charset=utf-8", send_body,
                            headers=(("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; frame-ancestors 'none'"),))
            return
        if self.sign_in is not None and (url_path == SIGNIN_PATH or url_path.startswith(AUTH_PREFIX)):
            self.serve_sign_in(url_path, send_body)
            return
        if self.ticket_secrets is not None and url_path == TICKET_PATH:
            self.serve_ticket(send_body)
            return
        segments = self.match_segments()
        if segments is not None:
            if not self.may_collect():
                self.send_unauthorized(send_body)
                return
            self.serve_match(segments, send_body)
            return
        if not self.authorized():
            self.send_unauthorized(send_body)
            return
        path = resolve_path(self.root, url_path)
        if path is not None and path.is_dir():
            path = path / INDEX_NAME if path == self.root else None
        # name.gz and name.br are variants of name, not files of their own
        if path is None or not path.is_file() or path.name.endswith(VARIANT_SUFFIXES):
            self.send_text(HTTPStatus.NOT_FOUND, "not found", send_body)
            return
        self.send_file(path, send_body)

    def collector_asked(self) -> bool:
        return (self.headers.get("Authorization") or "").strip().lower().startswith("bearer")

    def serve_sign_in(self, url_path: str, send_body: bool):
        """/signin (the page; `?failed=1` after a failed sign-in), /auth/<provider>/start (away to the provider with a signed state
        cookie), /auth/<provider>/callback (the provider sends the visitor back: the state is checked, the provider verifies the account,
        the session cookie is set), /auth/guest (a guest session, unless guests are off), /auth/signout (the session cookie is cleared).
        Start, callback and guest are rate limited per client address."""
        sign_in = self.sign_in
        query = {key: values[0] for key, values in parse_qs(urlsplit(self.path).query, max_num_fields=8).items()}
        if url_path == SIGNIN_PATH:
            self.send_bytes(signin_page(sign_in, self.current_session(), query.get("failed") == "1"), "text/html; charset=utf-8", send_body,
                            headers=(("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; form-action 'none'; "
                                                                 "frame-ancestors 'none'"),))
            return
        if url_path == AUTH_SIGNOUT_PATH:
            self.send_redirect(SIGNIN_PATH, send_body, cookies=(sign_in.cookie(SESSION_COOKIE, "", 0),))
            return
        segments = url_path[len(AUTH_PREFIX):].split("/")
        guest = url_path == AUTH_GUEST_PATH
        provider = sign_in.providers.get(segments[0]) if len(segments) == 2 and segments[1] in (AUTH_START, AUTH_CALLBACK) else None
        if not (guest and sign_in.guests) and provider is None:
            self.send_text(HTTPStatus.NOT_FOUND, "not found", send_body)
            return
        wait = self.auth_limiter.check(self.client_key())
        if wait:
            self.send_text(HTTPStatus.TOO_MANY_REQUESTS, "too many sign-ins", send_body, headers=(("Retry-After", str(wait)),))
            return
        if guest:
            self.send_redirect("/", send_body, cookies=(sign_in.session_cookie(GUEST, None),))
            return
        redirect_uri = sign_in.redirect_uri(provider)
        state_path = f"{AUTH_PREFIX}{provider.id}/"
        if segments[1] == AUTH_START:
            state, nonce = secrets.token_urlsafe(24), secrets.token_urlsafe(24)
            token = sign_in.sign({"s": state, "n": nonce, "x": int(sign_in.clock()) + STATE_SECONDS})
            self.send_redirect(provider.authorize_url(state, nonce, redirect_uri), send_body,
                               cookies=(sign_in.cookie(STATE_COOKIE, token, STATE_SECONDS, state_path),))
            return
        expected = sign_in.unsign(parse_cookies(self.headers.get("Cookie")).get(STATE_COOKIE))
        identity = None
        if (expected is not None and isinstance(expected.get("s"), str) and isinstance(expected.get("n"), str)
                and hmac.compare_digest(query.get("state", "").encode("utf-8", "replace"), expected["s"].encode("utf-8"))):
            identity = provider.identity(query, expected["n"], redirect_uri, sign_in.clock())
        clear_state = sign_in.cookie(STATE_COOKIE, "", 0, state_path)
        if identity is None:
            self.send_redirect(f"{SIGNIN_PATH}?failed=1", send_body, cookies=(clear_state,))
            return
        if not sign_in.allows(identity.email):
            # The page names no email: it answers whoever holds a verified account of a provider
            self.send_bytes(SIGNIN_PAGE.format(body=REFUSAL_BODY).encode("utf-8"), "text/html; charset=utf-8", send_body,
                            status=HTTPStatus.FORBIDDEN,
                            headers=(("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; frame-ancestors 'none'"),
                                     ("Set-Cookie", clear_state)))
            return
        self.send_redirect("/", send_body, cookies=(clear_state, sign_in.session_cookie(provider.id, identity)))

    def serve_ticket(self, send_body: bool):
        """GET /ticket: 200 {"ticket", "expires" (unix seconds)}, a new single-use ticket of the account of the session. 401 with no
        session, or one that names no account (made before the cookie kept it: signing in again helps), 403 for a guest, 429 with
        Retry-After for an account that asked too often. Never cached, and no CORS header: only a page of this origin can read it."""
        session = self.current_session()
        if session is None:
            self.send_text(HTTPStatus.UNAUTHORIZED, "sign in required", send_body)
            return
        if session.get("p") == GUEST:
            self.send_text(HTTPStatus.FORBIDDEN, "a guest has no account", send_body)
            return
        subject = session.get("s")
        if not isinstance(subject, str) or not subject:
            self.send_text(HTTPStatus.UNAUTHORIZED, "sign in again", send_body)
            return
        account = account_id(self.ticket_secrets.account, session["p"], subject)
        # By account, not by address: more sessions of one account get no more tickets
        wait = self.ticket_limiter.check(account)
        if wait:
            self.send_text(HTTPStatus.TOO_MANY_REQUESTS, "too many tickets", send_body, headers=(("Retry-After", str(wait)),))
            return
        expires = int(self.sign_in.clock()) + TICKET_SECONDS
        ticket = make_room_ticket(self.ticket_secrets.ticket, account, secrets.token_hex(TICKET_NONCE_BYTES), expires)
        self.send_bytes(json.dumps({"ticket": ticket, "expires": expires}).encode("ascii"), "application/json", send_body)

    def send_redirect(self, location: str, send_body: bool, cookies: tuple = (), close: bool = False):
        """303 to `location` with `Set-Cookie` for each of `cookies`; never cached."""
        headers = [("Location", location)] + [("Set-Cookie", cookie) for cookie in cookies]
        self.send_text(HTTPStatus.SEE_OTHER, "see other", send_body, close=close, headers=tuple(headers))

    def choose_variant(self, path: Path) -> tuple[Path, str | None, bool]:
        """The file to send, its Content-Encoding (None for the plain file) and whether the file has variants at all."""
        allowed = accepted_encodings(self.headers.get("Accept-Encoding"))
        chosen: tuple[Path, str | None] = (path, None)
        has_variants = False
        for coding, suffix in ENCODINGS:
            variant = path.with_name(path.name + suffix)
            if not variant.is_file():
                continue
            # ENCODINGS is in the order of preference: the first variant the request accepts wins
            if chosen[1] is None and coding in allowed:
                chosen = (variant, coding)
            has_variants = True
        return chosen[0], chosen[1], has_variants

    def send_file(self, path: Path, send_body: bool):
        source, coding, has_variants = self.choose_variant(path)
        try:
            stream = source.open("rb")
        except OSError:
            self.send_text(HTTPStatus.NOT_FOUND, "not found", send_body)
            return
        with stream:
            info = os.fstat(stream.fileno())
            # The tag changes with the content and with the encoding chosen, so a cache never mixes the two
            etag = f'"{info.st_mtime_ns:x}-{info.st_size:x}-{coding or "identity"}"'
            headers = [("ETag", etag), ("Cache-Control", NO_CACHE), ("Last-Modified", formatdate(info.st_mtime, usegmt=True))]
            if has_variants:
                headers.append(("Vary", "Accept-Encoding"))
            not_modified = etag_matches(self.headers.get("If-None-Match"), etag)
            body_size = info.st_size if send_body and not not_modified else 0
            # Windows refuses to remove or replace an open file, and whoever holds a whole answer may do either at once, so the file
            # is closed before the write that completes it: the headers when no body follows them
            if not body_size:
                stream.close()
            if not_modified:
                self.send_response(HTTPStatus.NOT_MODIFIED)
                for name, value in headers:
                    self.send_header(name, value)
                self.end_headers()
                return
            self.send_response(HTTPStatus.OK)
            self.send_header("Content-Type", content_type_of(path.name))
            if coding:
                self.send_header("Content-Encoding", coding)
            self.send_header("Content-Length", str(info.st_size))
            for name, value in headers:
                self.send_header(name, value)
            self.end_headers()
            if body_size:
                self.send_content(stream, body_size)

    def send_content(self, stream, size: int):
        """Writes the first `size` bytes of the file `stream`, the Content-Length already sent, and closes it before the last piece
        goes out. A file that got shorter meanwhile ends the connection, so the client sees a cut answer and waits for no more."""
        try:
            while size:
                piece = stream.read(min(size, COPY_CHUNK))
                if not piece:
                    self.close_connection = True
                    return
                size -= len(piece)
                if not size:
                    stream.close()
                self.wfile.write(piece)
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
            self.close_connection = True

    def send_text(self, status: HTTPStatus, text: str, send_body: bool, close: bool = False, headers: tuple = ()):
        self.send_bytes(text.encode("utf-8"), "text/plain; charset=utf-8", send_body, status, close, headers)

    def send_bytes(self, body: bytes, content_type: str, send_body: bool, status: HTTPStatus = HTTPStatus.OK, close: bool = False,
                   headers: tuple = ()):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        for name, value in headers:
            self.send_header(name, value)
        if close:
            self.send_header("Connection", "close")
        self.end_headers()
        if send_body:
            self.wfile.write(body)


def make_server(root: Path, host: str = DEFAULT_HOST, port: int = DEFAULT_PORT, cross_origin_isolation: bool = False,
                quiet: bool = False, basic_auth: tuple[str, str] | None = None, match_store: Path | None = None,
                match_versions: tuple[int, int] | None = None,
                match_store_max_bytes: int = MATCH_STORE_MAX_MB_DEFAULT << 20, match_forwarded_for: bool = False,
                clock=time.time, sign_in: SignIn | None = None, collect_token: str | None = None,
                privacy_contact: str | None = None, ticket_secrets: TicketSecrets | None = None) -> ThreadingHTTPServer:
    """A server for `root`; port 0 takes a free one (server.server_address[1]). `basic_auth` is (user, password) or None for an open
    server. `match_store` is the folder of the /matches/ endpoint (None: the endpoint is off), `match_versions` the (lowest, highest)
    `version` a match log may start with, `match_store_max_bytes` the cap of all pieces, `match_forwarded_for` whether the rate limit
    trusts X-Forwarded-For (the sign-in limit too), `clock` the time of the rate limits and of the sweep (seconds). The folder is
    created and swept at once; MatchStoreError when it cannot be written. `sign_in` turns on the sign-in (not with `basic_auth`:
    ValueError), `collect_token` opens listing, reading and deleting matches as a bearer token, `ticket_secrets` turns on /ticket
    (only with `sign_in`: ValueError). The caller runs serve_forever() and shutdown(), then server_close()."""
    if sign_in is not None and basic_auth:
        raise ValueError("sign-in and Basic auth exclude each other")
    if ticket_secrets is not None and sign_in is None:
        raise ValueError("tickets need sign-in")
    store = MatchStore(match_store, match_versions, match_store_max_bytes) if match_store is not None else None
    handler = type("Handler", (StaticHandler,), {
        "root": root.resolve(),
        "cross_origin_isolation": cross_origin_isolation,
        "quiet": quiet,
        "basic_credentials": f"{basic_auth[0]}:{basic_auth[1]}".encode("utf-8") if basic_auth else None,
        "match_store": store,
        "rate_limiter": RateLimiter(MATCH_RATE_LIMIT, MATCH_RATE_WINDOW_SECONDS, clock) if store is not None else None,
        "forwarded_for": match_forwarded_for,
        "sign_in": sign_in,
        "auth_limiter": RateLimiter(AUTH_RATE_LIMIT, AUTH_RATE_WINDOW_SECONDS, clock) if sign_in is not None else None,
        "ticket_secrets": ticket_secrets,
        "ticket_limiter": RateLimiter(TICKET_RATE_LIMIT, TICKET_RATE_WINDOW_SECONDS, clock) if ticket_secrets is not None else None,
        "collect_token": collect_token.encode("utf-8") if collect_token else None,
        "privacy_contact": privacy_contact or None,
    })
    server = MatchServer((host, port), handler)
    if store is not None:
        store.sweep(clock())
        server.start_sweeper(store, clock)
    return server


def env_flag(environ, name: str) -> bool | None:
    """True or False for a variable that says 1/true/yes/on or 0/false/no/off, None for one that is unset, empty or says anything else."""
    value = environ.get(name, "").strip().lower()
    if value in ("1", "true", "yes", "on"):
        return True
    if value in ("0", "false", "no", "off"):
        return False
    return None


def basic_auth_from(environ, error) -> tuple[str, str] | None:
    """(user, password) from BASIC_AUTH_USER and BASIC_AUTH_PASSWORD, None when neither is set. `error(message)` is called (and does not
    return) for one without the other, an empty one, or a user with a colon, which a browser cannot send."""
    user = environ.get(BASIC_AUTH_USER_VARIABLE, "")
    password = environ.get(BASIC_AUTH_PASSWORD_VARIABLE, "")
    if not user and not password:
        return None
    if not user or not password:
        error(f"{BASIC_AUTH_USER_VARIABLE} and {BASIC_AUTH_PASSWORD_VARIABLE} must be set together and not empty")
    if ":" in user:
        error(f"{BASIC_AUTH_USER_VARIABLE} must not contain a colon")
    return user, password


def allow_from(text: str, error) -> tuple[str, ...] | None:
    """The lower-case emails of SIGNIN_ALLOW (separated by commas, semicolons or white space), None when it is empty. An entry that is
    no email is `error`, which does not return: a typo must not turn into a list that locks everybody out unseen, or into none."""
    emails = []
    for entry in SIGNIN_ALLOW_SEPARATORS.split(text.strip()):
        email = entry.lower()
        if email and email not in emails:
            if email.count("@") != 1 or email.startswith("@") or email.endswith("@") or len(email) > EMAIL_MAX_CHARS:
                error(f"{SIGNIN_ALLOW_VARIABLE} holds an entry that is not an email address")
            emails.append(email)
    return tuple(emails) or None


HOST_LABEL = re.compile(r"[A-Za-z0-9]([A-Za-z0-9-]{0,61}[A-Za-z0-9])?")


def public_host_is_valid(netloc: str) -> bool:
    """Whether the authority of a public address is a host and an optional port: a DNS name, an IPv4 address or a bracketed IPv6
    literal, no user info. Checked here because urlsplit rejects a malformed bracket only on newer Pythons."""
    if netloc.startswith("["):
        literal, closing, rest = netloc[1:].partition("]")
        try:
            ipaddress.IPv6Address(literal)
        except ValueError:
            return False
        host_ok, port = bool(closing), rest
    else:
        host, _, port = netloc.partition(":")
        host_ok = bool(host) and len(host) <= 253 and all(HOST_LABEL.fullmatch(label) for label in host.split("."))
        port = f":{port}" if ":" in netloc else ""
    if not host_ok:
        return False
    return not port or (port.startswith(":") and port[1:].isascii() and port[1:].isdecimal() and int(port[1:]) < 65536)


def sign_in_from(environ, host: str, port: int, basic_auth, error) -> dict | None:
    """The settings of the sign-in from the environment, None when no provider and no fake is set: {"providers": [(id, title, client
    id, secret)], "fake_email", "public_url", "secret", "session_seconds", "guests", "allow"} (`allow`: a tuple of lower-case emails, None
    when SIGNIN_ALLOW is not set; guests are then off). `error(message)` is called (and does not return)
    for a provider with half a client, sign-in together with Basic auth, a missing or short secret, a PUBLIC_URL that is not https (or
    http on a loopback host), and the fake outside a loopback host or on Railway."""
    providers = []
    for id_, title, prefix, _ in PROVIDERS:
        client_id = environ.get(f"{prefix}_CLIENT_ID", "").strip()
        secret = environ.get(f"{prefix}_CLIENT_SECRET", "").strip()
        if bool(client_id) != bool(secret):
            error(f"{prefix}_CLIENT_ID and {prefix}_CLIENT_SECRET must be set together")
        if client_id:
            providers.append((id_, client_id, secret))
    fake_email = environ.get(SIGNIN_FAKE_EMAIL_VARIABLE, "").strip()
    if not providers and not fake_email:
        return None
    if basic_auth:
        error(f"sign-in and {BASIC_AUTH_USER_VARIABLE} / {BASIC_AUTH_PASSWORD_VARIABLE} exclude each other: remove one")
    if fake_email:
        if not is_local_only(host, environ):
            error(f"{SIGNIN_FAKE_EMAIL_VARIABLE} is for local tests only: --host must be a loopback address, and not on Railway")
        if "@" not in fake_email or len(fake_email) > EMAIL_MAX_CHARS:
            error(f"{SIGNIN_FAKE_EMAIL_VARIABLE} must be an email address")
    public_url = environ.get(PUBLIC_URL_VARIABLE, "").strip().rstrip("/")
    if not public_url and fake_email and not providers:
        public_url = f"http://{'[::1]' if host == '::1' else host}:{port}"
    try:
        parts = urlsplit(public_url)
    except ValueError:
        error(f"{PUBLIC_URL_VARIABLE} must be the https:// address of the service")
    local = parts.hostname in LOOPBACK_HOSTS
    if (parts.scheme not in ("https", "http") or (parts.scheme == "http" and not local) or not public_host_is_valid(parts.netloc)
            or parts.path or parts.query or parts.fragment):
        error(f"{PUBLIC_URL_VARIABLE} must be the https:// address of the service with no path (http:// only for localhost), "
              f"not {public_url!r}")
    secret = environ.get(SESSION_SECRET_VARIABLE, "")
    if not secret and fake_email and not providers:
        secret = secrets.token_urlsafe(32)
    if len(secret) < SECRET_MIN_CHARS:
        error(f"{SESSION_SECRET_VARIABLE} must hold at least {SECRET_MIN_CHARS} characters")
    days = environ.get(SESSION_DAYS_VARIABLE, "").strip() or str(SESSION_DAYS_DEFAULT)
    if not re.fullmatch(r"[0-9]{1,3}", days) or not 1 <= int(days) <= SESSION_DAYS_MAX:
        error(f"{SESSION_DAYS_VARIABLE} must be a whole number of days, 1 to {SESSION_DAYS_MAX}, not {days!r}")
    guests = env_flag(environ, SIGNIN_GUESTS_VARIABLE)
    allow = allow_from(environ.get(SIGNIN_ALLOW_VARIABLE, ""), error)
    return {"providers": providers, "fake_email": fake_email or None, "public_url": public_url, "secret": secret.encode("utf-8"),
            "session_seconds": int(days) * 24 * 3600, "guests": guests is not False and allow is None, "allow": allow}


def make_sign_in(settings: dict, clock=time.time) -> SignIn:
    """The SignIn of the settings of sign_in_from()."""
    makers = {id_: make for id_, _, _, make in PROVIDERS}
    providers = [makers[id_](client_id, secret) for id_, client_id, secret in settings["providers"]]
    if settings["fake_email"]:
        providers.append(FakeProvider(settings["fake_email"]))
    return SignIn(providers, settings["public_url"], settings["secret"], settings["session_seconds"], settings["guests"], clock,
                  frozenset(settings["allow"]) if settings["allow"] else None)


def collect_token_from(environ, error) -> str | None:
    token = environ.get(MATCH_COLLECT_TOKEN_VARIABLE, "").strip()
    if token and len(token) < SECRET_MIN_CHARS:
        error(f"{MATCH_COLLECT_TOKEN_VARIABLE} must hold at least {SECRET_MIN_CHARS} characters")
    return token or None


def ticket_secrets_from(environ, sign_in: dict | None, error) -> TicketSecrets | None:
    """The secrets of /ticket, None when neither variable is set. `sign_in` is what sign_in_from() returned. `error(message)` is called
    (and does not return) for one without the other, a short one, tickets without sign-in, and a secret used twice: whoever holds the
    ticket secret (the room server does) must not be able to sign a session or to trace an account id. The values are taken byte for
    byte, as the room server takes the ticket secret, and no message holds one."""
    ticket = environ.get(TICKET_SECRET_VARIABLE, "")
    account = environ.get(ACCOUNT_ID_SECRET_VARIABLE, "")
    if not ticket and not account:
        return None
    if not ticket or not account:
        error(f"{TICKET_SECRET_VARIABLE} and {ACCOUNT_ID_SECRET_VARIABLE} must be set together")
    for name, value in ((TICKET_SECRET_VARIABLE, ticket), (ACCOUNT_ID_SECRET_VARIABLE, account)):
        if len(value) < SECRET_MIN_CHARS:
            error(f"{name} must hold at least {SECRET_MIN_CHARS} characters")
    if sign_in is None:
        error(f"{TICKET_SECRET_VARIABLE} and {ACCOUNT_ID_SECRET_VARIABLE} need the sign-in: a ticket names a signed-in account")
    # surrogateescape gives back the bytes of the environment, also those that are not UTF-8
    made = TicketSecrets(ticket.encode("utf-8", "surrogateescape"), account.encode("utf-8", "surrogateescape"))
    if made.ticket == made.account or sign_in["secret"] in made:
        error(f"{TICKET_SECRET_VARIABLE}, {ACCOUNT_ID_SECRET_VARIABLE} and {SESSION_SECRET_VARIABLE} must differ from each other")
    return made


def match_versions_from(text: str, error) -> tuple[int, int] | None:
    """(lowest, highest) from `N` or `N-M` (the value of MATCH_LOG_VERSIONS), None when empty. `error(message)` is called for anything else."""
    text = text.strip()
    if not text:
        return None
    found = MATCH_VERSIONS_PATTERN.fullmatch(text)
    low = int(found[1]) if found else 0
    high = int(found[2]) if found and found[2] is not None else low
    if not found or low > high:
        error(f"{MATCH_LOG_VERSIONS_VARIABLE} must be N or N-M with N <= M, not {text!r}")
    return low, high


def read_manifest(root: Path) -> dict:
    """manifest.json of `root`; empty when there is none or it is not a JSON object."""
    try:
        manifest = json.loads((root / MANIFEST_NAME).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}
    return manifest if isinstance(manifest, dict) else {}


def manifest_threads(root: Path) -> bool | None:
    """The `threads` member of manifest.json in `root`: True or False, None when there is no manifest, it cannot be read or it has no boolean `threads`."""
    threads = read_manifest(root).get("threads")
    return threads if isinstance(threads, bool) else None


def manifest_editor(root: Path) -> bool:
    """Whether `root` holds a page with the editor, which needs editor_door(): a build's marker lies there or manifest.json says
    `editor`. A manifest that is there but cannot be read counts too, since nothing then says the page has no editor."""
    if any(root.glob(f"*{EDITOR_MARKER_SUFFIX}")):
        return True
    try:
        manifest = json.loads((root / MANIFEST_NAME).read_text(encoding="utf-8"))
    except FileNotFoundError:
        return False
    except (OSError, ValueError):
        return True
    return not isinstance(manifest, dict) or bool(manifest.get("editor"))


def editor_door(basic_auth: tuple[str, str] | None, sign_in: dict | None) -> str | None:
    """The access control an editor page may be published behind, from what basic_auth_from() and sign_in_from() returned: Basic, or
    sign-in with an allowlist; None when there is neither. Sign-in without SIGNIN_ALLOW lets in any account and guests, so it is no
    access control. build_and_deploy.py asks the same about the variables of a service."""
    if basic_auth:
        return "Basic auth"
    if sign_in and sign_in["allow"]:
        return "sign-in with an allowlist"
    return None


def is_local_only(host: str, environ) -> bool:
    """Whether a server on `host` with this environment answers this machine only: a loopback address, and not on Railway."""
    return host in LOOPBACK_HOSTS and not any(environ.get(marker) for marker in RAILWAY_MARKERS)


def decide_cross_origin_isolation(explicit: bool | None, source: str | None, root: Path) -> tuple[bool, str]:
    """Whether to send the two headers, and why. `explicit` is the answer of a switch or of COOP_COEP (None when neither was given) and
    `source` names it; then the manifest of `root`; with neither, on."""
    if explicit is not None:
        return explicit, f"{source} says so"
    threads = manifest_threads(root)
    if threads is not None:
        return threads, f"{MANIFEST_NAME} says threads: {'true' if threads else 'false'}, a {'threaded' if threads else 'single-thread'} build"
    return True, f"no {MANIFEST_NAME} in {root} (or it is not valid JSON, or has no boolean threads): on by default, the web build is threaded"


def parse_args(argv: list[str] | None = None, environ=None) -> argparse.Namespace:
    """The arguments. `cross_origin_isolation` is True, False or None (not asked: decide_cross_origin_isolation() reads the manifest);
    `isolation_source` names the switch or the variable that asked."""
    environ = os.environ if environ is None else environ
    parser = argparse.ArgumentParser(description="Serve the folder made by package.py.")
    parser.add_argument("--root", type=Path, default=Path("dist"), help="folder to serve (default: dist)")
    parser.add_argument("--host", default=DEFAULT_HOST, help=f"address to listen on (default: {DEFAULT_HOST})")
    parser.add_argument("--port", type=int, default=int(environ.get("PORT") or DEFAULT_PORT), help="default: $PORT, else 8080")
    isolation = parser.add_mutually_exclusive_group()
    isolation.add_argument("--cross-origin-isolation", dest="cross_origin_isolation", action="store_const", const=True, default=None,
                           help="send Cross-Origin-Opener-Policy and Cross-Origin-Embedder-Policy (also COOP_COEP=1); "
                                "without a switch or the variable the `threads` member of manifest.json decides, and without one the headers are sent")
    isolation.add_argument("--no-cross-origin-isolation", dest="cross_origin_isolation", action="store_const", const=False,
                           help="do not send them (also COOP_COEP=0): a threaded page then shows its message instead of starting")
    parser.add_argument("--quiet", action="store_true", help="no access log")
    args = parser.parse_args(argv)
    args.basic_auth = basic_auth_from(environ, parser.error)
    store = environ.get(MATCH_STORE_VARIABLE, "").strip()
    args.match_store = Path(store) if store else None
    megabytes = environ.get(MATCH_STORE_MAX_MB_VARIABLE, "").strip() or str(MATCH_STORE_MAX_MB_DEFAULT)
    if not re.fullmatch(r"[0-9]{1,9}", megabytes) or int(megabytes) < 1:
        parser.error(f"{MATCH_STORE_MAX_MB_VARIABLE} must be a whole number of megabytes, 1 or more, not {megabytes!r}")
    args.match_store_max_bytes = int(megabytes) << 20
    args.match_forwarded_for = bool(env_flag(environ, MATCH_FORWARDED_FOR_VARIABLE))
    args.match_versions = match_versions_from(environ.get(MATCH_LOG_VERSIONS_VARIABLE, ""), parser.error)
    args.sign_in = sign_in_from(environ, args.host, args.port, args.basic_auth, parser.error)
    args.collect_token = collect_token_from(environ, parser.error)
    args.ticket_secrets = ticket_secrets_from(environ, args.sign_in, parser.error)
    args.privacy_contact = environ.get(PRIVACY_CONTACT_VARIABLE, "").strip() or None
    args.isolation_source = None
    if args.cross_origin_isolation is not None:
        args.isolation_source = "--cross-origin-isolation" if args.cross_origin_isolation else "--no-cross-origin-isolation"
    else:
        args.cross_origin_isolation = env_flag(environ, COOP_COEP_VARIABLE)
        if args.cross_origin_isolation is not None:
            args.isolation_source = f"{COOP_COEP_VARIABLE}={'1' if args.cross_origin_isolation else '0'}"
    return args


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    if not args.root.is_dir():
        print(f"serve.py: {args.root} is not a folder", file=sys.stderr)
        return 1
    if manifest_editor(args.root) and not editor_door(args.basic_auth, args.sign_in) and not is_local_only(args.host, os.environ):
        print(f"serve.py: {args.root} holds an editor page, which needs access control: set {BASIC_AUTH_USER_VARIABLE} and "
              f"{BASIC_AUTH_PASSWORD_VARIABLE}, or the sign-in with {SIGNIN_ALLOW_VARIABLE} (tools/web/ACCESS.md). Without it the page "
              "is served to this machine only: --host 127.0.0.1, outside Railway", file=sys.stderr)
        return 1
    isolation, reason = decide_cross_origin_isolation(args.cross_origin_isolation, args.isolation_source, args.root)
    try:
        server = make_server(args.root, args.host, args.port, isolation, args.quiet, args.basic_auth, args.match_store,
                             args.match_versions, args.match_store_max_bytes, args.match_forwarded_for,
                             sign_in=make_sign_in(args.sign_in) if args.sign_in else None, collect_token=args.collect_token,
                             privacy_contact=args.privacy_contact, ticket_secrets=args.ticket_secrets)
    except MatchStoreError as error:
        print(f"serve.py: {error}", file=sys.stderr)
        return 1
    # No password, secret, token or email is ever printed
    access = "password required" if args.basic_auth else "open"
    if args.sign_in:
        names = [id_ for id_, _, _ in args.sign_in["providers"]] + ([FAKE_PROVIDER] if args.sign_in["fake_email"] else [])
        door = " or as a guest" if args.sign_in["guests"] else " (allowlist on)" if args.sign_in["allow"] else ""
        access = f"sign-in with {', '.join(names)}{door} ({args.sign_in['public_url']})"
    store = "off"
    if args.match_store is not None:
        store = str(args.match_store)
        if args.match_versions is None:
            store += f" (WARNING: {MATCH_LOG_VERSIONS_VARIABLE} is not set, so every first piece is refused)"
        if not args.basic_auth and not args.sign_in:
            store += " (WARNING: no Basic auth, so anybody can post, list, read and delete match logs)"
        elif args.sign_in and not args.collect_token:
            store += f" (WARNING: no {MATCH_COLLECT_TOKEN_VARIABLE}, so nobody can list, read or delete match logs)"
    print(f"serve.py: {args.root} on http://{args.host}:{server.server_address[1]} "
          f"(cross-origin isolation {'on' if isolation else 'off'}: {reason}; access: {access}; match store: {store}; "
          f"tickets {'on' if args.ticket_secrets else 'off'})", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
