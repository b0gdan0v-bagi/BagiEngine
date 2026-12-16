"""Checks that a model makes a small game mechanic work through the Chat agent's tools alone, judged by the check's own control calls.

    python tools/agentchat/mechanic_check.py --exe build/macos-debug/bin/BagiDemo [--live [--model NAME]]

Each task has a headless editor of its own on a throw-away BAGI_EDITOR_DIR and content overlay (no file of the checkout is written), with the real bridge and the
real tool server, started and waited for as headless_check.py does. The task is one chat message that names the node and the script. What the model says is not
read: the script has to be a file of the overlay and the one the node runs, content_validate has to find no error, and in a Play the node has to move as asked
with no script error.

By default the `claude` program is tests/fake_claude.py (mode `mcp`) with reference solutions as its steps, which proves the chain and the tasks with no account;
every Luau block of the script guide (bagi_scripts.GUIDE_FILE) also has to compile through script_write. `--live` runs the real `claude` program (command and budget of local.json) on the
account it is logged in to, and prints per task pass or fail and the tools the model called: only the owner runs it.
Exit codes: 0 passed, 1 failed, 77 skipped (no executable, a build without the editor, no `mcp`; with --live no `claude` program).
"""

import argparse
import contextlib
import importlib.util
import re
import shutil
import subprocess
import sys
import tempfile
from collections.abc import Callable, Iterator
from dataclasses import dataclass
from pathlib import Path
from typing import Any

AGENTCHAT_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(AGENTCHAT_DIR))

# By path: tools/artgen has a module of the same name, and one process may run the tests of both
_spec = importlib.util.spec_from_file_location("agentchat_headless_check", AGENTCHAT_DIR / "headless_check.py")
headless = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(headless)

import agentchat_settings  # noqa: E402
from agentchat_scripts import MAX_TREE_NODES, SCRIPT_COMPONENT  # noqa: E402
from agentchat_tools import TOOL_PREFIX  # noqa: E402
from bagi_control_client import ControlError  # noqa: E402
from bagi_scripts import GUIDE_FILE  # noqa: E402
from bagi_session import GameSession, SessionError  # noqa: E402

FAILURES = (headless.CheckFailed, SessionError, ControlError)
# A real model reads, writes and tries for minutes; the fake one only has to get through its steps on a busy machine
LIVE_TURN_TIMEOUT_S = 600.0
FAKE_TURN_TIMEOUT_S = 60.0
# The editor's kMaxToolsPerMessage: a message of the transcript keeps no more tool rows
MAX_TOOL_ROWS = 64
DOCS_TOOL = "game_docs"
TRANSFORM = "TransformComponent"
LUA_BLOCK = re.compile(r"^```lua\n(.*?)^```", re.MULTILINE | re.DOTALL)

CATALOG_FLAG = "--catalog"

# The button of the demo's panel (tools/demo/config/SceneConfig.xml)
BUTTON = "Burst"
CLICKS = 2
STEP_PER_CLICK = 10.0
SPEED_PER_SECOND = 60.0
# Frames of the manual clock, 1/60 s each
FRAMES_PER_SECOND = 60
SETTLE_FRAMES = 2
CLICK_FRAMES = 2
IDLE_FRAMES = 30
RUN_FRAMES = 2
CLICK_TOLERANCE = 0.01
# A frame of the second more or less is the script's choice of hook, not a wrong speed
SPEED_TOLERANCE = 1.5

CLICK_SOLUTION = """\
local StepMarker = { step = 10 }

function StepMarker:start()
    self.place = self:component("TransformComponent")
    self:on("ActionEvent", self.onAction)
end

function StepMarker:onAction(event)
    if event.action == "DemoBurst" then
        self.place.x += self.step
    end
end

return StepMarker
"""

SPEED_SOLUTION = """\
local Runner = { speed = 60 }

function Runner:start()
    self.place = self:component("TransformComponent")
end

function Runner:update(dt)
    self.place.x += self.speed * dt
end

return Runner
"""


class NoEditor(Exception):
    """The build has no editor, so there is nothing to check."""


def x_of(session: GameSession, node: int) -> float:
    return session.call("scene_get", {"node": node, "component": TRANSFORM, "path": "x"})["value"]


def moved_by_clicks(session: GameSession, node: int) -> float:
    """How far the clicks move the node, which has to stand still without one."""
    start = x_of(session, node)
    session.call("step", {"frames": IDLE_FRAMES})
    idle = x_of(session, node)
    headless.check(abs(idle - start) <= CLICK_TOLERANCE, f"the node moved by {idle - start:g} with no click")
    for _ in range(CLICKS):
        session.call("ui_click", {"name": BUTTON})
        session.call("step", {"frames": CLICK_FRAMES})
    return x_of(session, node) - idle


def moved_in_a_second(session: GameSession, node: int) -> float:
    start = x_of(session, node)
    session.call("step", {"frames": FRAMES_PER_SECOND})
    return x_of(session, node) - start


@dataclass(frozen=True)
class Task:
    node: str
    script: str
    message: str
    solution: str  # what the fake `claude` writes
    clicks: tuple[str, ...]  # what its own check run presses
    moved: Callable[[GameSession, int], float]  # in a Play: how far the node went along x
    distance: float
    tolerance: float


def _message(node: str, script: str, behaviour: str) -> str:
    return (f"Add a node called {node} under the scene's root, with a TransformComponent. Write a Luau script at {script} and attach it to that node: "
            f"{behaviour}. Check that it works.")


TASKS = (
    Task(
        node="StepMarker",
        script="assets/scripts/step_marker.luau",
        message=_message("StepMarker", "assets/scripts/step_marker.luau",
                         f"each click of the {BUTTON} button has to move the node {STEP_PER_CLICK:g} units to the right, and nothing else may move it"),
        solution=CLICK_SOLUTION,
        clicks=(BUTTON,),
        moved=moved_by_clicks,
        distance=STEP_PER_CLICK * CLICKS,
        tolerance=CLICK_TOLERANCE,
    ),
    Task(
        node="Runner",
        script="assets/scripts/runner.luau",
        message=_message("Runner", "assets/scripts/runner.luau", f"the node has to move to the right at {SPEED_PER_SECOND:g} units per second"),
        solution=SPEED_SOLUTION,
        clicks=(),
        moved=moved_in_a_second,
        distance=SPEED_PER_SECOND,
        tolerance=SPEED_TOLERANCE,
    ),
)


def reference_steps(task: Task) -> list[list[Any]]:
    """The tool calls of the fake `claude` for a task."""
    return [
        ["script_guide", {}],
        ["scene_add_node", {"name": task.node}],
        ["scene_add_component", {"node": task.node, "type": TRANSFORM}],
        ["script_write", {"path": task.script, "text": task.solution}],
        ["scene_add_component", {"node": task.node, "type": SCRIPT_COMPONENT}],
        ["scene_set", {"node": task.node, "component": SCRIPT_COMPONENT, "path": "script", "value": task.script}],
        ["script_run", {"frames": RUN_FRAMES, "clicks": list(task.clicks)}],
        ["content_validate", {}],
    ]


@contextlib.contextmanager
def editor(exe: Path) -> Iterator[tuple[GameSession, int, Path]]:
    """A fresh editor: its session, its control port and a temp folder, whose `overlay` takes every write of the content."""
    session = GameSession()
    with headless.temporary_editor_directory(), tempfile.TemporaryDirectory() as folder:
        try:
            # BagiDemo opens on the showcase; the tasks are set on the scene of the components, the catalog
            description = headless.start_editor(session, exe, content_overlay=str(Path(folder) / "overlay"), extra=[CATALOG_FLAG])
            if not description:
                raise NoEditor()
            yield session, description["port"], Path(folder)
        finally:
            session.close()


def check_guide_blocks(exe: Path) -> None:
    """Every Luau block of the guide the agent reads compiles in the engine."""
    blocks = LUA_BLOCK.findall(GUIDE_FILE.read_text(encoding="utf-8"))
    headless.check(blocks, f"{GUIDE_FILE.name} has no lua block")
    with editor(exe) as (session, _, _):
        for number, text in enumerate(blocks, 1):
            error = session.call("script_write", {"path": f"assets/scripts/guide_{number}.luau", "text": text}).get("error")
            headless.check(not error, f"the lua block {number} of {GUIDE_FILE.name} does not compile: {error}")
    headless.say(f"guide: {len(blocks)} lua blocks of {GUIDE_FILE.name} compile")


def judge(session: GameSession, task: Task, overlay: Path) -> str:
    """Whether the scene now does what the task asked; the text says what was seen."""
    headless.check((overlay / task.script).is_file(), f"there is no {task.script} in the content overlay")
    nodes = [node for node in session.call("scene_tree", {"limit": MAX_TREE_NODES})["nodes"] if node["path"].rsplit("/", 1)[-1] == task.node]
    headless.check(len(nodes) == 1, f"the scene has {len(nodes)} nodes called {task.node}")
    node = nodes[0]["id"]
    component = {"node": node, "component": SCRIPT_COMPONENT}
    script = session.call("scene_get", component)["fields"].get("script")
    headless.check(script == task.script, f"{task.node} runs {script!r}, not {task.script}")
    validation = session.call("content_validate")
    headless.check(validation["errors"] == 0, f"content_validate finds {validation['errors']} errors: {validation['findings']}")
    session.call("play")
    try:
        session.call("step", {"frames": SETTLE_FRAMES})
        moved = task.moved(session, node)
        # Before the distance: a script that failed is the reason it is short. The Stop takes the error back
        error = session.call("scene_get", component)["fields"].get("error")
        headless.check(not error, f"the script failed while it ran: {error}")
    finally:
        with contextlib.suppress(SessionError, ControlError):
            session.call("stop")
    headless.check(abs(moved - task.distance) <= task.tolerance, f"{task.node} moved by {moved:g}, expected {task.distance:g}")
    return f"{task.node} moved by {moved:g}"


def report_turn(session: GameSession) -> None:
    """The tools the turn called and what it used, also of a turn that failed."""
    with contextlib.suppress(SessionError, ControlError):
        state = session.call("agentchat_state")
        names = [tool["name"].removeprefix(TOOL_PREFIX) for message in state["messages"] if message["role"] == headless.ROLE_ASSISTANT for tool in message["tools"]]
        headless.say(f"tools ({len(names)}): {', '.join(names) or 'none'}")
        if DOCS_TOOL in names:
            headless.say(f"note: {DOCS_TOOL} was called, so this was not done from the guide alone")
        if len(names) >= MAX_TOOL_ROWS:
            headless.say("note: the transcript keeps no more tool rows, later calls are not listed")
        if state["turn"].get("usage"):
            headless.say(f"usage: {state['turn']['usage']}")


def check_fake_turn(session: GameSession, state: dict[str, Any], steps: list[list[Any]]) -> None:
    """The reference run is the chain's proof, so nothing in it may be refused or logged as an error."""
    tools = state["messages"][1]["tools"]
    refused = [tool for tool in tools if tool["state"] != headless.TOOL_DONE]
    headless.check(len(tools) == len(steps) and not refused, f"expected {len(steps)} tool calls done, the failed ones are {refused}, {len(tools)} rows in all")
    errors = session.call("status")["log"]["errors"]
    headless.check(errors == 0, f"the editor logged {errors} errors")


def end_bridge(bridge: subprocess.Popen) -> None:
    """The bridge of an editor that is gone cancels its run, which ends the model's program, and exits; only a stuck one is killed."""
    try:
        bridge.wait(headless.BRIDGE_EXIT_TIMEOUT_S)
    except subprocess.TimeoutExpired:
        bridge.kill()
        bridge.wait()


def run_task(exe: Path, task: Task, claude_code: dict[str, Any] | None) -> bool:
    """One task in an editor of its own; `claude_code` is the settings block of a live run, None for the fake `claude`."""
    live = claude_code is not None
    steps = [] if live else reference_steps(task)
    bridge: subprocess.Popen | None = None
    headless.say(f"--- task {task.node}: {task.message}")
    try:
        with editor(exe) as (session, port, scratch):
            bridge_log = scratch / "bridge.log"
            try:
                settings = headless.write_settings(scratch / "settings.json", claude_code)
                bridge = headless.start_bridge(port, bridge_log, "claude_code", settings, steps)
                headless.wait_for_service(session, bridge)
                try:
                    state = headless.send_and_wait(session, task.message, LIVE_TURN_TIMEOUT_S if live else FAKE_TURN_TIMEOUT_S)
                finally:
                    report_turn(session)
                # The tool server commits the turn's group after the model's program closed its input
                headless.wait_until(lambda: headless.committed_history(session), headless.COMMIT_TIMEOUT_S, "the turn's edit group to be committed")
                if not live:
                    check_fake_turn(session, state, steps)
                seen = judge(session, task, scratch / "overlay")
                headless.end_processes(session, bridge)
            except FAILURES:
                if bridge is not None:
                    headless.say("--- bridge log (tail) ---\n" + bridge_log.read_text(errors="replace")[-2000:])
                with contextlib.suppress(SessionError):
                    headless.say("--- editor log (tail) ---\n" + session.game_log())
                raise
    except FAILURES as error:
        headless.say(f"FAIL {task.node}: {error}")
        return False
    finally:
        if bridge is not None:
            end_bridge(bridge)
    headless.say(f"PASS {task.node}: {seen}")
    return True


def live_settings(model: str | None) -> dict[str, Any]:
    """The `claude_code` block of this machine's local.json, with `--model` over its model."""
    block = agentchat_settings.load_settings(log=headless.say).claude_code
    return {"command": list(block.command), "model": model or block.model, "maxBudgetUsd": block.max_budget_usd}


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", type=Path, required=True, help="BagiDemo with the editor, e.g. build/macos-debug/bin/BagiDemo")
    parser.add_argument("--live", action="store_true", help="the real `claude` program on the account it is logged in to (the owner's step)")
    parser.add_argument("--model", help="the model of a --live run (default: the one of local.json, else the program's)")
    args = parser.parse_args(argv)
    if args.model and not args.live:
        parser.error("--model needs --live")
    exe = args.exe.expanduser().resolve()
    if not exe.is_file():
        headless.say(f"SKIPPED: there is no executable at {exe}")
        return headless.EXIT_SKIPPED
    if importlib.util.find_spec("mcp") is None:
        headless.say(f"SKIPPED: {headless.SKIP_NO_MCP}")
        return headless.EXIT_SKIPPED
    claude_code = None
    if args.live:
        try:
            claude_code = live_settings(args.model)
        except agentchat_settings.SettingsError as error:
            headless.say(f"FAILED: {error}")
            return headless.EXIT_FAILED
        if shutil.which(claude_code["command"][0]) is None:
            headless.say(f"SKIPPED: there is no program '{claude_code['command'][0]}'")
            return headless.EXIT_SKIPPED

    passed = True
    try:
        if not args.live:
            try:
                check_guide_blocks(exe)
            except FAILURES as error:
                headless.say(f"FAIL guide: {error}")
                passed = False
        for task in TASKS:
            passed = run_task(exe, task, claude_code) and passed
    except NoEditor:
        headless.say("SKIPPED: this build has no editor")
        return headless.EXIT_SKIPPED
    headless.say("PASSED" if passed else "FAILED")
    return headless.EXIT_PASSED if passed else headless.EXIT_FAILED


if __name__ == "__main__":
    sys.exit(main())
