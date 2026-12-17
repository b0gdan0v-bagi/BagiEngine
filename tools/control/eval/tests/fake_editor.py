#!/usr/bin/env python3
"""A stand-in for the headless editor of the MCP eval: the control API of a tiny scene and the editor's MCP server over HTTP.

    fake_editor.py --editor --control --control-port=N --mcp --mcp-port=0 --content-overlay=DIR [--project=DIR] [--fake-extra=TEXT]

It keeps one list of node names that both servers change, so a check read over the control API sees what an agent did over the MCP.
Like the real editor it logs `MCP: listening on http://127.0.0.1:N/mcp`, writes a private `mcp-token` and appends a line per `tools/call`
to `<BAGI_EDITOR_DIR>/journal/mcp-fake.jsonl`; the token is never logged.

Control methods: ping, client_hello, status (the flags it was given, `project` too), scene_tree, scene_add_node, quit. MCP tools: scene_tree, scene_add_node.
Environment: FAKE_EDITOR_EXIT exits at once (code 3); FAKE_EDITOR_PORT_TAKEN_FILE names a file, and the first start that finds it missing creates it and fails
as a game whose control port was taken; FAKE_EDITOR_WARN logs a warning line. It quits on `quit`, or after WATCHDOG_SECONDS.
"""

import json
import os
import secrets
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))  # bagi_control_client
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tests"))  # fake_control_server

from fake_control_server import FakeControlServer, FakeError, QuitServer  # noqa: E402

WATCHDOG_SECONDS = 60.0
TOKEN_FILE = "mcp-token"
JOURNAL_FILE = "journal/mcp-fake.jsonl"
CLIENT_NAME = "mcp"
TOOLS = [
    {"name": "scene_tree", "description": "Lists the nodes of the scene.", "inputSchema": {"type": "object", "properties": {}}},
    {"name": "scene_add_node", "description": "Adds a node with a name.", "inputSchema": {"type": "object", "properties": {"name": {"type": "string"}}, "required": ["name"]}},
]


def flag_value(args: list[str], name: str) -> str | None:
    prefix = f"--{name}="
    return next((arg[len(prefix):] for arg in args if arg.startswith(prefix)), None)


class Scene:
    """The node names, behind a lock: the control server and the HTTP server run in threads."""

    def __init__(self) -> None:
        self._lock = threading.Lock()
        self._nodes = ["Root"]

    def tree(self) -> dict:
        with self._lock:
            return {"nodes": [{"name": name} for name in self._nodes]}

    def add(self, name: object) -> dict:
        if not isinstance(name, str) or not name:
            raise FakeError("invalid_params", "'name' has to be a non-empty string")
        with self._lock:
            self._nodes.append(name)
        return {"node": name}


def mcp_server(scene: Scene, token: str, journal_path: Path) -> ThreadingHTTPServer:
    journal_lock = threading.Lock()

    def journal(tool: str, params: object, ok: bool, answer: object, started: float) -> None:
        line = {"t": time.time(), "client": CLIENT_NAME, "tool": tool, "params": params, "ok": ok, "ms": round((time.monotonic() - started) * 1000)}
        line["result" if ok else "error"] = answer
        with journal_lock:
            journal_path.parent.mkdir(parents=True, exist_ok=True)
            with open(journal_path, "a", encoding="utf-8") as stream:
                stream.write(json.dumps(line) + "\n")

    def call(name: object, arguments: dict) -> tuple[bool, object]:
        try:
            if name == "scene_tree":
                return True, scene.tree()
            if name == "scene_add_node":
                return True, scene.add(arguments.get("name"))
        except FakeError as error:
            return False, error.message
        return False, f"unknown tool {name}"

    class Handler(BaseHTTPRequestHandler):
        def do_POST(self) -> None:
            if self.headers.get("Authorization") != f"Bearer {token}":
                self._send(401, {"error": "no token"})
                return
            message = json.loads(self.rfile.read(int(self.headers.get("Content-Length", "0"))))
            method, params = message.get("method"), message.get("params") or {}
            if method == "tools/list":
                self._send(200, {"jsonrpc": "2.0", "id": message.get("id"), "result": {"tools": TOOLS}})
            elif method == "tools/call":
                started = time.monotonic()
                arguments = params.get("arguments") or {}
                ok, answer = call(params.get("name"), arguments)
                journal(str(params.get("name")), arguments, ok, answer, started)
                content = [{"type": "text", "text": json.dumps(answer)}]
                self._send(200, {"jsonrpc": "2.0", "id": message.get("id"), "result": {"content": content, "isError": not ok}})
            else:
                self._send(200, {"jsonrpc": "2.0", "id": message.get("id"), "result": {}})

        def _send(self, status: int, body: dict) -> None:
            data = json.dumps(body, separators=(",", ":")).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def log_message(self, format: str, *args: object) -> None:
            pass

    return ThreadingHTTPServer(("127.0.0.1", 0), Handler)


def main() -> int:
    args = sys.argv[1:]
    if os.environ.get("FAKE_EDITOR_EXIT"):
        print("fake editor: exiting at once", flush=True)
        return 3
    taken = os.environ.get("FAKE_EDITOR_PORT_TAKEN_FILE")
    if taken and not Path(taken).exists():
        Path(taken).write_text("taken")
        print("[Error] [12:00:00.000] cannot listen on 127.0.0.1:1: address in use", flush=True)
        return 1
    if os.environ.get("FAKE_EDITOR_WARN"):
        print("[Warning] [12:00:00.000] a fake warning", flush=True)
    port = int(flag_value(args, "control-port") or 0)
    editor_dir = Path(os.environ["BAGI_EDITOR_DIR"])
    scene = Scene()

    def handle(method: str, params: dict | None):
        if method == "ping":
            return {"pong": True}
        if method == "client_hello":
            return {"id": 1, "name": (params or {}).get("name")}
        if method == "status":
            return {"overlay": flag_value(args, "content-overlay"), "extra": flag_value(args, "fake-extra"), "project": flag_value(args, "project")}
        if method == "scene_tree":
            return scene.tree()
        if method == "scene_add_node":
            return scene.add((params or {}).get("name"))
        if method == "quit":
            raise QuitServer({"quitting": True})
        raise FakeError("unknown_method", f"unknown method '{method}'")

    server = FakeControlServer(handle)
    server.start(port)
    token = secrets.token_hex(16)
    token_path = editor_dir / TOKEN_FILE
    descriptor = os.open(token_path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(descriptor, "w") as stream:
        stream.write(token)
    http = mcp_server(scene, token, editor_dir / JOURNAL_FILE)
    threading.Thread(target=http.serve_forever, daemon=True).start()
    print(f"MCP: listening on http://127.0.0.1:{http.server_address[1]}/mcp", flush=True)
    deadline = time.monotonic() + WATCHDOG_SECONDS
    while not server.quit_requested.is_set() and time.monotonic() < deadline:
        time.sleep(0.05)
    http.shutdown()
    server.stop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
