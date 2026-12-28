#!/usr/bin/env python3
"""Smoke test of an agent that restarts and quits the editor over its own MCP server: a headless BagiStress editor and plain HTTP posts.

    python tools/control/tests/mcp_relaunch_smoke.py --exe build/macos-debug/bin/BagiStress

`file.restart` is refused over an unsaved scene and runs with `discard`; the program ends, and the one it started serves the same URL to the same
tokens: the one of the editor folder and one issued to a client, which the first program is given as a relaunch gives it. `file.quit` then ends that
one. The second program is no child of this test, so it runs with an idle limit. Exit code: 0 passed, 1 failed, 77 skipped (no executable).
"""

import argparse
import json
import os
import socket
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from app_process import DEFAULT_STARTUP_TIMEOUT, AppLaunchError, AppProcess, build_app_command, free_port, launch_app  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, SmokeFailure, check  # noqa: E402

TOKEN_FILE = "mcp-token"
HANDOVER_VARIABLE = "BAGI_MCP_HANDOVER"  # BECore/Application/EditorRelaunch.h
ISSUED_TOKEN = "5e" * 32  # what a client was issued before the program under test started
NODE_NAME = "McpRelaunchNode"
IDLE_EXIT_SECONDS = 60  # a program this test lost track of ends by itself
CALL_TIMEOUT = 120.0  # generous: ctest runs several tests at a time
EXIT_TIMEOUT = 60.0
POLL_SECONDS = 0.1


def post(url: str, token: str, tool: str, arguments: dict | None = None) -> tuple[bool, str]:
    """One `tools/call`: whether the tool refused, and the text of its answer. OSError when nothing answers."""
    body = {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": tool, "arguments": arguments or {}}}
    request = urllib.request.Request(url, data=json.dumps(body).encode(), headers={"Authorization": f"Bearer {token}", "Content-Type": "application/json"})
    with urllib.request.urlopen(request, timeout=CALL_TIMEOUT) as answer:
        result = json.loads(answer.read())["result"]
    return result.get("isError", False), "\n".join(item["text"] for item in result["content"] if item["type"] == "text")


def call(url: str, token: str, tool: str, arguments: dict | None = None) -> str:
    refused, text = post(url, token, tool, arguments)
    check(not refused, f"{tool} failed: {text}")
    return text


def wait_for_server(url: str, token: str, process: AppProcess | None = None) -> None:
    deadline = time.monotonic() + DEFAULT_STARTUP_TIMEOUT
    while time.monotonic() < deadline:
        try:
            call(url, token, "status")
            return
        except (OSError, urllib.error.URLError) as error:
            check(not isinstance(error, urllib.error.HTTPError), f"the token is not taken: {error}")
            check(process is None or process.exit_code is None, f"the program exited\n{process.log_tail() if process else ''}")
            time.sleep(POLL_SECONDS)
    raise SmokeFailure(f"nothing answers at {url}")


def wait_until_closed(port: int) -> None:
    deadline = time.monotonic() + EXIT_TIMEOUT
    while time.monotonic() < deadline:
        with socket.socket() as probe:
            if probe.connect_ex(("127.0.0.1", port)) != 0:
                return
        time.sleep(POLL_SECONDS)
    raise SmokeFailure("the restarted program still listens after file.quit")


def check_relaunch(exe: Path, folder: Path) -> None:
    mcp_ports: list[int] = []
    token_file = folder / TOKEN_FILE

    def command() -> list[str]:
        mcp_ports.append(free_port())
        extra = ["--editor", "--mcp", f"--mcp-port={mcp_ports[-1]}", f"--content-overlay={folder / 'overlay'}", f"--idle-exit={IDLE_EXIT_SECONDS}"]
        return build_app_command(exe, free_port(), headless=True, manual_clock=False, extra=extra)

    def address() -> str:
        return f"http://127.0.0.1:{mcp_ports[-1]}/mcp"

    handover = {"token": "0" * 64, "lastIssued": 1, "clients": [{"name": "agent-1", "token": ISSUED_TOKEN}]}
    environment = dict(os.environ, **{HANDOVER_VARIABLE: json.dumps(handover)})
    token = url = ""
    try:
        process, _ = launch_app(command, lambda app: wait_for_server(address(), ISSUED_TOKEN, app), cwd=exe.parent, env=environment)
        url = address()
        try:
            token = token_file.read_text().strip()
            call(url, token, "scene_add_node", {"name": NODE_NAME})

            refused, text = post(url, token, "editor_command", {"id": "file.restart"})
            check(refused and text.startswith("unsaved_changes"), f"a restart over an unsaved scene is not refused: {text}")
            answer = json.loads(call(url, token, "editor_command", {"id": "file.restart", "discard": True}))
            check(answer.get("closing") and answer.get("reconnect"), f"the answer does not say what ends and how to come back: {answer}")
            check(process.stop(EXIT_TIMEOUT) == 0, f"the program did not end cleanly: {process.exit_code}\n{process.log_tail()}")
            log = process.log_path.read_text(errors="replace")
            check(token not in log and ISSUED_TOKEN not in log, "a token is in the log")
        finally:
            process.stop()

        wait_for_server(url, token)
        check(token_file.read_text().strip() == token, "the token of the editor folder changed")
        call(url, ISSUED_TOKEN, "status")
        check(NODE_NAME not in call(url, token, "scene_tree"), "the discarded node is in the restarted editor")

        answer = json.loads(call(url, ISSUED_TOKEN, "editor_command", {"id": "file.quit"}))
        check(f"--mcp --mcp-port={mcp_ports[-1]}" in answer.get("reconnect", ""), f"the answer gives no command line to start again: {answer}")
        wait_until_closed(mcp_ports[-1])
    finally:
        if token:
            try:
                post(url, token, "editor_command", {"id": "file.quit", "discard": True})
            except OSError:
                pass  # nothing is left to end


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", type=Path, required=True)
    args = parser.parse_args()
    if not args.exe.is_file():
        print(f"SKIP: no executable {args.exe}")
        return EXIT_SKIPPED
    try:
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
            os.environ["BAGI_EDITOR_DIR"] = folder  # both programs keep the token there, so nothing of the person's is read
            check_relaunch(args.exe.resolve(), Path(folder))
    except (SmokeFailure, AppLaunchError, OSError) as failure:
        print(f"FAIL: {failure}")
        return EXIT_FAILED
    print("PASS")
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
