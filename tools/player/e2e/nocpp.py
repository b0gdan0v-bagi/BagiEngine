"""The person's hands in the end-to-end check "a person without C++ makes a small game with their own agent" (tools/player/e2e/CLAUDE.md).

    python tools/player/e2e/nocpp.py start --out DIR (--exe build/macos-debug/bin/BagiPlayer | --app BagiEngine.app)
                                           [--template empty] [--model sonnet] [--max-budget-usd 5] [--agent-command PROGRAM ARG...]
    python tools/player/e2e/nocpp.py say --out DIR "make me a snake game" [--timeout SECONDS]
    python tools/player/e2e/nocpp.py play|stop|log|save|finish --out DIR
    python tools/player/e2e/nocpp.py click --out DIR ELEMENT
    python tools/player/e2e/nocpp.py step --out DIR FRAMES [--dt SECONDS]
    python tools/player/e2e/nocpp.py shot --out DIR NAME [--window]
    python tools/player/e2e/nocpp.py judge --out DIR
    python tools/player/e2e/nocpp.py run --maker reference (--exe ... | --app ...) [--out DIR]

Each command is a process of its own over one running app: `start` leaves the app running and `finish` stops it. `judge` starts the program
anew on what was saved. `run` is the whole check in one process, with the scripted maker in place of a model. DIR is new or empty and outside
every git work tree. Exit codes: 0 the step held, 1 it broke, 77 skipped (no macOS, window session, executable, app or `mcp` package, a
build without the editor).
"""

from __future__ import annotations

import argparse
import base64
import contextlib
import importlib.util
import json
import os
import re
import signal
import subprocess
import sys
import tempfile
import time
import xml.etree.ElementTree as ElementTree
from collections.abc import Callable, Iterator
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Any

ENGINE_DIR = Path(os.environ["BAGI_ENGINE_DIR"]) if "BAGI_ENGINE_DIR" in os.environ else Path(__file__).resolve().parents[3]
for _folder in ("player/tests", "agentchat", "control", "control/tests", "export", "shots"):
    sys.path.insert(0, str(ENGINE_DIR / "tools" / _folder))

import app_smoke  # noqa: E402
import package_app  # noqa: E402
import package_desktop  # noqa: E402
import player_smoke  # noqa: E402
import runner_check  # noqa: E402
from bagi_control_client import ControlError  # noqa: E402
from bagi_session import GameSession, SessionError  # noqa: E402
from game_process import free_port, log_tail  # noqa: E402
from headless_check import FAKE_CLAUDE  # noqa: E402
from png_ops import inside_git_work_tree  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED  # noqa: E402

SESSION_FILE = "session.json"
STEPS_FILE = "steps.json"
REPORT_FILE = "report.md"
TRANSCRIPT_FILE = "transcript.md"
PROJECT_FOLDER = "project"
SHOTS_FOLDER = "shots"
EDITOR_FOLDER = "editor"  # BAGI_EDITOR_DIR of `friend_environment`
APP_LOG = "app.log"
NEW_GAME_LOG = "new-game.log"
AGENT_SETTINGS = "agent.json"
RELEASE_ANSWER_FILE = "latest.json"
# Older than any engine, so the app says nothing about an update and asks no real server
RELEASE_ANSWER = {"version": "0.0.0", "url": "https://example.invalid/releases/latest"}
# The PATH macOS gives an app opened by a double click. An empty one would keep a person's agent from the system tools it signs in with
DOUBLE_CLICK_PATH = "/usr/bin:/bin:/usr/sbin:/sbin"
AGENT_CONFIG_VARIABLE = "CLAUDE_CONFIG_DIR"  # where a person who moved it keeps their login
FAKE_AGENT_PREFIX = "FAKE_CLAUDE_"  # how a scripted stand-in (tools/agentchat/tests/fake_claude.py) is told what to do
IDLE_EXIT_SECONDS = 4 * 60 * 60  # nothing is connected between two commands, and a person thinks
STARTUP_TIMEOUT_SECONDS = 60.0
QUIT_TIMEOUT_SECONDS = 15.0
TURN_TIMEOUT_SECONDS = 1800.0
TURN_POLL_SECONDS = 0.5
TURN_ENDS = ("Done", "Failed", "Cancelled")
FRAMES_AFTER_INPUT = 2
SHOT_SIZE = 1280
SHOT_NAME = re.compile(r"[A-Za-z0-9_-]+")
LOG_LINES_SHOWN = 40
REPORT_MESSAGE_LIMIT = 300
JUDGE_FOLDER = "judge"  # the per-user folders and the logs of the judge's own programs
MANIFEST = "project.xml"
# What a project folder holds; a file manager's file is no part of anybody's game
CONTENT_ENTRIES = (MANIFEST, "config", "assets", ".bagi-backup", ".DS_Store")
# What a program is written in or built to, Luau aside
CODE_SUFFIXES = frozenset((".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl", ".m", ".mm", ".swift", ".rs", ".cs", ".java", ".go",
                           ".py", ".js", ".ts", ".lua", ".sh", ".command", ".bat", ".cmd", ".ps1", ".cmake", ".slang", ".metal", ".hlsl", ".glsl",
                           ".o", ".a", ".so", ".dylib", ".dll", ".exe"))
PLAY_SECONDS = 4
FRAMES_PER_SECOND = 60
MAKERS = ("reference",)
REFERENCE_STEPS = Path(__file__).with_name("reference_snake.json")
REFERENCE_SCRIPT = Path(__file__).with_name("reference_snake.luau")  # the text of the `script_write` step, kept readable
REFERENCE_REQUEST = "Make me a snake game with buttons for the four directions."
REFERENCE_BUTTON = "Up"
REFERENCE_TURN_TIMEOUT_SECONDS = 120.0  # a script has nothing to think about


class StepFailed(Exception):
    """A step of the check broke; the message says what a person would have seen."""


@dataclass(frozen=True)
class App:
    """The app of the session, as `session.json` keeps it between the commands."""

    pid: int
    port: int
    executable: str
    start_folder: str  # the working folder a double click gives the program
    project: str
    log: str


# --- the ledger ---

def write_json(path: Path, value: Any) -> None:
    partial = path.with_name(path.name + ".partial")
    partial.write_text(json.dumps(value, indent=2), encoding="utf-8")
    partial.replace(path)


def read_steps(out: Path) -> list[dict[str, Any]]:
    path = out / STEPS_FILE
    return json.loads(path.read_text(encoding="utf-8")) if path.is_file() else []


def record(out: Path, step: str, ok: bool, message: str) -> None:
    write_json(out / STEPS_FILE, [*read_steps(out), {"step": step, "ok": ok, "message": message}])


def write_report(out: Path) -> bool:
    """Writes `report.md`; True when some step broke."""
    steps = read_steps(out)
    broken = next(((number, step) for number, step in enumerate(steps, 1) if not step["ok"]), None)

    def one_line(message: str) -> str:
        return " ".join(message.split())[:REPORT_MESSAGE_LIMIT]

    lines = ["# A person without C++, end to end", ""]
    if broken is None:
        lines.append("Every step held.")
    else:
        lines.append(f"**It broke at step {broken[0]}, `{broken[1]['step']}`:** {one_line(broken[1]['message'])}")
    lines.append("")
    lines += [f"{number}. {'ok' if step['ok'] else 'BROKE'} `{step['step']}`: {one_line(step['message'])}" for number, step in enumerate(steps, 1)]
    (out / REPORT_FILE).write_text("\n".join(lines) + "\n", encoding="utf-8")
    return broken is not None


def run_step(out: Path, step: str, action: Callable[[], str]) -> int:
    """Runs one command's action and puts how it went into the ledger."""
    try:
        message = action()
    except app_smoke.Skipped as reason:
        record(out, step, False, f"skipped: {reason}")
        print(f"SKIPPED: {reason}")
        return EXIT_SKIPPED
    except KeyboardInterrupt:
        record(out, step, False, "interrupted")
        raise
    except Exception as error:  # whatever stopped the person is what the report has to say
        message = str(error) or type(error).__name__
        record(out, step, False, message)
        print(f"FAILED {step}: {message}")
        return EXIT_FAILED
    record(out, step, True, message)
    print(f"OK {step}: {message}")
    return EXIT_PASSED


# --- the app ---

def write_session(out: Path, app: App) -> None:
    write_json(out / SESSION_FILE, asdict(app))


def read_session(out: Path) -> App:
    path = out / SESSION_FILE
    if not path.is_file():
        raise StepFailed("there is no app: start did not get as far as running it on a project")
    return App(**json.loads(path.read_text(encoding="utf-8")))


def is_running(app: App) -> bool:
    """Whether the process of the session still runs; a pid the system has since given to another program does not count."""
    result = subprocess.run(["/bin/ps", "-ww", "-o", "stat=,command=", "-p", str(app.pid)], capture_output=True, text=True)
    state, _, command = result.stdout.strip().partition(" ")
    return not state.startswith("Z") and app.executable in command and f"--control-port={app.port}" in command


def end_of_log(app: App) -> str:
    """For a message about an app that is gone: the file first, since the report cuts a long message."""
    return f"the end of {app.log}:\n{log_tail(Path(app.log))}"


def launch(executable: str, start_folder: str, log: Path, project: str, game: bool = False) -> tuple[subprocess.Popen, App]:
    """Starts the program where a double click starts it, in a session of its own, so it outlives this command: the editor, or the game."""
    port = free_port()
    command = [executable, "--control", f"--control-port={port}", "--headless", "--manual-clock", f"--idle-exit={IDLE_EXIT_SECONDS}"]
    if project:
        command.append(f"--project={project}")
    if game:
        command.append("--game")
    with open(log, "wb") as output:
        process = subprocess.Popen(command, cwd=start_folder, stdin=subprocess.DEVNULL, stdout=output, stderr=subprocess.STDOUT,
                                   start_new_session=True)
    return process, App(process.pid, port, executable, start_folder, project, str(log))


def connect_when_up(app: App, process: subprocess.Popen) -> GameSession:
    deadline = time.monotonic() + STARTUP_TIMEOUT_SECONDS
    while True:
        if process.poll() is not None:
            raise StepFailed(f"the app exited with code {process.returncode}; {end_of_log(app)}")
        session = GameSession()
        try:
            session.connect(port=app.port)
            return session
        except SessionError as error:
            if time.monotonic() >= deadline:
                raise StepFailed(f"{error}; {end_of_log(app)}") from error
        time.sleep(0.1)


@contextlib.contextmanager
def running(executable: str, start_folder: str, log: Path, project: str, game: bool = False) -> Iterator[GameSession]:
    """A program of one command's own: it quits when the block ends well and is killed otherwise."""
    process, app = launch(executable, start_folder, log, project, game)
    try:
        with contextlib.closing(connect_when_up(app, process)) as session:
            yield session
            session.call("quit")
        process.wait(QUIT_TIMEOUT_SECONDS)
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()


@contextlib.contextmanager
def attached(app: App) -> Iterator[GameSession]:
    """A connection to the session's app for one command, never to another program that got its port since."""
    if not is_running(app):
        raise StepFailed(f"the app is no longer running; {end_of_log(app)}")
    session = GameSession()
    session.connect(port=app.port)
    try:
        yield session
    finally:
        session.close()


# --- start ---

def package_of(args: argparse.Namespace, out: Path) -> app_smoke.Package:
    """A package in `out`: made from the build of `--exe`, or a copy of `--app`, which is never written."""
    answer = out / RELEASE_ANSWER_FILE
    write_json(answer, RELEASE_ANSWER)
    if args.app:
        return app_smoke.copy_package(args.app, out, answer.as_uri())
    return app_smoke.make_package(args.exe, out, answer.as_uri(), flat=False)


def template_label(package: app_smoke.Package, template: str) -> str:
    """What the New game dialog calls the template: the name in its manifest."""
    templates = package.content / package_desktop.GAME_FOLDER / package_app.TEMPLATES_FOLDER
    manifest = templates / template / MANIFEST
    if not manifest.is_file():
        raise StepFailed(f"the app has no template {template!r}; it has {sorted(path.name for path in templates.iterdir())}")
    return ElementTree.parse(manifest).getroot().get("name", "")


def person_environment(out: Path, scripted_agent: bool) -> None:
    """Leaves this process, whose environment the app takes, with what a person's Mac gives it and with their agent's login."""
    kept = {name: value for name, value in os.environ.items()
            if name == AGENT_CONFIG_VARIABLE or (scripted_agent and name.startswith(FAKE_AGENT_PREFIX))}
    app_smoke.friend_environment(out)
    os.environ.update(kept)
    os.environ["PATH"] = DOUBLE_CLICK_PATH


def agent_settings(args: argparse.Namespace) -> dict[str, Any]:
    """`agent.json` of the editor's user folder; without a command the app looks for the person's own `claude`."""
    settings: dict[str, Any] = {"model": args.model, "maxBudgetUsd": args.max_budget_usd}
    if args.agent_command:
        settings["command"] = args.agent_command
    return settings


def make_project(package: app_smoke.Package, out: Path, project: Path, label: str) -> None:
    """File > New game... in the app started with no project, as a person's first run."""
    with running(str(package.executable), str(package.start_folder), out / NEW_GAME_LOG, "") as session:
        if session.call("status")["runMode"] != app_smoke.EDITOR_RUN_MODE:
            raise app_smoke.Skipped("this build has no editor")
        session.call("step", {"frames": FRAMES_AFTER_INPUT})
        player_smoke.new_game(session, project, label)


def start(args: argparse.Namespace, out: Path) -> str:
    package = package_of(args, out)
    label = template_label(package, args.template)
    person_environment(out, scripted_agent=bool(args.agent_command))
    (out / EDITOR_FOLDER).mkdir(exist_ok=True)
    write_json(out / EDITOR_FOLDER / AGENT_SETTINGS, agent_settings(args))
    project = out / PROJECT_FOLDER
    make_project(package, out, project, label)

    process, app = launch(str(package.executable), str(package.start_folder), out / APP_LOG, str(project))
    try:
        write_session(out, app)
        with contextlib.closing(connect_when_up(app, process)) as session:
            session.call("step", {"frames": FRAMES_AFTER_INPUT})
            runner_check.start_agent(session)
    except BaseException:
        process.kill()
        process.wait()
        raise
    return f"a new game from {label!r} in {project}, the Chat panel's agent started (pid {app.pid}, control port {app.port})"


def run_start(args: argparse.Namespace, out: Path) -> int:
    if inside_git_work_tree(out):
        print(f"FAILED: {out} is inside a git work tree: the run writes pictures, a transcript and a token, and those are never committed")
        return EXIT_FAILED
    if out.exists() and (not out.is_dir() or any(out.iterdir())):
        print(f"FAILED: {out} is not an empty folder: every run has its own")
        return EXIT_FAILED
    if sys.platform != "darwin":
        print("SKIPPED: a macOS app")
        return EXIT_SKIPPED
    if not app_smoke.has_window_session():
        print("SKIPPED: no window session")
        return EXIT_SKIPPED
    given = (args.app or args.exe).expanduser().resolve()
    if not given.exists():
        print(f"SKIPPED: there is no {given}")
        return EXIT_SKIPPED
    args.app, args.exe = (given, None) if args.app else (None, given)
    # The app runs the agent in a folder of its own, where a relative path means nothing. A link stays: a venv's python is one
    args.agent_command = [os.path.abspath(part) if os.path.exists(part) else part for part in args.agent_command or []]
    out.mkdir(parents=True, exist_ok=True)
    return run_step(out, "start", lambda: start(args, out))


# --- the person's commands ---

def usage_text(usage: dict[str, Any]) -> str:
    parts = []
    if "inputTokens" in usage:
        parts.append(f"{usage['inputTokens']} tokens in")
    if "outputTokens" in usage:
        parts.append(f"{usage['outputTokens']} out")
    if "costUsd" in usage:
        parts.append(f"${usage['costUsd']}")
    return ", ".join(parts)


def reply_text(state: dict[str, Any]) -> str:
    """What the Chat panel shows of the turn after the person's message."""
    messages = state["messages"]
    asked = max((index for index, message in enumerate(messages) if message["role"] == "user"), default=-1)
    turn = state["turn"]
    lines = [f"## The agent ({turn['state']})"]
    for message in messages[asked + 1:]:
        if message["text"]:
            lines += ["", message["text"]]
        if message["tools"]:
            lines.append("")
            lines += [f"- [{tool['state']}] {tool['name']} {tool.get('summary', '')}".rstrip() for tool in message["tools"]]
    if turn.get("usage"):
        lines += ["", f"Usage: {usage_text(turn['usage'])}"]
    if turn.get("error"):
        lines += ["", f"Error: {turn['error']}"]
    return "\n".join(lines) + "\n"


def wait_for_turn(session: GameSession, turn: int, timeout: float) -> dict[str, Any]:
    deadline = time.monotonic() + timeout
    while True:
        state = session.call("agentchat_state")
        if state["turn"]["id"] == turn and state["turn"]["state"] in TURN_ENDS:
            return state
        if time.monotonic() >= deadline:
            session.call("agentchat_stop")
            raise StepFailed(f"the turn did not end in {timeout:.0f} s; it was stopped")
        time.sleep(TURN_POLL_SECONDS)


def append_transcript(out: Path, text: str) -> None:
    with open(out / TRANSCRIPT_FILE, "a", encoding="utf-8") as transcript:
        transcript.write(text + "\n")


def say(session: GameSession, out: Path, args: argparse.Namespace) -> str:
    service = session.call("agentchat_state")["service"]
    if not service["connected"] or service["state"] == "not_configured":
        raise StepFailed(f"the agent cannot answer: {service.get('reason') or 'it is not connected'}")
    turn = session.call("agentchat_send", {"text": args.text})["turn"]
    append_transcript(out, f"## The person\n\n{args.text}\n")
    state = wait_for_turn(session, turn, args.timeout)
    reply = reply_text(state)
    append_transcript(out, reply)
    print(reply)
    if state["turn"]["state"] != "Done":
        raise StepFailed(f"the turn ended {state['turn']['state']}: {state['turn'].get('error') or 'no reason given'}")
    return f"the agent answered {args.text!r}"


def pressable(session: GameSession) -> list[str]:
    """The elements of the game's canvases a person can press, with their captions."""
    found: list[str] = []

    def walk(element: dict[str, Any]) -> None:
        if not element["visible"]:
            return
        if element["interactive"]:
            found.append(f"{element['name']} {element['text']!r}" if element.get("text") else element["name"])
        for child in element.get("children", []):
            walk(child)

    for canvas in session.call("ui_tree")["canvases"]:
        if canvas["visible"]:
            for element in canvas["elements"]:
                walk(element)
    return found


def on_screen(session: GameSession) -> str:
    return ", ".join(pressable(session)) or "nothing to press"


def switch_play(session: GameSession, method: str, wanted: str) -> None:
    session.call(method)
    session.call("step", {"frames": FRAMES_AFTER_INPUT})
    state = session.call("status")["playState"]
    if state != wanted:
        raise StepFailed(f"after {method} the editor is in {state}, not in {wanted}")


def play(session: GameSession, _out: Path, _args: argparse.Namespace) -> str:
    switch_play(session, "play", "Play")
    return f"the game plays; on screen: {on_screen(session)}"


def stop(session: GameSession, _out: Path, _args: argparse.Namespace) -> str:
    switch_play(session, "stop", "Edit")
    return "the game is stopped"


def click(session: GameSession, _out: Path, args: argparse.Namespace) -> str:
    answer = session.call("ui_click", {"name": args.element})
    session.call("step", {"frames": FRAMES_AFTER_INPUT})
    if answer["takenBy"] != "element":
        raise StepFailed(f"the press on {args.element} was taken by {answer['takenBy']!r}, not by the element")
    return f"pressed {args.element} (action {answer.get('action') or 'none'}); on screen: {on_screen(session)}"


def step(session: GameSession, _out: Path, args: argparse.Namespace) -> str:
    session.call("step", {"frames": args.frames} if args.dt is None else {"frames": args.frames, "dt": args.dt})
    return f"ran {args.frames} frames"


def shot(session: GameSession, out: Path, args: argparse.Namespace) -> str:
    if not SHOT_NAME.fullmatch(args.name):
        raise StepFailed(f"a picture's name is letters, digits, '_' and '-': {args.name!r}")
    answer = session.call("screenshot" if args.window else "viewport_screenshot", {"maxSize": SHOT_SIZE})
    path = out / SHOTS_FOLDER / f"{args.name}.png"
    path.parent.mkdir(exist_ok=True)
    path.write_bytes(base64.b64decode(answer["png_base64"]))
    return f"{path} ({answer['width']}x{answer['height']})"


def read_log(session: GameSession, _out: Path, _args: argparse.Namespace) -> str:
    scripts = session.call("script_log")["lines"]
    problems = session.call("log_since", {"mark": 0})["lines"]
    for title, lines in (("scripts", scripts), ("warnings and errors", problems)):
        print(f"--- {title} ({len(lines)}) ---")
        for line in lines[-LOG_LINES_SHOWN:]:
            print(f"[{line['level']}] {line['message']}")
    return f"{len(scripts)} lines of scripts, {len(problems)} warnings and errors"


def save(session: GameSession, _out: Path, _args: argparse.Namespace) -> str:
    """The Save of every panel that has something unsaved."""
    if session.call("status")["playState"] == "Play":
        raise StepFailed("the game is playing, and the editor saves only after Stop")
    files = [session.call("scene_save")["file"]]
    for document in session.call("editor_state")["documents"]:
        if document["dirty"] and document["kind"] != "scene":
            files.append(session.call("doc_save", {"document": document["id"]})["file"])
    left = [document["id"] for document in session.call("editor_state")["documents"] if document["dirty"]]
    if left:
        raise StepFailed(f"still unsaved after Save: {left}")
    return f"saved {', '.join(files)}"


# --- the verdict ---

def check_files(project: Path) -> None:
    """A game made without C++ is content and Luau scripts, nothing else."""
    if not (project / MANIFEST).is_file():
        raise StepFailed(f"{project} has no {MANIFEST}")
    strangers = [path.name for path in project.iterdir() if path.name not in CONTENT_ENTRIES]
    code = [path.relative_to(project).as_posix() for path in project.rglob("*")
            if path.suffix.lower() in CODE_SUFFIXES or path.name == "CMakeLists.txt"]
    if strangers or code:
        raise StepFailed(f"the project holds more than content: {', '.join(sorted(code or strangers))}")


def check_content(session: GameSession) -> int:
    """The number of warnings of a content check with no error; the session is an editor's."""
    session.call("step", {"frames": FRAMES_AFTER_INPUT})
    report = session.call("content_validate", {"cook": True})
    if not report["ok"]:
        found = [f"{finding['node']}: {finding['message']}" for finding in report["findings"] if finding["severity"] == "Error"]
        raise StepFailed(f"content_validate has errors ({report['errors']}): {'; '.join(found)}")
    return report["warnings"]


def play_alone(session: GameSession) -> str:
    """Lets the game run with nobody touching it: no problem is logged, the picture moves and there is something to press."""

    def picture() -> str:
        return session.call("screenshot", {"maxSize": SHOT_SIZE})["png_base64"]

    session.call("step", {"frames": FRAMES_AFTER_INPUT})
    first = picture()
    moved = False
    for _ in range(PLAY_SECONDS):
        session.call("step", {"frames": FRAMES_PER_SECOND, "dt": 1.0 / FRAMES_PER_SECOND})
        moved = moved or picture() != first
    problems = session.call("log_since", {"mark": 0})["lines"]  # warnings and worse, a script's error among them
    if problems:
        raise StepFailed(f"the game logged {len(problems)} warnings and errors, the first: {problems[0]['message']}")
    if not moved:
        raise StepFailed(f"the picture did not change in {PLAY_SECONDS} s of play")
    buttons = pressable(session)
    if not buttons:
        raise StepFailed("the game has nothing to press")
    return f"played {PLAY_SECONDS} s with a moving picture and {len(buttons)} things to press"


def judge(out: Path) -> str:
    """The verdict on what the person saved, by programs that have seen nothing of the session."""
    app = read_session(out)
    check_files(Path(app.project))
    folder = out / JUDGE_FOLDER
    folder.mkdir(exist_ok=True)
    person_environment(folder, scripted_agent=False)
    with running(app.executable, app.start_folder, folder / "editor.log", app.project) as session:
        warnings = check_content(session)
    with running(app.executable, app.start_folder, folder / "game.log", app.project, game=True) as session:
        played = play_alone(session)
    return f"content and scripts only; content_validate has no error ({warnings} warnings); {played}"


# --- the whole check ---

def reference_maker() -> list[str]:
    """The `command` of agent.json for the scripted maker of the reference snake, and, in this process's environment, its steps."""
    steps = json.loads(REFERENCE_STEPS.read_text(encoding="utf-8"))
    for tool, arguments in steps:
        if tool == "script_write":
            arguments["text"] = REFERENCE_SCRIPT.read_text(encoding="utf-8")
    os.environ.update({"FAKE_CLAUDE_MODE": "mcp", "FAKE_CLAUDE_STEPS": json.dumps(steps), "FAKE_CLAUDE_STRICT": "1"})
    return [sys.executable, str(FAKE_CLAUDE)]


def run_check(args: argparse.Namespace, out: Path) -> int:
    source = ["--app", str(args.app)] if args.app else ["--exe", str(args.exe)]
    used = (out / STEPS_FILE).is_file()  # a folder of another run: start refuses it, and its report stays
    code = main(["start", "--out", str(out), *source, "--agent-command", *reference_maker()])
    if code != EXIT_PASSED:  # start has stopped its app
        if not used and (out / STEPS_FILE).is_file():
            write_report(out)
            print((out / REPORT_FILE).read_text(encoding="utf-8"))
        return code
    commands = (["say", REFERENCE_REQUEST, "--timeout", str(REFERENCE_TURN_TIMEOUT_SECONDS)], ["save"], ["judge"],
                ["play"], ["click", REFERENCE_BUTTON], ["stop"])
    try:
        for command, *arguments in commands:
            code = main([command, "--out", str(out), *arguments])
            if code != EXIT_PASSED:
                break
    finally:
        finished = main(["finish", "--out", str(out)])
    return code or finished


def run_whole(args: argparse.Namespace) -> int:
    if importlib.util.find_spec("mcp") is None:
        print("SKIPPED: the scripted maker needs the `mcp` package in this interpreter (.venv/bin/python)")
        return EXIT_SKIPPED
    if args.out is not None:
        return run_check(args, args.out.expanduser().resolve())
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
        return run_check(args, Path(folder).resolve() / "run")


COMMANDS: dict[str, Callable[[GameSession, Path, argparse.Namespace], str]] = {
    "say": say, "play": play, "stop": stop, "click": click, "step": step, "shot": shot, "log": read_log, "save": save,
}


def finish(out: Path) -> int:
    def quit_app() -> str:
        app = read_session(out)
        if not is_running(app):
            raise StepFailed(f"the app was no longer running; {end_of_log(app)}")
        with contextlib.suppress(SessionError, ControlError), attached(app) as session:
            session.call("quit")
        deadline = time.monotonic() + QUIT_TIMEOUT_SECONDS
        while is_running(app):
            if time.monotonic() >= deadline:
                os.kill(app.pid, signal.SIGKILL)
                raise StepFailed(f"the app did not quit in {QUIT_TIMEOUT_SECONDS:.0f} s and was killed")
            time.sleep(0.1)
        return "the app quit"

    if not any(entry["step"] == "finish" for entry in read_steps(out)):  # a second finish only shows the report
        run_step(out, "finish", quit_app)
    broke = write_report(out)
    print((out / REPORT_FILE).read_text(encoding="utf-8"))
    print(f"report: {out / REPORT_FILE}")
    return EXIT_FAILED if broke else EXIT_PASSED


def build_parser() -> argparse.ArgumentParser:
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("--out", type=Path, required=True, help="the folder of the run")
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)

    def command(name: str, text: str) -> argparse.ArgumentParser:
        return commands.add_parser(name, help=text, parents=[common])

    def add_source(to: argparse.ArgumentParser) -> None:
        source = to.add_mutually_exclusive_group(required=True)
        source.add_argument("--exe", type=Path, help="a built BagiPlayer with the editor: the app is made from its build")
        source.add_argument("--app", type=Path, help="an app that exists; a copy of it is run")

    starting = command("start", "make the package and a new game, start the app on it and the Chat panel's agent")
    add_source(starting)
    starting.add_argument("--template", default="empty", help="the id of the template of the new game")
    starting.add_argument("--model", default="sonnet", help="the model of agent.json")
    starting.add_argument("--max-budget-usd", type=float, default=5.0, help="the most one turn may cost")
    starting.add_argument("--agent-command", nargs="+", help="run this in place of the person's claude")
    saying = command("say", "send a message in the Chat panel and wait for the answer")
    saying.add_argument("text")
    saying.add_argument("--timeout", type=float, default=TURN_TIMEOUT_SECONDS, help="seconds the turn may take")
    command("play", "press Play")
    command("stop", "press Stop")
    command("click", "press an element of the game").add_argument("element")
    stepping = command("step", "let the game run some frames")
    stepping.add_argument("frames", type=int)
    stepping.add_argument("--dt", type=float, help="seconds of game time a frame")
    picture = command("shot", "keep a picture of what the game shows")
    picture.add_argument("name")
    picture.add_argument("--window", action="store_true", help="the whole editor window, not the game's picture")
    command("log", "what the scripts printed, warnings and errors")
    command("save", "save everything unsaved")
    command("judge", "start the program anew on what was saved and say whether it is a game made without C++")
    command("finish", "quit the app and write report.md")
    whole = commands.add_parser("run", help="the whole check with a scripted maker")
    whole.add_argument("--maker", choices=MAKERS, required=True, help="who answers in the Chat panel")
    whole.add_argument("--out", type=Path, help="the folder of the run; a temporary one when not given")
    add_source(whole)
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    if args.command == "run":
        return run_whole(args)
    out = args.out.expanduser().resolve()
    if args.command == "start":
        return run_start(args, out)
    if not (out / STEPS_FILE).is_file():
        print(f"FAILED: {out} holds no run: run start first")
        return EXIT_FAILED
    if args.command == "finish":
        return finish(out)
    if args.command == "judge":
        return run_step(out, "judge", lambda: judge(out))

    def action() -> str:
        with attached(read_session(out)) as session:
            return COMMANDS[args.command](session, out, args)

    label = f"click {args.element}" if args.command == "click" else args.command
    return run_step(out, label, action)


if __name__ == "__main__":
    sys.exit(main())
