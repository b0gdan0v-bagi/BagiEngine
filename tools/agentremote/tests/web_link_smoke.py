#!/usr/bin/env python3
"""Smoke test of the hosted link in a real browser: the reference host (local_host.py), a headless Chromium page with `?control=host` and MCP calls
over plain HTTP.

    $(python3 CI/scripts/setup_web_venv.py --python) tools/agentremote/tests/web_link_smoke.py --dist build/web-editor-dist

The page links, `scene_add_node` shows in `scene_tree`, `undo` takes it back, and the token gets 401 once revoked. It needs a browser and a web editor
dist, so it is no ctest and no pytest. The script runs under the machine's Playwright venv and starts the host with the repository's `.venv`.
Exit 0; 1 for a failure; 2 for a wrong command line; 77 without the dist, Playwright, its browser, or `mcp` / `uvicorn` / `websockets` in `.venv`.
"""

import argparse
import json
import os
import queue
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path
from types import SimpleNamespace

TESTS_DIR = Path(__file__).resolve().parent
ROOT = TESTS_DIR.parents[2]
sys.path.insert(0, str(ROOT / "tools" / "web" / "tests"))

import web_smoke  # noqa: E402

EXIT_PASSED = 0
EXIT_FAILED = 1
EXIT_SKIPPED = 77
HOST_PROGRAM = TESTS_DIR / "local_host.py"
GATEWAY_PROGRAM = TESTS_DIR.parent / "agentremote.py"
VENV_PYTHON = ROOT / ".venv" / ("Scripts/python.exe" if os.name == "nt" else "bin/python")
HOST_FIELDS = ("page", "mcp", "token", "token-id", "store")
NODE_NAME = "WebLinkSmoke"
START_TIMEOUT_S = 60.0
LINK_TIMEOUT_S = 300.0  # a Debug wasm compiles for a while before the game runs its first frame
CALL_TIMEOUT_S = 60.0
POLL_MS = 1000  # the gateway limits the requests of a token per minute


class Failure(Exception):
    pass


def check(condition: bool, message: str) -> None:
    if not condition:
        raise Failure(message)


def post(url: str, token: str, name: str, arguments: dict) -> tuple[int, dict | None]:
    """One `tools/call` as a bare POST: the status, and the result of a 200."""
    body = {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": name, "arguments": arguments}}
    headers = {"Content-Type": "application/json", "Accept": "application/json, text/event-stream", "Authorization": f"Bearer {token}"}
    request = urllib.request.Request(url, data=json.dumps(body).encode("utf-8"), headers=headers, method="POST")
    try:
        with urllib.request.urlopen(request, timeout=CALL_TIMEOUT_S) as response:
            return response.status, json.load(response)["result"]
    except urllib.error.HTTPError as error:
        return error.code, None


def call(host: dict, name: str, arguments: dict | None = None) -> dict:
    """A tool that has to succeed: the JSON of its answer."""
    status, result = post(host["mcp"], host["token"], name, arguments or {})
    check(status == 200 and not result.get("isError"), f"{name} answered {status}: {result}")
    return json.loads(result["content"][0]["text"])


def paths(host: dict) -> list[str]:
    return [node["path"] for node in call(host, "scene_tree")["nodes"]]


def wait_linked(host: dict, page, errors: list[str], timeout: float) -> None:
    """Until the page's tab answers a read of its scene."""
    deadline = time.monotonic() + timeout
    while True:
        status, result = post(host["mcp"], host["token"], "scene_tree", {})
        if status == 200 and not result.get("isError"):
            return
        check(not errors, f"the page threw: {errors[:1]}")
        check(time.monotonic() < deadline, f"the page did not link in {timeout:.0f} s; the last answer was {status}: {result}")
        page.wait_for_timeout(POLL_MS)  # the page's events are dispatched only while Playwright is called


def check_link(host: dict, page, errors: list[str], timeout: float) -> None:
    wait_linked(host, page, errors, timeout)
    print("web_link_smoke: the page is linked", flush=True)
    check(NODE_NAME not in paths(host), f"the scene already has a node {NODE_NAME}")
    call(host, "scene_add_node", {"name": NODE_NAME})
    check(NODE_NAME in paths(host), "scene_add_node does not show in scene_tree")
    call(host, "undo")
    check(NODE_NAME not in paths(host), "undo did not take the node back")
    print("web_link_smoke: a write and its undo reached the page", flush=True)

    revoke = [sys.executable, str(GATEWAY_PROGRAM), "revoke", host["token-id"], "--store", host["store"]]
    subprocess.run(revoke, check=True, capture_output=True, timeout=CALL_TIMEOUT_S)
    status, _ = post(host["mcp"], host["token"], "scene_tree", {})
    check(status == 401, f"a revoked token got {status}, not 401")
    check(not errors, f"the page threw: {errors[:1]}")


def read_host(process: subprocess.Popen) -> dict:
    """The `name: value` lines the host starts with."""
    lines: queue.Queue[str] = queue.Queue()

    def read() -> None:
        for line in process.stdout:
            lines.put(line)
        lines.put("")

    threading.Thread(target=read, daemon=True).start()
    host: dict[str, str] = {}
    deadline = time.monotonic() + START_TIMEOUT_S
    while not all(field in host for field in HOST_FIELDS):
        try:
            line = lines.get(timeout=max(0.0, deadline - time.monotonic()))
        except queue.Empty:
            line = ""
        check(line != "", "the host did not start")
        name, separator, value = line.strip().partition(": ")
        if separator:
            host[name] = value
    return host


def skip(reason: str) -> int:
    print(f"web_link_smoke: SKIP: {reason}", flush=True)
    return EXIT_SKIPPED


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="web_link_smoke", description="The hosted link of a web editor page, checked in a headless Chromium.")
    parser.add_argument("--dist", type=Path, required=True, help="the packaged folder of a web editor build")
    parser.add_argument("--timeout", type=float, default=LINK_TIMEOUT_S, help="seconds for the page to link (default %(default)s)")
    args = parser.parse_args(argv)

    if not (args.dist / "index.html").is_file():
        return skip(f"no web dist in {args.dist}")
    playwright_api = web_smoke.load_playwright()
    if playwright_api is None:
        return skip("Playwright is not installed (CI/scripts/setup_web_venv.py)")
    if not VENV_PYTHON.is_file() or subprocess.run([str(VENV_PYTHON), "-c", "import mcp, uvicorn, websockets"], capture_output=True).returncode != 0:
        return skip(f"{VENV_PYTHON} lacks mcp, uvicorn or websockets (tools/control/requirements.txt)")

    process = subprocess.Popen([str(VENV_PYTHON), str(HOST_PROGRAM), "--dist", str(args.dist.resolve())], stdout=subprocess.PIPE, text=True)
    try:
        host = read_host(process)
        with playwright_api.sync_playwright() as playwright:
            options = SimpleNamespace(chromium_args=[], executable_path=None, browser_channel=None)
            try:
                browser = web_smoke.launch_browser(playwright, options)
            except web_smoke.BrowserMissing as error:
                return skip(str(error))
            try:
                page = browser.new_page()
                errors: list[str] = []
                page.on("pageerror", lambda error: errors.append(str(error)))
                page.goto(host["page"])
                check_link(host, page, errors, args.timeout)
            finally:
                browser.close()
    except Failure as failure:
        print(f"web_link_smoke: FAILED: {failure}", flush=True)
        return EXIT_FAILED
    finally:
        process.terminate()
        process.wait(timeout=START_TIMEOUT_S)
    print("web_link_smoke: PASSED", flush=True)
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
