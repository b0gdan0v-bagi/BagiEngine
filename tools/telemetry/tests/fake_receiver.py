"""The three reading calls of `RECEIVER.md` on the loopback, with what a test needs to make them misbehave."""

import json
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

TOKEN = "collect-token-of-the-tests"
PREFIX = "/telemetry"
EVENTS = "application/x-ndjson"
ATTACHMENT = "application/octet-stream"
DELETION = "application/json"


class FakeReceiver:
    def __init__(self):
        self.streams: dict[str, dict[int, tuple[bytes, str]]] = {}
        self.requests: list[tuple[str, str]] = []  # method, path under the prefix
        self.authorizations: list[str | None] = []
        self.listing_body: bytes | None = None  # sent instead of the real listing
        self.listing_status = 200
        self.listing_cut = 0  # bytes the listing's Content-Length promises beyond what is sent
        self.redirect_to: str | None = None  # every request is answered 302 to this base
        self.gone: set[tuple[str, int]] = set()  # listed, 404 when asked for
        self.failing: set[tuple[str, int]] = set()  # listed, 500 when asked for

    def put(self, stream: str, index: int, body: bytes, content_type: str = EVENTS) -> None:
        self.streams.setdefault(stream, {})[index] = (body, content_type)

    def piece_requests(self) -> list[str]:
        return [path for method, path in self.requests if method == "GET" and path != "/"]

    def __enter__(self):
        receiver = self

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def answer(self, status, body=b"", content_type="text/plain", headers=(), cut=0):
                self.send_response(status)
                self.send_header("Content-Type", content_type)
                self.send_header("Content-Length", str(len(body) + cut))
                for name, value in headers:
                    self.send_header(name, value)
                self.end_headers()
                self.wfile.write(body)

            def route(self) -> str | None:
                path = self.path.removeprefix(PREFIX)
                receiver.requests.append((self.command, path))
                receiver.authorizations.append(self.headers.get("Authorization"))
                if receiver.redirect_to:
                    self.answer(302, headers=[("Location", receiver.redirect_to + path)])
                    return None
                if self.headers.get("Authorization") != f"Bearer {TOKEN}":
                    self.answer(401)
                    return None
                return path

            def do_GET(self):
                path = self.route()
                if path is None:
                    return
                if path == "/":
                    listing = {"streams": [{"id": stream, "pieces": sorted(pieces)} for stream, pieces in receiver.streams.items()]}
                    body = receiver.listing_body if receiver.listing_body is not None else json.dumps(listing).encode()
                    self.answer(receiver.listing_status, body, "application/json", cut=receiver.listing_cut)
                    return
                _, stream, index = path.split("/")
                if (stream, int(index)) in receiver.failing:
                    self.answer(500)
                    return
                piece = receiver.streams.get(stream, {}).get(int(index))
                if piece is None or (stream, int(index)) in receiver.gone:
                    self.answer(404)
                    return
                self.answer(200, *piece)

            def do_DELETE(self):
                path = self.route()
                if path is None:
                    return
                receiver.streams.pop(path.strip("/"), None)
                self.answer(200)

        self._server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.url = f"http://127.0.0.1:{self._server.server_address[1]}{PREFIX}"
        self._thread = threading.Thread(target=self._server.serve_forever, kwargs={"poll_interval": 0.05}, daemon=True)
        self._thread.start()
        return self

    def __exit__(self, *exception):
        self._server.shutdown()
        self._server.server_close()
        self._thread.join()
