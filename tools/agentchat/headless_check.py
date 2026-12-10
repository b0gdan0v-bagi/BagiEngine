"""Runs the agent chat end to end in a headless editor, with the real bridge on the fake backend, and fails when any step does not hold.

    python tools/agentchat/headless_check.py build/macos-debug/bin/BagiStress

The editor starts as the skill `/artgen` starts it (`--editor --headless --manual-clock --control` on a free port, a throw-away
BAGI_EDITOR_DIR), the bridge as `agentchat_bridge.py --backend fake --exit-with-editor`. Then: the bridge connects, a message is sent, the
whole echoed reply, its tool row and the end of the turn are in the transcript, Clear empties it, and the editor quits and takes the bridge
with it, with no `step` call: the frame counter stays at 0. Exit codes: 0 passed, 1 failed, 77 skipped (no executable, or a build without
the editor).
"""

import argparse
import contextlib
import os
import subprocess
import sys
import tempfile
import time
from collections.abc import Callable, Iterator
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


def start_editor(session: GameSession, exe: Path) -> dict[str, Any]:
    """The editor of the check; answers `{port, status, ...}`. `{}` when the build has no editor (`--editor` left it in the Game mode)."""
    description = session.launch(str(exe), editor=True)
    status = description["status"]
    if status["runMode"] != RUN_MODE_EDITOR:
        return {}
    check(status["window"]["headless"] is True, f"the editor is not headless: {status['window']}")
    state = session.call("agentchat_state")
    check(state["service"]["connected"] is False and state["messages"] == [], f"a fresh editor's agentchat_state is not empty: {state}")
    say(f"editor: {status['runMode']}, headless, control port {description['port']}, agentchat_state answers at frame {status.get('frame')}")
    return description


def start_bridge(port: int, log_path: Path) -> subprocess.Popen:
    """The bridge as the editor's panel will start it: the fake backend, gone with the editor."""
    log = open(log_path, "wb")
    command = [sys.executable, str(BRIDGE_SCRIPT), "--port", str(port), "--backend", "fake", "--exit-with-editor"]
    try:
        return subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT)
    finally:
        log.close()


def wait_for_service(session: GameSession, bridge: subprocess.Popen) -> None:
    def ready() -> bool:
        check(bridge.poll() is None, f"the bridge exited with code {bridge.returncode} before it connected")
        service = session.call("agentchat_state")["service"]
        return service["connected"] and service["state"] == SERVICE_STATE_READY

    wait_until(ready, CONNECT_TIMEOUT_S, "the bridge to connect, ready")
    say("bridge: connected, ready")


def run_turn(session: GameSession) -> None:
    sent = session.call("agentchat_send", {"text": MESSAGE})
    check(sent["serviceConnected"] is True, f"agentchat_send says the sidecar is not connected: {sent}")

    def finished() -> dict[str, Any] | None:
        state = session.call("agentchat_state")
        check(state["turn"]["state"] not in ("Failed", "Cancelled"), f"the turn ended {state['turn']['state']}: {state['turn'].get('error')}")
        return state if state["turn"]["state"] == TURN_DONE else None

    state = wait_until(finished, TURN_TIMEOUT_S, "the turn to be Done")
    messages = state["messages"]
    check([message["role"] for message in messages] == [ROLE_USER, ROLE_ASSISTANT], f"the transcript is not a user and an assistant message: {messages}")
    check(messages[0]["text"] == MESSAGE, f"the user's message is {messages[0]['text']!r}")
    check(messages[1]["text"] == MESSAGE, f"the reply is {messages[1]['text']!r}, expected the echo of the text")
    tools = messages[1]["tools"]
    check(len(tools) == 1 and tools[0]["state"] == TOOL_DONE, f"the assistant's message has the tool rows {tools}, expected one {TOOL_DONE}")
    say(f"turn: the reply of {len(MESSAGE)} characters came back with one tool call, done")


def run_flow(session: GameSession, bridge: subprocess.Popen) -> None:
    wait_for_service(session, bridge)
    run_turn(session)
    session.call("agentchat_clear")
    check(session.call("agentchat_state")["messages"] == [], "Clear left messages in the transcript")
    say("clear: the transcript is empty")
    status = session.call("status")
    check(status["frame"] == 0, f"the flow needed frames: the frame counter is {status['frame']}")
    say("frames: none needed, counter at 0")
    check(status["log"]["errors"] == 0, f"the editor logged {status['log']['errors']} errors")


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
    args = parser.parse_args(argv)
    exe = args.exe.expanduser().resolve()
    if not exe.is_file():
        say(f"SKIPPED: there is no executable at {exe}")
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
            bridge = start_bridge(description["port"], bridge_log)
            run_flow(session, bridge)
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
