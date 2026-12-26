"""The server of "My GPU machine" on the loopback, for a check that drives a built editor: the contract of `src/Widgets/ArtGen/Gpu/CLAUDE.md`
("The server's API") over real sockets, with no machine behind it.

An order is read by the engine's own reader (`artgen_order`), so one the runner would refuse is refused here too. It is done at the first look,
but for a subject of `HELD_SUBJECT`, which stays queued until it is cancelled. The files are the ones the caller gives, by the preset's name.
"""

import hashlib
import json
import struct
import sys
import threading
import zlib
from dataclasses import dataclass, field
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import artgen_order  # noqa: E402

TOKEN = "fake-art-token-4711"
HELD_SUBJECT = "wait"
BASE = "/api/art/v1"
PICTURE_SIDE = 32


def picture() -> bytes:
    """A PNG with a square drawn on nothing: an accept refuses a picture with nothing drawn."""
    rows = bytearray()
    for y in range(PICTURE_SIDE):
        rows.append(0)  # no filter
        for x in range(PICTURE_SIDE):
            inside = PICTURE_SIDE // 4 <= x < 3 * PICTURE_SIDE // 4 and PICTURE_SIDE // 4 <= y < 3 * PICTURE_SIDE // 4
            rows += bytes((200, 40, 40, 255)) if inside else bytes(4)

    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    header = struct.pack(">IIBBBBB", PICTURE_SIDE, PICTURE_SIDE, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(rows))) + chunk(b"IEND", b"")


@dataclass
class Order:
    id: str
    key: str
    app: str
    preset: str
    subject: str
    state: str = "queued"
    files: list = field(default_factory=list)  # (artifact, name, bytes, seed)
    choices: dict = field(default_factory=dict)  # file number -> "chosen" or "rejected"; an undecided file has no key


class FakeArtServer:
    """`with FakeArtServer(sound=..., model=...) as server:` serves on `server.url`; `orders` holds what was ordered, by id."""

    def __init__(self, sound: Path, model: Path):
        self.orders: dict[str, Order] = {}
        self._files = {"sfx": ("art", ".flac", sound.read_bytes()), "model": ("models", ".glb", model.read_bytes())}
        self._lock = threading.Lock()
        self._server = ThreadingHTTPServer(("127.0.0.1", 0), self._handler())
        self._server.daemon_threads = True
        self._thread = threading.Thread(target=self._server.serve_forever, daemon=True)

    @property
    def url(self) -> str:
        return f"http://127.0.0.1:{self._server.server_address[1]}"

    def __enter__(self) -> "FakeArtServer":
        self._thread.start()
        return self

    def __exit__(self, *_error) -> None:
        self._server.shutdown()
        self._server.server_close()

    def _post(self, body: dict) -> tuple[int, dict]:
        known = next((order for order in self.orders.values() if order.key == body["key"]), None)
        if known:
            return 200, {"id": known.id}
        try:
            parsed = artgen_order.parse_order(body["order"])
        except artgen_order.OrderError as error:
            return 422, {"detail": str(error)}
        order = Order(f"order-{len(self.orders) + 1}", body["key"], body["app"], body["preset"], parsed.items[0].text)
        artifact, suffix, data = self._files.get(order.preset, ("art", ".png", picture()))
        for number in range(body["count"]):
            seed = (parsed.seed if parsed.seed is not None else 1000 * len(self.orders) + 1000) + number
            order.files.append((artifact, f"{order.preset}_{seed}{suffix}", data, seed))
        self.orders[order.id] = order
        return 200, {"id": order.id}

    def _look(self, order: Order) -> dict:
        if order.state == "queued" and order.subject != HELD_SUBJECT:
            order.state = "done"
        answer = {"id": order.id, "state": order.state}
        if order.state == "queued":
            answer["ahead"] = 1
        if order.state == "done":
            answer["files"] = [
                {"n": n, "artifact": artifact, "name": name, "size": len(data), "sha256": hashlib.sha256(data).hexdigest(),
                 "provenance": {"seed": seed, "preset": order.preset, "subject": order.subject}}
                for n, (artifact, name, data, seed) in enumerate(order.files)
            ]
            for row in answer["files"]:
                if row["n"] in order.choices:
                    row["choice"] = order.choices[row["n"]]
        return answer

    def _choose(self, order: Order, body: dict) -> tuple[int, dict]:
        """All of the named files or none of them."""
        if order.state != "done":
            return 409, {"detail": "only the files of a done order are chosen"}
        words = body.get("files")
        if not isinstance(words, dict) or not all(word in ("chosen", "rejected", "none") for word in words.values()):
            return 422, {"detail": "\"files\" must give each file number one of: chosen, rejected, none"}
        numbers = {str(n): n for n in range(len(order.files))}
        if words.keys() - numbers.keys():
            return 404, {"detail": "the order has no file of this number"}
        for n, word in words.items():
            if word == "none":
                order.choices.pop(numbers[n], None)
            else:
                order.choices[numbers[n]] = word
        return 200, {}

    def answer(self, method: str, path: str, body: bytes) -> tuple[int, dict | bytes]:
        """The status and the JSON, or the bytes of a file, for a request below `BASE` that carried the token."""
        parts = path.removeprefix(BASE).strip("/").split("/")
        with self._lock:
            if method == "GET" and parts == ["status"]:
                return 200, {"machine": {"state": "online", "note": ""}, "presets": ["icon", "model", "sfx", "sprite"]}
            if method == "POST" and parts == ["orders"]:
                return self._post(json.loads(body))
            if method == "GET" and parts == ["orders"]:
                return 200, {"orders": [{"id": o.id, "key": o.key, "app": o.app, "state": o.state} for o in self.orders.values()]}
            order = self.orders.get(parts[1]) if len(parts) > 1 and parts[0] == "orders" else None
            if order is None:
                return 404, {"detail": "no such order"}
            if method == "GET" and len(parts) == 2:
                return 200, self._look(order)
            if method == "GET" and len(parts) == 4 and parts[2] == "files":
                return 200, order.files[int(parts[3])][2]
            if method == "POST" and parts[2:] == ["choice"]:
                return self._choose(order, json.loads(body))
            if method == "POST" and parts[2:] == ["cancel"]:
                order.state = "canceled" if order.state == "queued" else order.state
                return 200, {}
            return 404, {"detail": "no such path"}

    def _handler(self) -> type[BaseHTTPRequestHandler]:
        server = self

        class Handler(BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def do_GET(self) -> None:
                self._serve("GET")

            def do_POST(self) -> None:
                self._serve("POST")

            def _serve(self, method: str) -> None:
                body = self.rfile.read(int(self.headers.get("Content-Length") or 0))
                if self.headers.get("Authorization") != f"Bearer {TOKEN}":
                    status, answer = 401, {"detail": "no such token"}
                else:
                    status, answer = server.answer(method, self.path, body)
                data = answer if isinstance(answer, bytes) else json.dumps(answer).encode()
                self.send_response(status)
                self.send_header("Content-Type", "application/octet-stream" if isinstance(answer, bytes) else "application/json")
                self.send_header("Content-Length", str(len(data)))
                self.send_header("Connection", "close")
                self.end_headers()
                self.wfile.write(data)

            def log_message(self, *_args) -> None:
                pass

        return Handler
