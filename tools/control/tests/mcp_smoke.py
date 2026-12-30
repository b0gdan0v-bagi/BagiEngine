#!/usr/bin/env python3
"""Smoke test of the editor's own MCP server over a real program: a headless BagiStress editor and the HTTP client of the `mcp` package.

    python tools/control/tests/mcp_smoke.py --exe build/macos-debug/bin/BagiStress

The client connects in its default mode with the token the editor wrote into its user folder, reads the tool list of `assets/mcp/editor.json`, adds
a node and undoes it, and takes a screenshot. It finds a command row, runs it and is refused one of the terminal, plays,
steps, takes the window's picture and the log since a mark, and stops. It writes a script, attaches it to a node and reads in the script log what it
printed once the game plays. A request with no token, or with an `Origin`, is turned away. The editor runs with a content overlay, so the scripts
stay out of the checkout.

The same control client compares `script_guide` of every type of the live schema with `tools/schema/schema_to_luals.py`: the engine and the Python
each write these annotations. Exit code: 0 passed, 1 failed, 77 skipped (no executable, or no `mcp` package).
"""

import argparse
import asyncio
import base64
import contextlib
import json
import os
import re
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "schema"))

from bagi_control_client import BagiControlClient  # noqa: E402
from app_process import DEFAULT_STARTUP_TIMEOUT, AppLaunchError, AppProcess, build_app_command, free_port, launch_app  # noqa: E402
from schema_to_luals import APP_LIBRARY, INPUT_LIBRARY, NODE_LIBRARY, SCRIPT_CALLS_LIBRARY, STORE_LIBRARY, TURN_LIBRARY, VARS_LIBRARY, class_block, struct_classes  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, SmokeFailure, check  # noqa: E402

ENGINE_ROOT = Path(__file__).resolve().parents[3]
TABLE = ENGINE_ROOT / "assets" / "mcp" / "editor.json"
VERSION_HEADER = ENGINE_ROOT / "src" / "Modules" / "BECore" / "Utils" / "EngineVersion.h"
ADDRESS_PATTERN = re.compile(r"MCP: listening on (http://127\.0\.0\.1:\d+/mcp)")
TOKEN_FILE = "mcp-token"
REFUSAL = "MCP: a request was refused with "  # the server says whom it turned away
COMMAND_FAILED = ("[mcp] editor_command failed", "[mcp] editor_panels failed", "[mcp] editor_panel_set failed")  # the journal logs a refusal as an error, also those the smoke asks for
ASKED_REFUSALS = ("panel_closed: ", "command_denied: ", "panel_denied: ")
NODE_NAME = "McpSmokeNode"
SCRIPT_NODE_NAME = "McpSmokeScripted"
SCRIPT_PATH = "assets/scripts/mcp_smoke.luau"
SCRIPT_LINE = "mcp smoke: the script runs"
SCRIPT_TEXT = f'local Smoke = {{}}\nfunction Smoke:start()\n    print("{SCRIPT_LINE}")\nend\nreturn Smoke\n'
BROKEN_PATH = "assets/scripts/mcp_smoke_broken.luau"
BROKEN_TEXT = "local Broken = {}\nlocal = 1\nreturn Broken\n"
BROKEN_LINE = 2
CUT_NOTE = "(cut here: ask script_guide for one type)\n"  # ScriptGuide.cpp
GUIDE_BATCH = 50  # calls of one `batch`, so that a slow machine answers each within the client's timeout
PANEL_COMMAND = "view.poolStrings"
PANEL_BUTTON = "poolStrings.refresh"  # runs only while its panel is open
KEY_PANEL = "StringTablePanel"
KEY_PANEL_COMMAND = "view.stringTable"
KEY_BIND = "strings.keyInput"
KEY_ADD_COMMAND = "stringTable.addKey"
KEY_NAME = "mcp.smoke.key"
DENIED_PANEL = "NewChatPanel"
DENIED_COMMAND = "terminal.newChat"
LONG_COMMAND = "export.start"  # read, never run
STEP_FRAMES = 3
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
CALL_TIMEOUT = 120.0  # generous: ctest runs several tests at a time
EXIT_TIMEOUT = 60.0
SCRIPT_TIMEOUT = 30.0  # from `play` to the line in the script log
POLL_SECONDS = 0.1


def wait_for_address(process: AppProcess) -> str:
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


def is_asked_refusal(line: str) -> bool:
    return any(failed in line for failed in COMMAND_FAILED) and any(code in line for code in ASKED_REFUSALS)


def texts_of(result) -> str:
    return "\n".join(item.text for item in result.content if item.type == "text")


def engine_version() -> str:
    """The version `EngineVersion.h` says, read from its three `#define` lines."""
    numbers = [re.search(rf"#define BE_ENGINE_VERSION_{part} (\d+)", VERSION_HEADER.read_text(encoding="utf-8")) for part in ("MAJOR", "MINOR", "PATCH")]
    check(all(numbers), f"{VERSION_HEADER.name} has no version numbers")
    return ".".join(found.group(1) for found in numbers)


def chain_of(name: str, types: dict) -> list[dict]:
    """The entries of a type and of its ancestors, the type first."""
    chain: list[dict] = []
    while name in types and types[name] not in chain:
        chain.append(types[name])
        name = types[name].get("parent")
    return chain


def check_annotations(client: BagiControlClient) -> None:
    types = {entry["name"]: entry for entry in client.call("schema")["types"]}
    structs = struct_classes(types)
    names = sorted(types)
    compared = 0
    for start in range(0, len(names), GUIDE_BATCH):
        batch = names[start : start + GUIDE_BATCH]
        answers = client.call("batch", {"calls": [{"method": "script_guide", "params": {"type": name}} for name in batch]})["results"]
        for name, answer in zip(batch, answers, strict=True):
            check(answer["ok"], f"script_guide of {name} failed: {answer.get('error')}")
            text = answer["result"]["text"]
            if text.endswith(CUT_NOTE):
                continue
            expected = "\n".join(class_block(entry, types, structs) for entry in chain_of(name, types))
            check(text == expected, f"script_guide of {name} differs from schema_to_luals.py:\n{text}\n--- expected ---\n{expected}")
            compared += 1
    check(compared > 0, "script_guide gave no annotation to compare")
    index = client.call("script_guide", {})["text"]
    check(INPUT_LIBRARY in index, f"the index of script_guide differs from schema_to_luals.py on `input`:\n{index}")
    check(STORE_LIBRARY in index, f"the index of script_guide differs from schema_to_luals.py on `bagi.store`:\n{index}")
    check(VARS_LIBRARY in index, f"the index of script_guide differs from schema_to_luals.py on `bagi.vars`:\n{index}")
    check(NODE_LIBRARY in index, f"the index of script_guide differs from schema_to_luals.py on the scene nodes:\n{index}")
    check(SCRIPT_CALLS_LIBRARY in index, f"the index of script_guide differs from schema_to_luals.py on script events, calls and elements:\n{index}")
    check(APP_LIBRARY in index, f"the index of script_guide differs from schema_to_luals.py on `bagi.audio`, `bagi.quality`, `bagi.theme` and `bagi.takeBack`:\n{index}")
    check(TURN_LIBRARY in index, f"the index of script_guide differs from schema_to_luals.py on `bagi.turn`:\n{index}")


async def check_scripts(call, overlay: Path) -> None:
    async def answer(name: str, arguments: dict | None = None) -> dict:
        return json.loads(texts_of(await call(name, arguments)))

    written = await answer("script_write", {"path": SCRIPT_PATH, "text": SCRIPT_TEXT})
    check(written["created"] and "error" not in written, f"script_write of a new script: {written}")
    file = Path(written["file"])
    check(file.resolve().is_relative_to(overlay.resolve()) and file.is_file(), f"the script was written outside the content overlay: {file}")
    check(not (ENGINE_ROOT / SCRIPT_PATH).exists(), f"the script is in the checkout: {ENGINE_ROOT / SCRIPT_PATH}")
    listed = (await answer("script_list"))["scripts"]
    check(SCRIPT_PATH in listed, f"script_list does not name the written script: {listed}")
    read = (await answer("script_read", {"path": SCRIPT_PATH}))["text"]
    check(read == SCRIPT_TEXT, f"script_read gave another text: {read!r}")

    await call("scene_add_node", {"name": SCRIPT_NODE_NAME})
    await call("scene_add_component", {"node": SCRIPT_NODE_NAME, "component": "ScriptComponent"})
    await call("scene_set", {"node": SCRIPT_NODE_NAME, "component": "ScriptComponent", "path": "script", "value": SCRIPT_PATH})

    check((await answer("play"))["playState"] == "Play", "play did not start the game")
    deadline = time.monotonic() + SCRIPT_TIMEOUT
    while True:
        lines = (await answer("script_log"))["lines"]
        if any(SCRIPT_LINE in line["message"] for line in lines):
            break
        check(time.monotonic() < deadline, f"the script log does not hold the line of the script: {lines}")
        await asyncio.sleep(POLL_SECONDS)
    error = (await answer("scene_get", {"node": SCRIPT_NODE_NAME, "component": "ScriptComponent", "path": "error"}))["value"]
    check(error == "", f"the script component has an error: {error}")
    check((await answer("stop"))["playState"] == "Edit", "stop did not end the game")

    broken = await answer("script_write", {"path": BROKEN_PATH, "text": BROKEN_TEXT})
    check(broken.get("error", "").startswith(f"{BROKEN_PATH}:{BROKEN_LINE}:"), f"script_write of a broken script: {broken}")


async def check_commands(agent, call) -> None:
    """The tools that run commands and play: the version, the table of commands, a closed panel, a denied row, one Play over `step`."""

    async def answer(name: str, arguments: dict | None = None) -> dict:
        return json.loads(texts_of(await call(name, arguments)))

    status = await answer("status")
    check(status.get("engineVersion") == engine_version(), f"status says engineVersion {status.get('engineVersion')!r}, not {engine_version()!r}")
    check(status["playState"] == "Edit", f"the editor does not start in Edit: {status['playState']}")

    groups = await answer("editor_commands")
    check(groups["total"] > 0 and groups["groups"], f"editor_commands lists no group: {groups}")
    check(all(group["count"] > 0 for group in groups["groups"]), f"a group of editor_commands is empty: {groups}")
    listed = await answer("editor_commands", {"group": DENIED_COMMAND.split(".")[0]})
    check(DENIED_COMMAND not in {item["id"] for item in listed["rows"]}, f"{DENIED_COMMAND} is listed though it is denied: {listed}")

    row = await answer("editor_commands", {"id": PANEL_COMMAND})
    check(row["id"] == PANEL_COMMAND and row["panel"]["open"] is False, f"{PANEL_COMMAND} is not a row of a closed panel: {row}")

    closed = await agent.call_tool("editor_command", {"id": PANEL_BUTTON})
    check(closed.is_error and texts_of(closed).startswith("panel_closed"), f"a button of a closed panel is not panel_closed: {texts_of(closed)}")

    opened = await answer("editor_command", {"id": PANEL_COMMAND})
    check(opened.get("ran") is True and opened["panel"]["open"] is True, f"{PANEL_COMMAND} did not open its panel: {opened}")

    denied = await agent.call_tool("editor_command", {"id": DENIED_COMMAND})
    check(denied.is_error and texts_of(denied).startswith("command_denied"), f"{DENIED_COMMAND} is not refused as command_denied: {texts_of(denied)}")
    check((await answer("status"))["playState"] == "Edit", "the editor does not answer after a denied command")

    await check_panels(agent, call)

    mark = (await answer("log_mark"))["mark"]
    check((await answer("play"))["playState"] == "Play", "play did not start the game")
    await call("step", {"frames": STEP_FRAMES})
    check((await answer("status"))["playState"] == "Play", "the game does not play after step")
    shot = await call("screenshot")
    images = [item for item in shot.content if item.type == "image"]
    check(len(images) == 1 and images[0].mime_type == "image/png", "screenshot gave no PNG image")
    check(base64.b64decode(images[0].data).startswith(PNG_SIGNATURE), "the screenshot is no PNG")
    since = await answer("log_since", {"mark": mark, "level": "error"})
    check(since["errors"] == 0, f"the run logged errors: {since}")
    check((await answer("stop"))["playState"] == "Edit", "stop did not bring the editor back to Edit")


async def check_context(call) -> None:
    """The editor's context is read with tools that exist already: the selection, the errors, the panels and the state; a long row names its watch (none is run: a build is a real process)."""

    async def answer(name: str, arguments: dict | None = None) -> dict:
        return json.loads(texts_of(await call(name, arguments)))

    check("count" in await answer("editor_selection"), "editor_selection answers no count")
    errors = await answer("log_since", {"mark": 0, "level": "error"})
    check("errors" in errors and "next" in errors, f"log_since of level error answers {errors}")
    panels = await answer("editor_panels")
    check(panels["panels"], f"editor_panels lists no panel: {panels}")
    check("playState" in await answer("status"), "status answers no playState")
    listed = await answer("asset_list", {"kind": "Texture", "limit": 1})
    check("total" in listed and "assets" in listed, f"asset_list answers {listed}")

    row = await answer("editor_commands", {"id": LONG_COMMAND})
    if row["available"]:
        check(row.get("watch"), f"{LONG_COMMAND} is a long row and lists no watch: {row}")
    else:
        print(f"note: this editor does not offer {LONG_COMMAND}, its watch is not checked")


async def check_panels(agent, call) -> None:
    """A panel's model over MCP: the String Table's key field is set, its Add button run, and the flag the button raises is read; the chat panel is denied."""

    async def answer(name: str, arguments: dict | None = None) -> dict:
        return json.loads(texts_of(await call(name, arguments)))

    listed = await answer("editor_panels")
    ids = {panel["id"] for panel in listed["panels"]}
    check(KEY_PANEL in ids and DENIED_PANEL not in ids, f"editor_panels lists {sorted(ids)}")
    denied = await agent.call_tool("editor_panels", {"id": DENIED_PANEL})
    check(denied.is_error and texts_of(denied).startswith("panel_denied"), f"{DENIED_PANEL} is not refused as panel_denied: {texts_of(denied)}")

    closed = await agent.call_tool("editor_panel_set", {"id": KEY_PANEL, "bind": KEY_BIND, "value": KEY_NAME})
    check(closed.is_error and texts_of(closed).startswith("panel_closed"), f"a field of a closed panel is not panel_closed: {texts_of(closed)}")
    check((await answer("editor_command", {"id": KEY_PANEL_COMMAND}))["panel"]["open"] is True, f"{KEY_PANEL_COMMAND} did not open its panel")

    panel = await answer("editor_panels", {"id": KEY_PANEL})
    check(KEY_BIND in {control["bind"] for control in panel["controls"]}, f"{KEY_PANEL} has no control {KEY_BIND}: {panel}")
    command = await answer("editor_commands", {"id": KEY_ADD_COMMAND})
    check(KEY_BIND in {item["bind"] for item in command.get("inputs", [])}, f"{KEY_ADD_COMMAND} lists no input {KEY_BIND}: {command}")

    written = await answer("editor_panel_set", {"id": KEY_PANEL, "bind": KEY_BIND, "value": KEY_NAME})
    check(written["value"] == KEY_NAME and written["version"] != panel["version"], f"editor_panel_set answered {written}")
    check((await answer("editor_command", {"id": KEY_ADD_COMMAND}))["ran"] is True, f"{KEY_ADD_COMMAND} did not run")
    dirty = await answer("editor_panels", {"id": KEY_PANEL, "bind": "strings.dirty"})
    check(dirty["value"] is True, f"the string table is not dirty after addKey: {dirty}")
    await call("editor_command", {"id": KEY_PANEL_COMMAND})


JOURNAL_FOLDER = "journal"
JOURNALED_TOOLS = ("scene_add_node", "scene_tree", "history", "undo", "viewport_screenshot", "editor_command", "editor_selection", "log_since", "editor_panels", "play", "step", "stop")


def check_journal(folder: Path, token: str) -> None:
    """The run's journal holds a line per `tools/call` of the lasting client `mcp`, and never the token."""
    files = sorted((folder / JOURNAL_FOLDER).glob("mcp-*.jsonl"))
    check(len(files) == 1, f"the journal folder holds {len(files)} files, not one")
    text = files[0].read_text(encoding="utf-8")
    check(token not in text, "the token is in the journal")
    lines = [json.loads(line) for line in text.splitlines()]
    check(all(line.get("client") == "mcp" for line in lines), f"a journal line names another client: {lines}")
    tools = {line["tool"] for line in lines}
    missing = [name for name in JOURNALED_TOOLS if name not in tools]
    check(not missing, f"the journal has no line for {missing}")


async def check_server(url: str, token: str, overlay: Path) -> None:
    import httpx2
    import mcp
    from mcp.client.streamable_http import streamable_http_client

    expected = json.loads(TABLE.read_text(encoding="utf-8"))["tools"]
    async with httpx2.AsyncClient(headers={"Authorization": f"Bearer {token}"}, timeout=CALL_TIMEOUT) as http:
        async with mcp.Client(streamable_http_client(url, http_client=http)) as agent:

            async def call(name: str, arguments: dict | None = None):
                result = await agent.call_tool(name, arguments or {})
                check(not result.is_error, f"{name} failed: {texts_of(result)}")
                return result

            listed = (await agent.list_tools()).tools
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

            await check_commands(agent, call)
            await check_context(call)
            await check_scripts(call, overlay)


def described(error: BaseException) -> str:
    """The type and the text; of a task group's error those of every error in it."""
    grouped = getattr(error, "exceptions", None)  # BaseExceptionGroup is not in Python 3.10
    return "; ".join(map(described, grouped)) if grouped else f"{type(error).__name__}: {error}"


def failed_run(error: Exception, client: BagiControlClient, process: AppProcess) -> SmokeFailure:
    """What went wrong and what the editor did; reads the log before it goes away with the process."""
    with contextlib.suppress(Exception):  # whatever failed, the editor may still take this, and one that does not is killed
        client.call("quit")
    process.stop(EXIT_TIMEOUT)
    report = [described(error)]
    if process.killed_after is not None:
        report.append(process.exit_report("the program"))
    report.append(f"--- app log (tail) ---\n{process.log_tail()}")
    return SmokeFailure("\n".join(report))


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
            overlay = Path(folder) / "overlay"  # without it `script_write` writes into the checkout
            ports: list[int] = []

            def command() -> list[str]:
                ports.append(free_port())
                return build_app_command(exe, ports[-1], headless=True, manual_clock=False, extra=["--editor", "--mcp", "--mcp-port=0", f"--content-overlay={overlay}"])

            process, client = launch_app(command, lambda app: app.connect(ports[-1]), cwd=exe.parent)
            try:
                url = wait_for_address(process)
                token = (Path(folder) / TOKEN_FILE).read_text().strip()
                check_refusals(url, token)
                check_annotations(client)
                asyncio.run(asyncio.wait_for(check_server(url, token, overlay), CALL_TIMEOUT))
                client.call("quit")
                client.close()
                check(process.stop(EXIT_TIMEOUT) == 0, f"the program did not quit cleanly: {process.exit_code}\n{process.log_tail()}")
                check(token not in process.log_path.read_text(errors="replace"), "the token is in the log")
                check_journal(Path(folder), token)
                problems = [line for line in process.log_problems() if REFUSAL not in line and not is_asked_refusal(line)]
                check(not problems, "warnings or errors in the log:\n" + "\n".join(problems))
            except Exception as error:  # a timeout, a lost connection and an HTTP error would end the script without the log
                raise failed_run(error, client, process) from error
            finally:
                process.stop()
    except (SmokeFailure, AppLaunchError) as failure:
        print(f"FAIL: {failure}")
        return EXIT_FAILED
    print("PASS")
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
