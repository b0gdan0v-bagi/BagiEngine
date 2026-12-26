"""
The HTTP side of the generation service: the requests of the order API (src/Widgets/ArtGen/Gpu/CLAUDE.md, "The server's API") over
an OrderStore, only to a token, on the loopback (tools/artgen/server/CLAUDE.md, "What a request goes through"). Standard library only.
"""

import json
import os
import re
import socket
import sys
import threading
import time
import traceback
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parent))

import artgen_ci  # noqa: E402
import artgen_comfyui  # noqa: E402
import artgen_gpu_lock  # noqa: E402
import artgen_server_orders as orders  # noqa: E402
import artgen_server_tokens  # noqa: E402
import ci_generate  # noqa: E402
from artgen_generators import GeneratorState  # noqa: E402

HOST = "127.0.0.1"
BASE = "/api/art/v1"
# Room for an order of orders.MAX_ORDER_BYTES as a JSON string
MAX_BODY_BYTES = 2 * 1024 * 1024
SOCKET_TIMEOUT_SECONDS = 30
# A socket closed with a request unread is reset, and the client may lose the refusal
LINGER_SECONDS = 2.0
CHUNK_BYTES = 64 * 1024
PREFLIGHT_SECONDS = 600
LENGTH = re.compile(r"[0-9]{1,10}")
ORDER_ID = r"([A-Za-z0-9_-]{1,64})"
ROUTES = (
    ("GET", re.compile(r"/status"), "status"),
    ("GET", re.compile(r"/orders"), "rows"),
    ("POST", re.compile(r"/orders"), "submit"),
    ("GET", re.compile(rf"/orders/{ORDER_ID}"), "view"),
    ("GET", re.compile(rf"/orders/{ORDER_ID}/files/([0-9]{{1,6}})"), "file"),
    ("POST", re.compile(rf"/orders/{ORDER_ID}/cancel"), "cancel"),
    ("POST", re.compile(rf"/orders/{ORDER_ID}/choice"), "choice"),
)
# What a `choose` token is refused
ORDERING = ("submit", "cancel")

# The probe of the lock holds a free one for an instant: two at once would call it busy
_PROBE = threading.Lock()


def machine_state(generator, url):
    """`machine` of `GET /status` for a service whose runs take `generator` and `url` (`ci_generate.py`)."""
    try:
        with _PROBE:
            busy = artgen_gpu_lock.is_held(artgen_gpu_lock.gpu_lock_path())
        if busy:
            return {"state": "busy", "note": "an art job is running on the GPU"}
        if generator != "fake":
            probe = ci_generate.comfyui_status(SimpleNamespace(url=url))
            if probe.state == GeneratorState.NOT_INSTALLED:
                return {"state": "offline", "note": "ComfyUI is not installed on the machine, or lacks a model (artgen_setup.py install)"}
            # A run starts a ComfyUI of this machine only
            if probe.state != GeneratorState.READY and urllib.parse.urlparse(probe.url).hostname not in artgen_comfyui.LOCAL_HOSTS:
                return {"state": "offline", "note": "the ComfyUI of the service does not answer"}
    except Exception as error:
        print(f"warning: the state of the machine: {type(error).__name__}", file=sys.stderr, flush=True)
        return {"state": "offline", "note": "the state of the machine cannot be read"}
    return {"state": "online", "note": ""}


class Api:
    """What a request of a token may do: each method answers the JSON of a route, or the Path of a file, or raises `orders.Refused`.
    `machine` answers the `machine` of the status; a page of one of `origins` may call from a browser."""

    def __init__(self, store, tokens, machine, origins=()):
        self.tokens = tokens
        self.origins = frozenset(origins)
        self._store = store
        self._machine = machine

    def route(self, token, method, path):
        """(the method of the route, the groups of its path); a Refused without one (404) or one the token's kind may not do (403)."""
        if path.startswith(BASE):
            for wanted, pattern, name in ROUTES:
                if wanted == method and (match := pattern.fullmatch(path[len(BASE):])):
                    if name in ORDERING and token.kind != artgen_server_tokens.ORDER:
                        raise orders.Refused(403, "this token chooses among files; it cannot order or cancel")
                    return getattr(self, name), match.groups()
        raise orders.Refused(404, "there is no such request")

    def _seen(self, token, order_id):
        """To an `order` token another name's order is as unknown as one that never was."""
        if token.kind != artgen_server_tokens.CHOOSE and self._store.record(order_id)["owner"] != token.name:
            raise orders.Refused(404, "there is no such order")

    def status(self, token, body):
        return {"machine": self._machine(), "presets": artgen_ci.engine_presets()}

    def rows(self, token, body):
        return {"orders": self._store.rows(None if token.kind == artgen_server_tokens.CHOOSE else token.name)}

    def submit(self, token, body):
        return {"id": self._store.submit(token.name, body)}

    def view(self, token, order_id, body):
        self._seen(token, order_id)
        return self._store.view(order_id)

    def file(self, token, order_id, n, body):
        self._seen(token, order_id)
        return self._store.file_path(order_id, int(n))

    def cancel(self, token, order_id, body):
        self._seen(token, order_id)
        self._store.cancel(order_id)
        return {}

    def choice(self, token, order_id, body):
        self._seen(token, order_id)
        self._store.choose(order_id, body)
        return {}


class _Handler(BaseHTTPRequestHandler):
    """One request a connection. Nothing of a request is logged: a header holds the token and a body the project's text."""

    protocol_version = "HTTP/1.1"
    timeout = SOCKET_TIMEOUT_SECONDS

    def setup(self):
        super().setup()
        self._sent = False
        self._body_read = False

    def do_GET(self):
        self._serve("GET")

    def do_POST(self):
        self._serve("POST")

    def do_OPTIONS(self):
        if not self._allowed_origin():
            self._serve("OPTIONS")
            return
        # A browser's preflight carries no token; it is answered to a listed page only
        self.close_connection = True
        self.send_response(204)
        self._origin_headers()
        self.send_header("Access-Control-Allow-Methods", "GET, POST")
        self.send_header("Access-Control-Allow-Headers", "Authorization, Content-Type")
        self.send_header("Access-Control-Max-Age", str(PREFLIGHT_SECONDS))
        self.send_header("Connection", "close")
        self.end_headers()

    def _allowed_origin(self):
        """The page's `Origin` when it is a listed one. It only says which headers a browser gets: the token is the guard, no
        cookie is read and no request is refused by its origin."""
        headers = getattr(self, "headers", None)
        origin = headers.get("Origin") if headers else None
        return origin if origin in self.server.api.origins else None

    def _origin_headers(self):
        if origin := self._allowed_origin():
            self.send_header("Access-Control-Allow-Origin", origin)
            self.send_header("Vary", "Origin")

    def handle_expect_100(self):
        return True  # "100 Continue" is sent once the token and the length are admitted

    def _serve(self, method):
        self.close_connection = True
        try:
            # Before anything else of the request is looked at
            token = self._token()
            route, groups = self.server.api.route(token, method, self.path)
            body = self._body() if method == "POST" else None
            self._answer(200, route(token, *groups, body))
        except orders.Refused as refusal:
            self._answer(refusal.status, {"detail": refusal.detail})
        except (ConnectionError, TimeoutError):
            pass  # the client has gone
        except Exception as error:
            # The type and the lines of code only: a message may quote the request
            print(f"warning: a request failed with {type(error).__name__}:\n{''.join(traceback.format_tb(error.__traceback__))}",
                  file=sys.stderr, flush=True)
            if not self._sent:
                self._answer(500, {"detail": "the service could not answer"})

    def _token(self):
        values = self.headers.get_all("Authorization", [])
        record = None
        if len(values) == 1 and values[0].startswith("Bearer "):
            record = self.server.api.tokens.verify(values[0].removeprefix("Bearer ").strip())
        if record is None:
            raise orders.Refused(401, "sign in with a token of this machine's service")
        return record

    def _body(self):
        """The JSON of the request's body."""
        lengths = self.headers.get_all("Content-Length", [])
        if "Transfer-Encoding" in self.headers or len(lengths) != 1 or not LENGTH.fullmatch(lengths[0].strip()):
            raise orders.Refused(422, "a request needs one Content-Length and no Transfer-Encoding")
        length = int(lengths[0])
        if length > MAX_BODY_BYTES:
            raise orders.Refused(422, f"the request is over {MAX_BODY_BYTES} bytes")
        if self.headers.get("Expect", "").lower() == "100-continue":
            self.send_response_only(100)
            self.end_headers()
        data = self.rfile.read(length)
        if len(data) != length:
            raise orders.Refused(422, "the request ended before its Content-Length")
        self._body_read = True
        try:
            return json.loads(data)
        except (ValueError, RecursionError) as error:
            raise orders.Refused(422, "the request is no JSON") from error

    def _head(self, status, kind, length):
        self._sent = True
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(length))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Connection", "close")
        if status == 401:
            self.send_header("WWW-Authenticate", "Bearer")
        self._origin_headers()
        self.end_headers()

    def _answer(self, status, payload):
        if isinstance(payload, Path):
            self._send_file(payload)
            return
        # Compact and unescaped: the client drops a file whose provenance is long in the answer
        data = json.dumps(payload, ensure_ascii=False, separators=(",", ":")).encode("utf-8", "replace")
        self._head(status, "application/json", len(data))
        self.wfile.write(data)

    def _send_file(self, path):
        try:
            file = open(path, "rb")
        except OSError as error:
            raise orders.Refused(410, "the file is gone") from error
        with file:
            left = os.fstat(file.fileno()).st_size
            self._head(200, "application/octet-stream", left)
            # In pieces: the socket's timeout bounds each write, not the whole file
            while left and (chunk := file.read(min(left, CHUNK_BYTES))):
                self.wfile.write(chunk)
                left -= len(chunk)

    def send_error(self, code, message=None, explain=None):
        """What the standard library refuses by itself (a bad request line, another method): none of the request's text is echoed."""
        self.close_connection = True
        self._answer(code, {"detail": "the request is not one of the API"})

    def version_string(self):
        return "bagi-art"

    def log_message(self, *_args):
        pass

    def finish(self):
        headers = getattr(self, "headers", None)
        if headers and not self._body_read and ("Transfer-Encoding" in headers or headers.get("Content-Length", "0") != "0"):
            self._linger()
        super().finish()

    def _linger(self):
        """Says that the answer is over and drops what still comes, within a time and a size."""
        deadline = time.monotonic() + LINGER_SECONDS
        try:
            self.wfile.flush()
            self.connection.shutdown(socket.SHUT_WR)
            dropped = 0
            while dropped <= MAX_BODY_BYTES and (left := deadline - time.monotonic()) > 0:
                self.connection.settimeout(left)
                if not (data := self.connection.recv(CHUNK_BYTES)):
                    break
                dropped += len(data)
        except OSError:
            pass


class Server(ThreadingHTTPServer):
    """The service's listener, on the loopback only: whoever needs it from another machine puts an https front of its own before it."""

    daemon_threads = True
    # On Windows the option lets a second server take a port that is in use
    allow_reuse_address = os.name != "nt"

    def __init__(self, port, api):
        self.api = api
        super().__init__((HOST, port), _Handler)

    def handle_error(self, request, client_address):
        error = sys.exc_info()[1]
        if not isinstance(error, OSError):
            print(f"warning: a connection failed with {type(error).__name__}", file=sys.stderr, flush=True)
