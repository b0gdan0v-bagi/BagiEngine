#!/usr/bin/env python3
"""Smoke test of the editor's own MCP server over a real program: a headless BagiStress editor and the HTTP client of the `mcp` package.

    python tools/control/tests/mcp_smoke.py --exe build/macos-debug/bin/BagiStress

The client connects in its default mode with the token the editor wrote into its user folder, reads the tool list of `assets/mcp/editor.json`, adds
a node and undoes it, and takes a screenshot. A request with no token, or with an `Origin`, is turned away. Exit code: 0 passed, 1 failed,
77 skipped (no executable, or no `mcp` package).
"""

import argparse
import asyncio
import base64
import json
import os
import re
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from game_process import DEFAULT_STARTUP_TIMEOUT, GameLaunchError, GameProcess, build_game_command, free_port  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, SmokeFailure, check  # noqa: E402

TABLE = Path(__file__).resolve().parents[3] / "assets" / "mcp" / "editor.json"
ADDRESS_PATTERN = re.compile(r"MCP: listening on (http://127\.0\.0\.1:\d+/mcp)")
TOKEN_FILE = "mcp-token"
REFUSAL = "MCP: a request was refused with "  # the server says whom it turned away
NODE_NAME = "McpSmokeNode"
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
CALL_TIMEOUT = 120.0  # generous: ctest runs several tests at a time
EXIT_TIMEOUT = 60.0
POLL_SECONDS = 0.1


def wait_for_address(process: GameProcess) -> str:
    deadline = time.monotonic() + DEFAULT_STARTUP_TIMEOUT
    while time.monotonic() < deadline:
        found = ADDRESS_PATTERN.search(process.log_path.read_text(errors="replace"))
        if found:
            return found.group(1)
        check(process.exit_code is None, f"the program exited with code {process.exit_code}\n{process.log_tail()}")
        time.sleep(POLL_SECONDS)
    raise SmokeFailure(f"the program logged no MCP address\n{process.log_tail()}")


def check_refusals(url: str, token: str) -> None:
    import httpx2

    message = {"jsonrpc": "2.0", "id": 1, "method": "ping"}
    with httpx2.Client(timeout=CALL_TIMEOUT) as http:
        unknown = http.post(url, json=message)
        check(unknown.status_code == 401, f"a request with no token got {unknown.status_code}")
        headers = {"Authorization": f"Bearer {token}", "Origin": "http://127.0.0.1"}
        page = http.post(url, json=message, headers=headers)
        check(page.status_code == 403, f"a request with an Origin got {page.status_code}")


def texts_of(result) -> str:
    return "\n".join(item.text for item in result.content if item.type == "text")


async def play(url: str, token: str) -> None:
    import httpx2
    import mcp
    from mcp.client.streamable_http import streamable_http_client

    expected = json.loads(TABLE.read_text(encoding="utf-8"))["tools"]
    async with httpx2.AsyncClient(headers={"Authorization": f"Bearer {token}"}, timeout=CALL_TIMEOUT) as http:
        async with mcp.Client(streamable_http_client(url, http_client=http)) as client:

            async def call(name: str, arguments: dict | None = None):
                result = await client.call_tool(name, arguments or {})
                check(not result.is_error, f"{name} failed: {texts_of(result)}")
                return result

            listed = (await client.list_tools()).tools
            served = [(tool.name, tool.description, tool.input_schema) for tool in listed]
            wanted = [(tool["name"], tool["description"], tool["inputSchema"]) for tool in expected]
            check(served == wanted, f"tools/list differs from {TABLE.name}: {[name for name, _, _ in served]}")

            await call("scene_add_node", {"name": NODE_NAME})
            check(NODE_NAME in texts_of(await call("scene_tree")), "the added node is not in the tree")
            history = texts_of(await call("history"))
            check('"mcp"' in history, f"the edit history does not name the client mcp: {history}")
            await call("undo")
            check(NODE_NAME not in texts_of(await call("scene_tree")), "the node is still there after undo")

            shot = await call("viewport_screenshot")
            images = [item for item in shot.content if item.type == "image"]
            check(len(images) == 1 and images[0].mime_type == "image/png", "viewport_screenshot gave no PNG image")
            check(base64.b64decode(images[0].data).startswith(PNG_SIGNATURE), "the image is no PNG")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", type=Path, required=True)
    args = parser.parse_args()
    if not args.exe.is_file():
        print(f"SKIP: no executable {args.exe}")
        return EXIT_SKIPPED
    try:
        import httpx2  # noqa: F401
        import mcp  # noqa: F401
    except ImportError as error:
        print(f"SKIP: {error} (the `mcp` package of .venv)")
        return EXIT_SKIPPED
    exe = args.exe.resolve()
    try:
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
            os.environ["BAGI_EDITOR_DIR"] = folder  # the editor keeps the token there, so nothing of the person's is read
            port = free_port()
            command = build_game_command(exe, port, headless=True, manual_clock=False, extra=["--editor", "--mcp", "--mcp-port=0"])
            with GameProcess(command, cwd=exe.parent) as process:
                client = process.connect(port)
                url = wait_for_address(process)
                token = (Path(folder) / TOKEN_FILE).read_text().strip()
                check_refusals(url, token)
                asyncio.run(asyncio.wait_for(play(url, token), CALL_TIMEOUT))
                client.call("quit")
                client.close()
                check(process.stop(EXIT_TIMEOUT) == 0, f"the program did not quit cleanly: {process.exit_code}\n{process.log_tail()}")
                check(token not in process.log_path.read_text(errors="replace"), "the token is in the log")
                problems = [line for line in process.log_problems() if REFUSAL not in line]
                check(not problems, "warnings or errors in the log:\n" + "\n".join(problems))
    except (SmokeFailure, GameLaunchError) as failure:
        print(f"FAIL: {failure}")
        return EXIT_FAILED
    print("PASS")
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
