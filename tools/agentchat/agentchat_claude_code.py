"""The `claude_code` backend: the `claude` program of a Claude subscription, run once per message (tools/agentchat/CLAUDE.md, "The `claude_code` backend").

Every restriction of the agent is on the command line and in the working folder (`build_command`), never in what the model is told: the one
tool server of agentchat_mcp.py, no built-in tool, anything not allowed denied without a question. The stream it prints is read by `StreamParser`,
which knows nothing of processes, so it is tested apart from them.
"""

import json
import os
import queue
import shutil
import subprocess
import tempfile
import threading
from collections import deque
from collections.abc import Callable
from pathlib import Path
from typing import Any

import agentchat_prompt
from agentchat_backend import TOOL_DONE, TOOL_FAILED, TOOL_RUNNING, Backend, BackendError, Cancelled, Delta, Emit, ToolCall, Usage, server_command_for_turn
from agentchat_settings import ClaudeCodeSettings
from agentchat_summary import summarize_input, summarize_result, tool_label
from agentchat_tools import ALLOWED_TOOLS, DENIED_BUILT_INS, SERVER_NAME

# The keys that would turn the subscription into API billing; the child never gets them
SECRET_VARIABLES = ("ANTHROPIC_API_KEY", "ANTHROPIC_AUTH_TOKEN")
# Fixed, and no settings source is loaded (`--setting-sources ""`): a CLAUDE.md or .claude/ put in the folder does not join a run either
WORK_FOLDER_NAME = "bagi-agentchat"
CHECK_CANCEL_S = 0.1
# After a terminate the child gets this long to end before it is killed
TERMINATE_GRACE_S = 3.0
# After its output ends the child gets this long to exit
EXIT_WAIT_S = 10.0
STDERR_LINES = 20
STRAY_LINES = 5
MAX_ERROR_CHARS = 600
SEPARATOR = "\n\n"
SUCCESS = "success"
END_OF_OUTPUT = object()


def work_folder() -> Path:
    folder = Path(tempfile.gettempdir()) / WORK_FOLDER_NAME
    folder.mkdir(parents=True, exist_ok=True)
    return folder


def child_environment(environ: dict[str, str]) -> dict[str, str]:
    return {name: value for name, value in environ.items() if name not in SECRET_VARIABLES}


def build_command(settings: ClaudeCodeSettings, server_command: list[str], system_prompt: str, text: str, session_id: str | None) -> list[str]:
    """The whole command line of one run. The text goes last behind `--`, so a message that starts with a dash is still a message.
    The spellings are those of `claude --help`; nothing here holds a key."""
    server = {"type": "stdio", "command": server_command[0], "args": server_command[1:]}
    command = [
        *settings.command,
        "-p",
        "--output-format", "stream-json",
        "--verbose",
        "--include-partial-messages",
        "--mcp-config", json.dumps({"mcpServers": {SERVER_NAME: server}}, separators=(",", ":")),
        "--strict-mcp-config",
        "--tools", "",
        "--allowedTools", ",".join(ALLOWED_TOOLS),
        "--disallowedTools", ",".join(DENIED_BUILT_INS),
        "--permission-mode", "dontAsk",
        "--system-prompt", system_prompt,
        "--setting-sources", "",
        "--disable-slash-commands",
    ]
    if settings.model:
        command += ["--model", settings.model]
    if settings.max_budget_usd is not None:
        command += ["--max-budget-usd", str(settings.max_budget_usd)]
    if session_id:
        command += ["--resume", session_id]
    return [*command, "--", text]


def _cut(text: str) -> str:
    text = " ".join(text.split())
    return text if len(text) <= MAX_ERROR_CHARS else text[: MAX_ERROR_CHARS - 1] + "…"


class StreamParser:
    """One line of the CLI's stream-json at a time, as the events of the transcript. An unknown event or block type is ignored (the format grows);
    a line that is not JSON is kept for the error text."""

    def __init__(self) -> None:
        self.session_id: str | None = None
        self.finished = False  # a `result` was read
        self.error: str | None = None
        self.has_output = False
        self.stray: deque[str] = deque(maxlen=STRAY_LINES)
        self._tools: dict[str, str] = {}  # tool_use id -> the name shown
        self._streamed: set[str] = set()  # ids of the messages whose text came as deltas
        self._message_id: str | None = None
        self._any_text = False
        self._break_before_text = False

    def feed(self, line: str) -> list[Any]:
        line = line.strip()
        if not line:
            return []
        try:
            data = json.loads(line)
        except ValueError:
            self.stray.append(line)
            return []
        return self.feed_event(data)

    def feed_event(self, data: Any) -> list[Any]:
        """One event already parsed; the `agent_sdk` backend hands its messages over in this shape."""
        if not isinstance(data, dict):
            return []
        handler = {
            "system": self._system,
            "stream_event": self._stream_event,
            "assistant": self._assistant,
            "user": self._user,
            "result": self._result,
        }.get(data.get("type"))
        return handler(data) if handler else []

    def _text(self, text: str, from_new_block: bool) -> list[Any]:
        if not text:
            return []
        self.has_output = True
        if from_new_block and self._any_text:
            text = SEPARATOR + text
        self._any_text = True
        return [Delta(text)]

    def _system(self, data: dict[str, Any]) -> list[Any]:
        session_id = data.get("session_id")
        if data.get("subtype") == "init" and isinstance(session_id, str):
            self.session_id = session_id
        return []

    def _stream_event(self, data: dict[str, Any]) -> list[Any]:
        event = data.get("event")
        if not isinstance(event, dict):
            return []
        kind = event.get("type")
        if kind == "message_start":
            message = event.get("message")
            identifier = message.get("id") if isinstance(message, dict) else None
            self._message_id = identifier if isinstance(identifier, str) else None
        elif kind == "content_block_start":
            block = event.get("content_block")
            self._break_before_text = isinstance(block, dict) and block.get("type") == "text"
        elif kind == "content_block_delta":
            delta = event.get("delta")
            if isinstance(delta, dict) and delta.get("type") == "text_delta" and isinstance(delta.get("text"), str):
                if self._message_id is not None:
                    self._streamed.add(self._message_id)
                new_block, self._break_before_text = self._break_before_text, False
                return self._text(delta["text"], new_block)
        return []

    def _assistant(self, data: dict[str, Any]) -> list[Any]:
        message = data.get("message")
        content = message.get("content") if isinstance(message, dict) else None
        if not isinstance(content, list):
            return []
        streamed = message.get("id") in self._streamed
        events: list[Any] = []
        for block in content:
            if not isinstance(block, dict):
                continue
            kind = block.get("type")
            if kind == "text" and not streamed and isinstance(block.get("text"), str):
                events += self._text(block["text"], from_new_block=True)
            elif kind == "tool_use" and isinstance(block.get("id"), str) and isinstance(block.get("name"), str):
                name = tool_label(block["name"])
                self._tools[block["id"]] = name
                self.has_output = True
                events.append(ToolCall(block["id"], name, TOOL_RUNNING, summarize_input(block.get("input"))))
        return events

    def _user(self, data: dict[str, Any]) -> list[Any]:
        message = data.get("message")
        content = message.get("content") if isinstance(message, dict) else None
        if not isinstance(content, list):
            return []
        events: list[Any] = []
        for block in content:
            if isinstance(block, dict) and block.get("type") == "tool_result" and isinstance(block.get("tool_use_id"), str):
                identifier = block["tool_use_id"]
                state = TOOL_FAILED if block.get("is_error") is True else TOOL_DONE
                events.append(ToolCall(identifier, self._tools.get(identifier, "tool"), state, summarize_result(block.get("content"))))
        return events

    def _result(self, data: dict[str, Any]) -> list[Any]:
        self.finished = True
        session_id = data.get("session_id")
        if isinstance(session_id, str):
            self.session_id = session_id
        if data.get("is_error") is True or data.get("subtype", SUCCESS) != SUCCESS:
            text = data.get("result")
            self.error = _cut(text) if isinstance(text, str) and text.strip() else f"the run ended with {data.get('subtype', 'an error')}"
        usage = data.get("usage")
        usage = usage if isinstance(usage, dict) else {}
        cost = data.get("total_cost_usd")
        return [Usage(
            input_tokens=usage.get("input_tokens") if isinstance(usage.get("input_tokens"), int) else None,
            output_tokens=usage.get("output_tokens") if isinstance(usage.get("output_tokens"), int) else None,
            cost_usd=float(cost) if isinstance(cost, (int, float)) and not isinstance(cost, bool) else None,
        )]


class ClaudeCodeBackend(Backend):
    name = "claude_code"

    def __init__(self, settings: ClaudeCodeSettings, server_command: list[str], log: Callable[[str], None] = print) -> None:
        self.settings = settings
        self.server_command = server_command
        self.log = log
        self._session_id: str | None = None
        self._generation = 0  # moved by reset, so a run that ends after a Clear does not bring the conversation back
        self._lock = threading.Lock()
        self._running = False

    def configuration_problem(self) -> str | None:
        program = self.settings.command[0]
        if shutil.which(program) is None:
            return f"the Claude Code program '{program}' is not found: install it and log in (`claude`), or name it in the `command` of the claude_code block of tools/agentchat/local.json"
        return None

    def reset(self) -> None:
        with self._lock:
            self._generation += 1
            self._session_id = None

    def run(self, text: str, emit: Emit, cancel: threading.Event) -> None:
        with self._lock:
            if self._running:
                raise BackendError("the claude_code backend is already running a message")
            self._running = True
            generation = self._generation
            session_id = self._session_id
        try:
            self._run(text, emit, cancel, generation, session_id)
        finally:
            with self._lock:
                self._running = False

    def _keep_session(self, generation: int, session_id: str | None) -> None:
        with self._lock:
            if generation == self._generation and session_id:
                self._session_id = session_id

    def _run(self, text: str, emit: Emit, cancel: threading.Event, generation: int, session_id: str | None) -> None:
        command = build_command(self.settings, server_command_for_turn(self.server_command, text), agentchat_prompt.load(), text, session_id)
        try:
            process = subprocess.Popen(
                command,
                cwd=work_folder(),
                env=child_environment(dict(os.environ)),
                stdin=subprocess.DEVNULL,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
        except OSError as error:
            raise BackendError(f"cannot start '{self.settings.command[0]}': {error.strerror or error}") from error
        lines: queue.Queue[Any] = queue.Queue()
        stderr_tail: deque[str] = deque(maxlen=STDERR_LINES)
        readers = [
            threading.Thread(target=self._read_stdout, args=(process, lines), daemon=True),
            threading.Thread(target=lambda: stderr_tail.extend(line.rstrip() for line in process.stderr), daemon=True),
        ]
        for reader in readers:
            reader.start()
        parser = StreamParser()
        try:
            self._follow(process, lines, parser, emit, cancel)
            returncode = self._finish(process)
        except Cancelled:
            self._stop(process)
            if parser.has_output:  # the CLI has the conversation on disk from its first output
                self._keep_session(generation, parser.session_id)
            raise
        finally:
            self._stop(process)
            for reader in readers:
                reader.join(EXIT_WAIT_S)
            process.stdout.close()
            process.stderr.close()
        if parser.error is not None:
            raise BackendError(parser.error)
        if not parser.finished:
            tail = _cut(" | ".join(stderr_tail or parser.stray))
            raise BackendError(f"the claude program ended with code {returncode} and no result" + (f": {tail}" if tail else ""))
        self._keep_session(generation, parser.session_id)

    @staticmethod
    def _read_stdout(process: subprocess.Popen, lines: queue.Queue) -> None:
        for line in process.stdout:
            lines.put(line)
        lines.put(END_OF_OUTPUT)

    @staticmethod
    def _follow(process: subprocess.Popen, lines: queue.Queue, parser: StreamParser, emit: Emit, cancel: threading.Event) -> None:
        while True:
            if cancel.is_set():
                raise Cancelled()
            try:
                line = lines.get(timeout=CHECK_CANCEL_S)
            except queue.Empty:
                continue
            if line is END_OF_OUTPUT:
                return
            for event in parser.feed(line):
                emit(event)

    @staticmethod
    def _finish(process: subprocess.Popen) -> int:
        try:
            return process.wait(EXIT_WAIT_S)
        except subprocess.TimeoutExpired:
            return ClaudeCodeBackend._stop(process)

    @staticmethod
    def _stop(process: subprocess.Popen) -> int:
        """Ends the child: terminate, then kill after the grace. Safe on a child that has ended. The tool server it started ends with its input."""
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(TERMINATE_GRACE_S)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        return process.returncode
