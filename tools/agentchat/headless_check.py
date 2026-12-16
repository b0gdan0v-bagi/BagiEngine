"""Runs the agent chat end to end in a headless editor, with the real bridge, and fails when any step does not hold.

    python tools/agentchat/headless_check.py --exe build/macos-debug/bin/BagiStress [--backend fake|claude_code]

The editor starts as the skill `/artgen` starts it (`--editor --headless --manual-clock --control` on a free port, a throw-away
BAGI_EDITOR_DIR), the bridge as `agentchat_bridge.py --backend <backend> --exit-with-editor`. Then: the bridge connects, a message is sent, the
reply and its tool rows and the end of the turn are in the transcript, Clear empties it, and the editor quits and takes the bridge with it,
with no `step` call: the frame counter stays at 0 until the picture of the Viewport is asked for (a deferred call, it takes frames). Before the bridge starts
the check plays a sidecar by hand over its own connection and sees a restarted one end the running turn; with the bridge up it reads `editor_selection`
(nothing selected: a node cannot be selected over the API, so the content of a selection is the C++ test's) and `viewport_screenshot`.

`--backend fake` (the default): the scripted echo. `--backend claude_code`: the real ClaudeCodeBackend over tests/fake_claude.py, which starts the
real tool server it was given (settings through a throw-away file, never the machine's local.json), adds a node and reads the selection
(`editor_selection`); the tool server opens the turn's edit group at the write and commits it when its input closes, so the check waits for the
history to show no open group, then reads one step labelled `agent: <the message>` with the author `agentchat`, undoes it and sees the node gone.
The turn's `usage` in `agentchat_state` is the fake `claude`'s numbers (120 tokens in, 34 out, 0.0123 dollars: the bridge sums the `Usage` events and
the editor keeps them), and the scripted backend's turn has none. It needs the `mcp` package.
Exit codes: 0 passed, 1 failed, 77 skipped (no executable, a build without the editor, no `mcp`).
"""

import argparse
import base64
import contextlib
import importlib.util
import json
import os
import struct
import subprocess
import sys
import tempfile
import time
from collections.abc import Callable, Iterator, Sequence
from pathlib import Path
from typing import Any

AGENTCHAT_DIR = Path(__file__).resolve().parent
CONTROL_DIR = AGENTCHAT_DIR.parent / "control"
sys.path.insert(0, str(CONTROL_DIR))

from bagi_control_client import ControlError  # noqa: E402
from bagi_session import GameSession, SessionError  # noqa: E402

EXIT_PASSED = 0
EXIT_FAILED = 1
EXIT_SKIPPED = 77
EDITOR_DIR_VARIABLE = "BAGI_EDITOR_DIR"  # where the editor keeps its per-user files (widgets-module.md): a temp folder, never the real one
RUN_MODE_EDITOR = "Editor"
BRIDGE_SCRIPT = AGENTCHAT_DIR / "agentchat_bridge.py"
CONNECT_TIMEOUT_S = 15.0
TURN_TIMEOUT_S = 20.0
BRIDGE_EXIT_TIMEOUT_S = 10.0
POLL_INTERVAL_S = 0.1
SERVICE_STATE_READY = "ready"
TURN_DONE = "Done"
TOOL_DONE = "done"
ROLE_ASSISTANT = "assistant"
ROLE_USER = "user"
# Long enough for several pieces of the fake backend
MESSAGE = "Hello, agent: please echo this sentence back."
BACKENDS = ("fake", "claude_code")
FAKE_CLAUDE = AGENTCHAT_DIR / "tests" / "fake_claude.py"
FAKE_CLAUDE_REPLY = "Done with the tools."
# What tests/fake_claude.py puts in its `result` event: 120 and 34 tokens, total_cost_usd 0.0123
FAKE_CLAUDE_USAGE = {"inputTokens": 120, "outputTokens": 34, "costUsd": 0.0123}
CLIENT_NAME = "agentchat"
NODE_NAME = "AgentChatCheckNode"
# What the fake `claude` calls on the tool server: one node, its check, then a read of the selection. The tool server opens and commits the group.
EDIT_STEPS = [["scene_add_node", {"name": NODE_NAME}], ["content_validate", {}], ["editor_selection", {}]]
# The tool server commits when its input closes, which the fake `claude` does just before it prints its result
COMMIT_TIMEOUT_S = 10.0
SIDECAR_RESTARTED = "the sidecar restarted"
TURN_FAILED = "Failed"
PICTURE_MAX_SIZE = 256
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
PNG_HEADER_BYTES = 24  # signature, the IHDR chunk's length and name, then width and height as big-endian 32-bit numbers
SKIP_NO_MCP = "the claude_code check needs the `mcp` package in this interpreter (.venv/bin/python)"


class CheckFailed(Exception):
    """A step of the flow did not hold; the message says which and what was seen."""


def check(condition: object, message: str) -> None:
    if not condition:
        raise CheckFailed(message)


def say(message: str) -> None:
    print(message, flush=True)


def wait_until(probe: Callable[[], Any], timeout: float, what: str) -> Any:
    """Polls `probe` until it gives a truthy value; fails with `what` after `timeout` seconds."""
    deadline = time.monotonic() + timeout
    while True:
        value = probe()
        if value:
            return value
        check(time.monotonic() < deadline, f"timed out after {timeout:.0f} s waiting for {what}")
        time.sleep(POLL_INTERVAL_S)


@contextlib.contextmanager
def temporary_editor_directory() -> Iterator[None]:
    """The editor writes its layout and preferences under $BAGI_EDITOR_DIR on exit; the game started inside inherits the variable."""
    previous = os.environ.get(EDITOR_DIR_VARIABLE)
    with tempfile.TemporaryDirectory() as folder:
        os.environ[EDITOR_DIR_VARIABLE] = folder
        try:
            yield
        finally:
            if previous is None:
                del os.environ[EDITOR_DIR_VARIABLE]
            else:
                os.environ[EDITOR_DIR_VARIABLE] = previous


def start_editor(session: GameSession, exe: Path, content_overlay: str | None = None, extra: Sequence[str] = ()) -> dict[str, Any]:
    """The editor of the check; answers `{port, status, ...}`. `{}` when the build has no editor (`--editor` left it in the Game mode)."""
    description = session.launch(str(exe), editor=True, content_overlay=content_overlay, extra=extra)
    status = description["status"]
    if status["runMode"] != RUN_MODE_EDITOR:
        return {}
    check(status["window"]["headless"] is True, f"the editor is not headless: {status['window']}")
    state = session.call("agentchat_state")
    check(state["service"]["connected"] is False and state["messages"] == [], f"a fresh editor's agentchat_state is not empty: {state}")
    say(f"editor: {status['runMode']}, headless, control port {description['port']}, agentchat_state answers at frame {status.get('frame')}")
    return description


def write_settings(path: Path, claude_code: dict[str, Any] | None = None) -> Path:
    """The settings of a claude_code check: the given block, by default the fake `claude`, and this interpreter for the tool server; the bridge never reads the machine's file."""
    claude_code = claude_code or {"command": [sys.executable, str(FAKE_CLAUDE)]}
    path.write_text(json.dumps({"backend": "claude_code", "python": sys.executable, "claude_code": claude_code}), encoding="utf-8")
    return path


def start_bridge(port: int, log_path: Path, backend: str, settings_path: Path, steps: list[list[Any]] = EDIT_STEPS) -> subprocess.Popen:
    """The bridge as the editor's panel will start it: gone with the editor. `steps` are the tool calls of the fake `claude`."""
    environment = {**os.environ, "FAKE_CLAUDE_MODE": "mcp", "FAKE_CLAUDE_STEPS": json.dumps(steps)}
    log = open(log_path, "wb")
    command = [sys.executable, str(BRIDGE_SCRIPT), "--port", str(port), "--backend", backend, "--settings", str(settings_path), "--exit-with-editor"]
    try:
        return subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT, env=environment)
    finally:
        log.close()


def run_restart_rule(session: GameSession) -> None:
    """A sidecar that polls with another `turn` than the editor's running one ends that turn at once, not after the silence timeout.

    The check is the sidecar here, over its own connection, before the bridge exists: the bridge's polls would take the message."""
    session.call("agentchat_poll", {"state": SERVICE_STATE_READY, "backend": "check", "turn": 0})
    sent = session.call("agentchat_send", {"text": MESSAGE})
    handed = session.call("agentchat_poll", {"state": "busy", "backend": "check", "turn": 0})
    check(handed.get("request", {}).get("turn") == sent["turn"], f"the poll did not hand over turn {sent['turn']}: {handed}")
    check(session.call("agentchat_state")["turn"]["state"] == "Running", "the handed-over turn is not Running")
    # The restarted sidecar runs nothing; it stays "busy" so that `wait_for_service` waits for the bridge's own "ready" and not for this connection's
    session.call("agentchat_poll", {"state": "busy", "backend": "check", "turn": 0})
    turn = session.call("agentchat_state")["turn"]
    check(turn["state"] == TURN_FAILED and SIDECAR_RESTARTED in (turn.get("error") or ""), f"the restarted sidecar did not end the running turn: {turn}")
    session.call("agentchat_clear")
    say(f"restart: a poll with turn 0 ended turn {sent['turn']} {TURN_FAILED} ({SIDECAR_RESTARTED})")


def run_selection_read(session: GameSession) -> None:
    """Nothing is selected in a fresh editor; a node cannot be selected over the API, so the content of a selection is tested in C++."""
    answer = session.call("editor_selection")
    check(answer["count"] == 0 and answer["nodes"] == [], f"editor_selection with nothing selected is {answer}")
    say("editor_selection: count 0")


def run_viewport_picture(session: GameSession) -> None:
    """The Viewport's render target as a PNG within `maxSize`; the headless editor draws it on the software renderer."""
    answer = session.call("viewport_screenshot", {"maxSize": PICTURE_MAX_SIZE})
    data = base64.b64decode(answer["png_base64"], validate=True)
    check(data[: len(PNG_SIGNATURE)] == PNG_SIGNATURE, f"viewport_screenshot is not a PNG: starts with {data[:8]!r}")
    width, height = struct.unpack(">II", data[PNG_HEADER_BYTES - 8 : PNG_HEADER_BYTES])
    check((width, height) == (answer["width"], answer["height"]), f"the PNG is {width}x{height}, the answer says {answer['width']}x{answer['height']}")
    check(0 < max(width, height) <= PICTURE_MAX_SIZE, f"the picture is {width}x{height}, over maxSize {PICTURE_MAX_SIZE}")
    say(f"viewport_screenshot: a {width}x{height} PNG")


def wait_for_service(session: GameSession, bridge: subprocess.Popen) -> None:
    def ready() -> bool:
        check(bridge.poll() is None, f"the bridge exited with code {bridge.returncode} before it connected")
        service = session.call("agentchat_state")["service"]
        return service["connected"] and service["state"] == SERVICE_STATE_READY

    wait_until(ready, CONNECT_TIMEOUT_S, "the bridge to connect, ready")
    say("bridge: connected, ready")


def send_and_wait(session: GameSession, message: str = MESSAGE, timeout: float = TURN_TIMEOUT_S) -> dict[str, Any]:
    """Sends `message`, waits for the end of the turn and returns `agentchat_state`, whose transcript must be the user's message and one reply."""
    sent = session.call("agentchat_send", {"text": message})
    check(sent["serviceConnected"] is True, f"agentchat_send says the sidecar is not connected: {sent}")

    def finished() -> dict[str, Any] | None:
        state = session.call("agentchat_state")
        check(state["turn"]["state"] not in ("Failed", "Cancelled"), f"the turn ended {state['turn']['state']}: {state['turn'].get('error')}")
        return state if state["turn"]["state"] == TURN_DONE else None

    state = wait_until(finished, timeout, "the turn to be Done")
    messages = state["messages"]
    check([message["role"] for message in messages] == [ROLE_USER, ROLE_ASSISTANT], f"the transcript is not a user and an assistant message: {messages}")
    check(messages[0]["text"] == message, f"the user's message is {messages[0]['text']!r}")
    return state


def run_turn(session: GameSession) -> None:
    state = send_and_wait(session)
    messages = state["messages"]
    check("usage" not in state["turn"], f"the scripted backend reports no usage, but the turn has {state['turn'].get('usage')}")
    check(messages[1]["text"] == MESSAGE, f"the reply is {messages[1]['text']!r}, expected the echo of the text")
    tools = messages[1]["tools"]
    check(len(tools) == 1 and tools[0]["state"] == TOOL_DONE, f"the assistant's message has the tool rows {tools}, expected one {TOOL_DONE}")
    say(f"turn: the reply of {len(MESSAGE)} characters came back with one tool call, done")


def node_paths(session: GameSession) -> list[str]:
    return [node["path"] for node in session.call("scene_tree")["nodes"]]


def committed_history(session: GameSession) -> dict[str, Any] | None:
    """The history when no edit group is open, else None."""
    history = session.call("history")
    return None if history["group"] else history


def run_edit_turn(session: GameSession) -> None:
    """The claude_code turn: the fake `claude` edits the scene through the real tool server, which makes the turn one edit group."""
    check(NODE_NAME not in node_paths(session), f"the scene has {NODE_NAME} before the turn")
    state = send_and_wait(session)
    messages = state["messages"]
    check(state["turn"].get("usage") == FAKE_CLAUDE_USAGE, f"the turn's usage is {state['turn'].get('usage')}, expected {FAKE_CLAUDE_USAGE}")
    say(f"usage: {FAKE_CLAUDE_USAGE} reached agentchat_state.turn")
    check(messages[1]["text"] == FAKE_CLAUDE_REPLY, f"the reply is {messages[1]['text']!r}, expected {FAKE_CLAUDE_REPLY!r}")
    tools = messages[1]["tools"]
    check(len(tools) == len(EDIT_STEPS) and all(tool["state"] == TOOL_DONE for tool in tools), f"the tool rows are {tools}, expected {len(EDIT_STEPS)} {TOOL_DONE}")
    check([tool["name"] for tool in tools][-1].endswith(EDIT_STEPS[-1][0]), f"the last tool row is {tools[-1]}, expected {EDIT_STEPS[-1][0]}")
    say(f"turn: {len(tools)} tool calls through the tool server, all done")
    check(NODE_NAME in node_paths(session), f"the scene has no {NODE_NAME} after the turn: {node_paths(session)}")
    label = f"agent: {MESSAGE}"
    history = wait_until(lambda: committed_history(session), COMMIT_TIMEOUT_S, "the tool server to commit the turn's group")
    steps = [(step["label"], step["author"]) for step in history["steps"]]
    check(steps.count((label, CLIENT_NAME)) == 1 and steps[-1] == (label, CLIENT_NAME), f"the history is {history}, expected one step {label!r} by {CLIENT_NAME} last and no open group")
    say(f"edit: {NODE_NAME} is in the scene, one history step labelled {label!r} by {CLIENT_NAME}")
    session.call("undo")
    check(NODE_NAME not in node_paths(session), f"undo left {NODE_NAME} in the scene")
    say("undo: the node is gone")


def run_flow(session: GameSession, bridge: subprocess.Popen, backend: str) -> None:
    wait_for_service(session, bridge)
    if backend == "claude_code":
        run_edit_turn(session)
    else:
        run_turn(session)
    session.call("agentchat_clear")
    check(session.call("agentchat_state")["messages"] == [], "Clear left messages in the transcript")
    say("clear: the transcript is empty")
    run_selection_read(session)
    status = session.call("status")
    check(status["frame"] == 0, f"the flow needed frames: the frame counter is {status['frame']}")
    say("frames: none needed, counter at 0")
    run_viewport_picture(session)
    errors = session.call("status")["log"]["errors"]
    check(errors == 0, f"the editor logged {errors} errors")


def end_processes(session: GameSession, bridge: subprocess.Popen) -> None:
    """Quits the editor and checks that the bridge follows it by itself."""
    session.quit()
    try:
        bridge.wait(BRIDGE_EXIT_TIMEOUT_S)
    except subprocess.TimeoutExpired:
        bridge.kill()
        bridge.wait()
        raise CheckFailed(f"the bridge did not exit within {BRIDGE_EXIT_TIMEOUT_S:.0f} s of the editor")
    check(bridge.returncode == 0, f"the bridge exited with code {bridge.returncode}")
    say("end: the editor quit and the bridge followed it")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", type=Path, required=True, help="a built game with the editor, e.g. build/macos-debug/bin/BagiStress")
    parser.add_argument("--backend", choices=BACKENDS, default="fake", help="fake: the scripted echo; claude_code: the real backend over the fake `claude` and the real tool server")
    args = parser.parse_args(argv)
    exe = args.exe.expanduser().resolve()
    if not exe.is_file():
        say(f"SKIPPED: there is no executable at {exe}")
        return EXIT_SKIPPED
    if args.backend == "claude_code" and importlib.util.find_spec("mcp") is None:
        say(f"SKIPPED: {SKIP_NO_MCP}")
        return EXIT_SKIPPED

    session = GameSession()
    bridge: subprocess.Popen | None = None
    with temporary_editor_directory(), tempfile.TemporaryDirectory() as scratch:
        bridge_log = Path(scratch) / "bridge.log"
        try:
            description = start_editor(session, exe)
            if not description:
                say("SKIPPED: this build has no editor")
                session.close()
                return EXIT_SKIPPED
            settings_path = write_settings(Path(scratch) / "settings.json")
            run_restart_rule(session)
            bridge = start_bridge(description["port"], bridge_log, args.backend, settings_path)
            run_flow(session, bridge, args.backend)
            end_processes(session, bridge)
            problems = session.log_problems()
            check(not problems, "the editor's log has problem lines:\n" + "\n".join(problems[:10]))
        except (CheckFailed, SessionError, ControlError) as error:
            say(f"FAILED: {error}")
            if bridge is not None:
                say("--- bridge log ---\n" + bridge_log.read_text(errors="replace")[-2000:])
            with contextlib.suppress(SessionError):
                say("--- editor log (tail) ---\n" + session.game_log())
            return EXIT_FAILED
        finally:
            session.close()
            if bridge is not None and bridge.poll() is None:
                bridge.kill()
                bridge.wait()
    say("PASSED")
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
