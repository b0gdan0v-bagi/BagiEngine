"""Runs scenarios of the editor's MCP eval: one headless editor per scenario and an agent that sees only that editor's MCP server.

`run_scenario` is the measured run (setup, the agent, the checks, the journal); `validate_scenario` is the run with no model (the
checks must fail after `setup` and pass after `solution`). Both start the editor in a fresh folder, stop it afterwards and give a
result, never an exception: an editor that does not start or an agent that cannot run is a result with an `error`. The MCP token
is read from the editor's user folder, written to the agent's config file (mode 0600) and kept out of every result and log.
A scenario with a `checkout` runs its agent in a copy of the repository's tracked files, never in the repository itself.
"""

import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "shots"))

import bagi_project  # noqa: E402
import eval_agent  # noqa: E402
import eval_journal  # noqa: E402
import eval_scenarios  # noqa: E402
import png_ops  # noqa: E402
from bagi_control_client import BagiControlClient, ConnectionClosed, ControlError  # noqa: E402
from app_process import (  # noqa: E402
    DEFAULT_SHUTDOWN_TIMEOUT,
    DEFAULT_STARTUP_TIMEOUT,
    PORT_TAKEN_MARKER,
    AppLaunchError,
    AppProcess,
    build_app_command,
    free_port,
)

CLIENT_NAME = "eval"  # what the editor's activity journal calls this runner's control connection
EDITOR_FLAGS = ("--editor", "--mcp", "--mcp-port=0")  # the MCP's own port is the system's: nothing to collide with
OVERLAY_FLAG = "--content-overlay="
PROJECT_FLAG = "--project="  # `kProjectFlag`: the folder the editor opens as the app
PROJECT_FOLDER = "project"
CHECKOUT_FOLDER = "checkout"
GIT_TIMEOUT_SECONDS = 120.0
PROJECT_NAME = "Eval project"
EDITOR_DIR_VARIABLE = "BAGI_EDITOR_DIR"  # where the editor keeps the token and the journal
ADDRESS_PATTERN = "MCP: listening on "  # followed by the URL, up to the end of the word
TOKEN_FILE = "mcp-token"
POLL_SECONDS = 0.1
CALL_TIMEOUT_SECONDS = 60.0
STREAM_FILE = "agent.stream"
ERROR_FILE = "agent.err"
EDITOR_LOG_FILE = "editor.log"
TOKEN_IN_LOG_PROBLEM = "the MCP token is in the editor's log"  # said without the token


class RunnerError(Exception):
    """A run that cannot go on (the editor did not start, the MCP address did not come); the text says why and holds no token."""


class ScratchError(RunnerError):
    """The scratch folder is not usable."""


@dataclass
class Timeouts:
    startup: float = DEFAULT_STARTUP_TIMEOUT  # the editor's control API and its MCP address
    call: float = CALL_TIMEOUT_SECONDS  # one HTTP request to the MCP server
    shutdown: float = DEFAULT_SHUTDOWN_TIMEOUT  # from `quit` to the process gone


@dataclass
class ScenarioResult:
    id: str
    passed: bool = False
    failures: list[str] = field(default_factory=list)  # the first failing expectation of each check
    journal: eval_journal.JournalSummary = field(default_factory=eval_journal.JournalSummary)
    agent: eval_agent.AgentRun | None = None
    agentExitCode: int | None = None
    toolsListBytes: int = 0  # the `tools` array of one `tools/list`; the same for every scenario of a run
    withinBudget: bool = True
    timedOut: bool = False
    error: str | None = None  # the run could not be carried out; `passed` is then false and says nothing about the agent
    editorProblems: list[str] = field(default_factory=list)  # warnings and errors of the editor's log: shown, never a failure
    seconds: float = 0.0
    folder: str | None = None  # the scratch folder, only when it was kept


@dataclass
class ValidationResult:
    id: str
    ok: bool = False
    problems: list[str] = field(default_factory=list)
    error: str | None = None


def check_scratch_root(scratch_root: Path) -> None:
    """The scratch folders hold the token, so they stay outside every git work tree (a token must never be committed)."""
    try:
        scratch_root.mkdir(parents=True, exist_ok=True)
    except OSError as error:
        raise ScratchError(f"cannot use the scratch folder {scratch_root}: {error}") from error
    if png_ops.inside_git_work_tree(scratch_root):
        raise ScratchError(f"the scratch folder {scratch_root} is inside a git work tree; give --scratch a folder outside every repository")


def run_scenario(
    exe: Path,
    item: eval_scenarios.EvalScenario,
    agent: eval_agent.AgentSettings,
    scratch_root: Path,
    timeouts: Timeouts | None = None,
    keep: bool = False,
    repository: Path = eval_scenarios.REPOSITORY_ROOT,
) -> ScenarioResult:
    """One measured run. The scratch folder is removed afterwards unless `keep`."""
    timeouts = timeouts or Timeouts()
    result = ScenarioResult(item.id)
    started = time.monotonic()
    folder = _new_folder(scratch_root, item.id, result)
    if folder is None:
        return result
    try:
        _measure(exe, eval_scenarios.expand_tmp(item, str(folder)), agent, folder, timeouts, result, repository)
    except (RunnerError, AppLaunchError, eval_scenarios.EvalScenarioError, ControlError, ConnectionClosed, OSError, ValueError) as error:
        result.passed = False
        result.error = str(error)
    finally:  # also on Ctrl+C: the folder holds the bearer token
        _finish_folder(folder, keep, result)
    result.seconds = time.monotonic() - started
    return result


def validate_scenario(
    exe: Path,
    item: eval_scenarios.EvalScenario,
    scratch_root: Path,
    timeouts: Timeouts | None = None,
    keep: bool = False,
    repository: Path = eval_scenarios.REPOSITORY_ROOT,
) -> ValidationResult:
    """No model: after `setup` at least one check fails, after `solution` every check passes."""
    timeouts = timeouts or Timeouts()
    result = ValidationResult(item.id)
    scratch = ScenarioResult(item.id)
    folder = _new_folder(scratch_root, item.id, scratch)
    if folder is None:
        result.error = scratch.error
        return result
    expanded = eval_scenarios.expand_tmp(item, str(folder))
    try:
        with EditorSession(exe, expanded, folder, timeouts, wait_for_mcp=False, repository=repository) as session:
            eval_scenarios.run_setup(session.client, expanded)
            if eval_scenarios.judge(session.client, expanded).passed:
                result.problems.append("vacuous scenario: every check already passes after setup")
            eval_scenarios.run_solution(session.client, expanded)
            after = eval_scenarios.judge(session.client, expanded)
            result.problems.extend(f"the solution leaves a check failing: {failure}" for failure in after.failures)
            result.problems.extend(f"the solution breaks a file it must leave: {failure}" for failure in session.changed_untouched())
    except (RunnerError, AppLaunchError, eval_scenarios.EvalScenarioError, ControlError, ConnectionClosed, OSError, ValueError) as error:
        result.error = str(error)
    finally:  # also on Ctrl+C: the folder holds the bearer token
        _finish_folder(folder, keep, scratch)
    result.ok = result.error is None and not result.problems
    return result


class EditorSession:
    """One headless editor with its MCP server, in `folder`; a context manager that stops it (a clean `quit`, then a kill) and keeps its log.
    `repository` is the work tree a `checkout` scenario copies; `work_dir` is the folder the agent works in (None: an empty one of its own)."""

    def __init__(
        self, exe: Path, item: eval_scenarios.EvalScenario, folder: Path, timeouts: Timeouts, wait_for_mcp: bool = True, repository: Path = eval_scenarios.REPOSITORY_ROOT
    ):
        self.exe = exe
        self.item = item
        self.folder = folder
        self.timeouts = timeouts
        self.wait_for_mcp = wait_for_mcp
        self.editor_dir = folder / "editor"
        self.overlay = folder / "overlay"
        self.project_dir = folder / PROJECT_FOLDER
        self.checkout_dir = folder / CHECKOUT_FOLDER
        self.repository = repository
        self.work_dir: Path | None = None
        self.untouched_before: dict[str, bytes | None] = {}
        self.url = ""
        self.token = ""
        self.client: BagiControlClient | None = None
        self.problems: list[str] = []
        self._process: AppProcess | None = None

    def __enter__(self) -> "EditorSession":
        self.editor_dir.mkdir(parents=True, exist_ok=True)
        try:
            if self.item.project is not None:
                bagi_project.create_project(self.project_dir, PROJECT_NAME, template=self.item.project)
                self.work_dir = self.project_dir
            elif self.item.checkout is not None:
                copy_tracked_files(self.repository, self.checkout_dir)
                self.work_dir = self.checkout_dir
            if self.work_dir is not None:
                self.untouched_before = eval_scenarios.read_files(self.work_dir, self.item.untouched)
                missing = [path for path, content in self.untouched_before.items() if content is None]
                if missing:
                    raise RunnerError(f"`untouched` names {', '.join(missing)}, which the agent's folder lacks (a checkout holds the tracked files only)")
            self._start()
        except BaseException:
            self.close()
            raise
        return self

    def __exit__(self, *exc_info: object) -> None:
        self.close()

    def _start(self) -> None:
        environment = {**os.environ, EDITOR_DIR_VARIABLE: str(self.editor_dir)}
        for attempt in range(2):  # free_port() frees the port before the editor binds it: once more when someone took it meanwhile
            port = free_port()
            flags = [*EDITOR_FLAGS, f"{OVERLAY_FLAG}{self.overlay}", *([f"{PROJECT_FLAG}{self.project_dir}"] if self.item.project else []), *self.item.flags]
            command = build_app_command(self.exe, port, headless=True, manual_clock=False, extra=flags)
            self._process = AppProcess(command, cwd=self.exe.parent, env=environment)
            self._process.start()
            try:
                self.client = self._process.connect(port, timeout=self.timeouts.startup, name=CLIENT_NAME)
                break
            except AppLaunchError as error:
                self._process.stop(0)
                if attempt == 0 and PORT_TAKEN_MARKER in str(error):
                    continue
                raise
        if self.wait_for_mcp:
            self.url = self._wait_for_address()
            self.token = self._read_token()

    def changed_untouched(self) -> list[str]:
        """What the agent (or a solution) wrote by hand into the files the scenario holds fixed; the editor's own writes go to the overlay."""
        return eval_scenarios.changed_files(self.untouched_before, self.work_dir) if self.work_dir is not None else []

    def _wait_for_address(self) -> str:
        process = self._process
        assert process is not None
        deadline = time.monotonic() + self.timeouts.startup
        while time.monotonic() < deadline:
            for line in process.log_path.read_text(encoding="utf-8", errors="replace").splitlines():
                position = line.find(ADDRESS_PATTERN)
                if position >= 0:
                    return line[position + len(ADDRESS_PATTERN):].split()[0]
            if process.exit_code is not None:
                raise RunnerError(f"the editor exited with code {process.exit_code} before its MCP server was up\n{process.log_tail()}")
            time.sleep(POLL_SECONDS)
        raise RunnerError(f"the editor logged no MCP address in {self.timeouts.startup} s\n{process.log_tail()}")

    def _read_token(self) -> str:
        path = self.editor_dir / TOKEN_FILE
        deadline = time.monotonic() + self.timeouts.startup
        while time.monotonic() < deadline:
            try:
                token = path.read_text(encoding="utf-8").strip()
            except OSError:
                token = ""
            if token:
                return token
            time.sleep(POLL_SECONDS)
        raise RunnerError("the editor wrote no MCP token")

    def close(self) -> None:
        """Quits the editor, then waits for it and kills it when it stays; its log problems go to `problems`, its log to the scratch folder."""
        client, process = self.client, self._process
        if client is not None:
            try:
                client.call("quit")
            except (ControlError, ConnectionClosed, OSError):
                pass  # an editor that is gone is the goal; a stuck one is killed below
            client.close()
            self.client = None
        if process is None:
            return
        process.stop(self.timeouts.shutdown)
        self._process = None
        self.problems = process.log_problems()
        log = process.log_path.read_text(encoding="utf-8", errors="replace") if process.log_path.exists() else ""
        if self.token and self.token in log:
            self.problems.append(TOKEN_IN_LOG_PROBLEM)
            log = log.replace(self.token, "<token>")
        try:
            (self.folder / EDITOR_LOG_FILE).write_text(log, encoding="utf-8")
        except OSError:
            pass


def copy_tracked_files(repository: Path, destination: Path) -> None:
    """The files `git ls-files` lists in `repository`, regular files copied and symlinks kept as links, into `destination`: what a chat sees in
    the checkout, with its `CLAUDE.md` files, in a place where an agent that edits by hand cannot damage the real one."""
    try:
        listing = subprocess.run(["git", "-C", str(repository), "ls-files", "-z"], capture_output=True, timeout=GIT_TIMEOUT_SECONDS)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise RunnerError(f"cannot list the tracked files of {repository}: {error}") from error
    if listing.returncode != 0:
        raise RunnerError(f"git ls-files failed in {repository}: {listing.stderr.decode('utf-8', errors='replace').strip()}")
    destination.mkdir(parents=True, exist_ok=True)
    for name in listing.stdout.decode("utf-8", errors="surrogateescape").split("\0"):
        if not name:
            continue
        source, target = repository / name, destination / name
        if source.is_symlink():
            target.parent.mkdir(parents=True, exist_ok=True)
            target.symlink_to(os.readlink(source))
        elif source.is_file():  # a submodule's folder and a file deleted but not yet staged are no regular files
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, target)


def _new_folder(scratch_root: Path, scenario_id: str, result: ScenarioResult) -> Path | None:
    try:
        check_scratch_root(scratch_root)
        return Path(tempfile.mkdtemp(prefix=f"{scenario_id}-", dir=scratch_root))
    except (ScratchError, OSError) as error:
        result.error = str(error)
        return None


def _finish_folder(folder: Path, keep: bool, result: ScenarioResult) -> None:
    if keep:
        result.folder = str(folder)
    else:
        shutil.rmtree(folder, ignore_errors=True)


def _measure(
    exe: Path, item: eval_scenarios.EvalScenario, agent: eval_agent.AgentSettings, folder: Path, timeouts: Timeouts, result: ScenarioResult, repository: Path
) -> None:
    session = EditorSession(exe, item, folder, timeouts, repository=repository)
    try:
        with session:
            assert session.client is not None
            eval_scenarios.run_setup(session.client, item)
            result.toolsListBytes = _tools_list_bytes(session.url, session.token, timeouts.call)
            _run_agent(item, agent, session, folder, result)
            report = eval_scenarios.judge(session.client, item)
            result.failures = [*report.failures, *session.changed_untouched()]
            result.passed = not result.failures and not result.timedOut
    finally:
        result.editorProblems = session.problems
        result.journal = eval_journal.read_journal(session.editor_dir)
        result.withinBudget = result.journal.calls <= item.budget_calls


def _tools_list_bytes(url: str, token: str, timeout: float) -> int:
    """The size of the `tools` array in the server's answer to one `tools/list` (compact JSON, as the server writes it)."""
    request = urllib.request.Request(
        url,
        data=json.dumps({"jsonrpc": "2.0", "id": 1, "method": "tools/list"}).encode("utf-8"),
        headers={"Authorization": f"Bearer {token}", "Content-Type": "application/json"},
    )
    try:
        with urllib.request.urlopen(request, timeout=timeout) as answer:
            body = json.load(answer)
    except (urllib.error.URLError, ValueError) as error:
        raise RunnerError(f"tools/list failed: {error.__class__.__name__}") from error  # the text of a URLError can name the request, never the token
    tools = body.get("result", {}).get("tools") if isinstance(body, dict) else None
    if not isinstance(tools, list):
        raise RunnerError("tools/list answered no `tools` list")
    return len(json.dumps(tools, separators=(",", ":"), ensure_ascii=False).encode("utf-8"))


def _run_agent(item: eval_scenarios.EvalScenario, settings: eval_agent.AgentSettings, session: EditorSession, folder: Path, result: ScenarioResult) -> None:
    config_path = folder / "mcp-config.json"
    eval_agent.write_mcp_config(config_path, session.url, session.token, settings.server_name)
    in_folder = session.work_dir is not None
    hint = ""
    if in_folder and settings.command_template is None:
        try:
            hint = eval_agent.read_content_hint()  # what a chat gives an agent in a project or in the demo
        except eval_agent.AgentHintError as error:
            raise RunnerError(str(error)) from error
    command = eval_agent.build_command(settings, item.prompt, config_path, session.url, in_folder, hint)
    # A project or checkout run is in that folder, as a person's agent is; otherwise the folder is empty: the agent has no file of this repository to read.
    workdir = session.work_dir if session.work_dir is not None else folder / "agent"
    workdir.mkdir(exist_ok=True)
    environment = eval_agent.agent_environment(os.environ, (session.url, session.token) if in_folder else None)
    stream_path, error_path = folder / STREAM_FILE, folder / ERROR_FILE
    # The output goes to files, not pipes: nothing has to read it while the agent runs, and what a killed agent wrote stays readable.
    with open(stream_path, "wb") as stream, open(error_path, "wb") as errors:
        try:
            process = subprocess.Popen(
                command, cwd=workdir, env=environment, stdin=subprocess.DEVNULL, stdout=stream, stderr=errors, **_own_group()
            )
        except OSError as error:
            raise RunnerError(f"cannot start the agent {command[0]}: {error}") from error
        try:
            result.agentExitCode = process.wait(timeout=item.timeout_seconds)
        except subprocess.TimeoutExpired:
            result.timedOut = True
            _kill_group(process)
            result.agentExitCode = process.wait()
        except BaseException:  # Ctrl+C: the agent is in its own group and would outlive the run
            _kill_group(process)
            process.wait()
            raise
    result.agent = eval_agent.parse_stream(stream_path.read_text(encoding="utf-8", errors="replace").splitlines())
    if result.timedOut:
        result.agent.errorText = f"the agent was killed after {item.timeout_seconds:g} s"


def _own_group() -> dict[str, Any]:
    """Popen arguments that make the agent the leader of a process group, so a kill reaches what it started too."""
    if sys.platform == "win32":
        return {"creationflags": subprocess.CREATE_NEW_PROCESS_GROUP}
    return {"start_new_session": True}


def _kill_group(process: subprocess.Popen) -> None:
    if sys.platform == "win32":
        subprocess.run(["taskkill", "/F", "/T", "/PID", str(process.pid)], capture_output=True)
        return
    try:
        os.killpg(process.pid, signal.SIGKILL)
    except ProcessLookupError:
        pass
