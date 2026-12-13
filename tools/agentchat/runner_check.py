"""Runs the chat whose agent is inside the editor end to end, with no Python sidecar and no model, and fails when any step does not hold.

    python tools/agentchat/runner_check.py --exe build/macos-debug/bin/BagiStress

A headless editor on the manual clock starts with a throw-away BAGI_EDITOR_DIR whose `agent.json` names `tests/fake_claude.py` as the program. The
check opens the Chat window and presses **Start the agent** as a person does, sends a message over the control API, and sees the program reach the
editor's own MCP server with the settings file the editor wrote for it: the node it adds is one history step `agent: <the message>` by `agentchat`,
and the panel's **Revert turn** takes it back. It needs the `mcp` package. Exit codes: 0 passed, 1 failed, 77 skipped (no executable, a build without
the editor, no `mcp`).
"""

import argparse
import contextlib
import importlib.util
import json
import os
import sys
from pathlib import Path
from typing import Any

sys.path.insert(0, str(Path(__file__).resolve().parent))

from headless_check import (  # noqa: E402
    CLIENT_NAME,
    EDITOR_DIR_VARIABLE,
    EXIT_FAILED,
    EXIT_PASSED,
    EXIT_SKIPPED,
    FAKE_CLAUDE,
    FAKE_CLAUDE_REPLY,
    FAKE_CLAUDE_USAGE,
    MESSAGE,
    NODE_NAME,
    TOOL_DONE,
    CheckFailed,
    ControlError,
    GameSession,
    SessionError,
    check,
    committed_history,
    node_paths,
    say,
    send_and_wait,
    start_editor,
    temporary_editor_directory,
    wait_until,
)

SETTINGS_FILE = "agent.json"
CHAT_WINDOW = "Chat###AgentChat"
STEPS = [["scene_add_node", {"name": NODE_NAME}], ["scene_tree", {}]]
CONNECT_TIMEOUT_S = 15.0
# The menu opens a frame after the click, and the panel draws what Start changed a frame after that
UI_TIMEOUT_S = 15.0


def click(session: GameSession, text: str, window: str | None = None) -> None:
    """Clicks the one visible item that says `text`; a label may start with the glyph of an icon and end in `###` and an id."""

    def found() -> list[dict[str, Any]]:
        session.call("step", {"frames": 1})
        matches = session.imgui_find(label_contains=text, window=window, kind="item", visible_only=True)["matches"]
        shown = [(match, match["label"].split("###")[0]) for match in matches]
        return [match for match, label in shown if label == text or label.endswith(f" {text}")]

    matches = wait_until(found, UI_TIMEOUT_S, f"the item {text!r}")
    check(len(matches) == 1, f"several items say {text!r}: {matches}")
    session.imgui_click(x=matches[0]["x"] + matches[0]["width"] / 2, y=matches[0]["y"] + matches[0]["height"] / 2)


def start_agent(session: GameSession) -> None:
    click(session, "View")
    click(session, "Agent Chat")
    click(session, "Start the agent", CHAT_WINDOW)

    def connected() -> bool:
        session.call("step", {"frames": 1})
        service = session.call("agentchat_state")["service"]
        check(service["state"] != "not_configured", f"the agent is not configured: {service}")
        return service["connected"]

    wait_until(connected, CONNECT_TIMEOUT_S, "Start to connect the agent")
    say("start: the MCP server is on and the agent is connected")


def run_turn(session: GameSession) -> None:
    check(NODE_NAME not in node_paths(session), f"the scene has {NODE_NAME} before the turn")
    state = send_and_wait(session)
    reply = state["messages"][1]
    check(reply["text"] == FAKE_CLAUDE_REPLY, f"the reply is {reply['text']!r}, expected {FAKE_CLAUDE_REPLY!r}")
    tools = reply["tools"]
    check(len(tools) == len(STEPS) and all(tool["state"] == TOOL_DONE for tool in tools), f"the tool rows are {tools}, expected {len(STEPS)} {TOOL_DONE}")
    check(state["turn"].get("usage") == FAKE_CLAUDE_USAGE, f"the turn's usage is {state['turn'].get('usage')}, expected {FAKE_CLAUDE_USAGE}")
    check(NODE_NAME in node_paths(session), f"the scene has no {NODE_NAME} after the turn: {node_paths(session)}")
    label = f"agent: {MESSAGE}"
    history = wait_until(lambda: committed_history(session), CONNECT_TIMEOUT_S, "the turn's group to be committed")
    steps = [(step["label"], step["author"]) for step in history["steps"]]
    check(steps == [(label, CLIENT_NAME)], f"the history is {history}, expected the one step {label!r} by {CLIENT_NAME}")
    say(f"turn: {NODE_NAME} is in the scene, one history step labelled {label!r} by {CLIENT_NAME}")


def revert_turn(session: GameSession) -> None:
    click(session, "Revert turn", CHAT_WINDOW)

    def gone() -> bool:
        session.call("step", {"frames": 1})
        return NODE_NAME not in node_paths(session)

    wait_until(gone, UI_TIMEOUT_S, "Revert turn to take the node away")
    say("revert: the node is gone")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", type=Path, required=True, help="a built game with the editor, e.g. build/macos-debug/bin/BagiStress")
    args = parser.parse_args(argv)
    exe = args.exe.expanduser().resolve()
    if not exe.is_file():
        say(f"SKIPPED: there is no executable at {exe}")
        return EXIT_SKIPPED
    if importlib.util.find_spec("mcp") is None:
        say("SKIPPED: the check needs the `mcp` package in this interpreter (.venv/bin/python)")
        return EXIT_SKIPPED

    session = GameSession()
    with temporary_editor_directory():
        settings = {"command": [sys.executable, str(FAKE_CLAUDE)]}
        (Path(os.environ[EDITOR_DIR_VARIABLE]) / SETTINGS_FILE).write_text(json.dumps(settings), encoding="utf-8")
        # The editor passes its environment on to the program it starts
        os.environ.update({"FAKE_CLAUDE_MODE": "mcp", "FAKE_CLAUDE_STEPS": json.dumps(STEPS)})
        try:
            if not start_editor(session, exe):
                say("SKIPPED: this build has no editor")
                session.close()
                return EXIT_SKIPPED
            start_agent(session)
            run_turn(session)
            revert_turn(session)
            errors = session.call("status")["log"]["errors"]
            check(errors == 0, f"the editor logged {errors} errors")
            session.quit()
            problems = session.log_problems()
            check(not problems, "the editor's log has problem lines:\n" + "\n".join(problems[:10]))
        except (CheckFailed, SessionError, ControlError) as error:
            say(f"FAILED: {error}")
            with contextlib.suppress(SessionError):
                say("--- editor log (tail) ---\n" + session.game_log())
            return EXIT_FAILED
        finally:
            session.close()
    say("PASSED")
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
