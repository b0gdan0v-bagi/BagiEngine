"""The `agent_sdk` backend: the Claude Agent SDK on an API key, one `query` per message (tools/agentchat/CLAUDE.md, "The `agent_sdk` backend").

The restrictions are the ones of the `claude_code` backend, set through the SDK's options instead of a command line (`build_options`). The SDK
is imported when a run starts, never at import, so a machine without it still starts the sidecar on another backend. Its messages are turned into
the shapes of the CLI's stream and read by the same `StreamParser`, so both backends show a turn the same way.

The key lives in the child's environment (`options.env`) and nowhere else: not in an argument, a log line or an error (`_scrub`).
"""

import asyncio
import importlib
import importlib.util
import os
import sys
import threading
from collections.abc import Callable
from types import ModuleType
from typing import Any

import agentchat_prompt
from agentchat_backend import Backend, BackendError, Cancelled, Emit, server_command_for_turn
from agentchat_claude_code import MAX_ERROR_CHARS, StreamParser, work_folder
from agentchat_settings import AgentSdkSettings
from agentchat_tools import ALLOWED_TOOLS, DENIED_BUILT_INS, SERVER_NAME

SDK_MODULE = "claude_agent_sdk"
API_KEY_VARIABLE = "ANTHROPIC_API_KEY"
CHECK_CANCEL_S = 0.1
# A word in place of the key in a text that would show it
KEY_MASK = "[key]"
# The SDK's `query` and options take these as they are; the permission mode denies what is not allowed, never asks
PERMISSION_MODE = "dontAsk"
BLOCK_KINDS = {"TextBlock": "text", "ToolUseBlock": "tool_use", "ToolResultBlock": "tool_result"}


def api_key(settings: AgentSdkSettings, environ: dict[str, str] | None = None) -> str:
    """The key of this run: `ANTHROPIC_API_KEY`, else `apiKey` of the settings; empty when there is none."""
    environ = os.environ if environ is None else environ
    return (environ.get(API_KEY_VARIABLE) or settings.api_key).strip()


def build_options(sdk: ModuleType, settings: AgentSdkSettings, server_command: list[str], system_prompt: str, session_id: str | None, key: str) -> Any:
    """The `ClaudeAgentOptions` of one run. The key is in `env` only."""
    options: dict[str, Any] = {
        "system_prompt": system_prompt,
        "mcp_servers": {SERVER_NAME: {"type": "stdio", "command": server_command[0], "args": server_command[1:]}},
        "strict_mcp_config": True,
        "tools": [],
        "allowed_tools": list(ALLOWED_TOOLS),
        "disallowed_tools": list(DENIED_BUILT_INS),
        "permission_mode": PERMISSION_MODE,
        "setting_sources": [],
        "include_partial_messages": True,
        "cwd": str(work_folder()),
        "env": {API_KEY_VARIABLE: key},
    }
    if settings.model:
        options["model"] = settings.model
    if settings.max_turns is not None:
        options["max_turns"] = settings.max_turns
    if settings.max_budget_usd is not None:
        options["max_budget_usd"] = settings.max_budget_usd
    if session_id:
        options["resume"] = session_id
    return sdk.ClaudeAgentOptions(**options)


def _blocks(content: Any) -> list[dict[str, Any]]:
    """The blocks of a message in the CLI's shape; a block of a kind the parser does not read is left out."""
    if not isinstance(content, list):
        return []
    blocks = []
    for block in content:
        kind = BLOCK_KINDS.get(type(block).__name__)
        if kind == "text":
            blocks.append({"type": kind, "text": block.text})
        elif kind == "tool_use":
            blocks.append({"type": kind, "id": block.id, "name": block.name, "input": block.input})
        elif kind == "tool_result":
            blocks.append({"type": kind, "tool_use_id": block.tool_use_id, "content": block.content, "is_error": block.is_error})
    return blocks


def message_event(message: Any) -> dict[str, Any] | None:
    """One SDK message as the event of the CLI's stream, or None for a kind that is not read (the SDK grows new ones)."""
    kind = type(message).__name__
    if kind == "StreamEvent":
        return {"type": "stream_event", "event": message.event}
    if kind == "AssistantMessage":
        return {"type": "assistant", "message": {"id": message.message_id, "content": _blocks(message.content)}}
    if kind == "UserMessage":
        return {"type": "user", "message": {"content": _blocks(message.content)}}
    if kind == "ResultMessage":
        text = message.result
        if not (isinstance(text, str) and text.strip()) and message.errors:
            text = "; ".join(str(error) for error in message.errors)
        return {
            "type": "result",
            "subtype": message.subtype,
            "is_error": message.is_error,
            "result": text,
            "session_id": message.session_id,
            "total_cost_usd": message.total_cost_usd,
            "usage": message.usage,
        }
    return None


class AgentSdkBackend(Backend):
    name = "agent_sdk"

    def __init__(self, settings: AgentSdkSettings, server_command: list[str], log: Callable[[str], None] = print, sdk: ModuleType | None = None) -> None:
        self.settings = settings
        self.server_command = server_command
        self.log = log
        self._sdk = sdk
        self._session_id: str | None = None
        self._generation = 0  # moved by reset, so a run that ends after a Clear does not bring the conversation back
        self._lock = threading.Lock()
        self._running = False

    def configuration_problem(self) -> str | None:
        if self._sdk is None and not self._sdk_installed():
            return f"the Claude Agent SDK is not installed: pip install -r tools/agentchat/requirements.txt (the `claude-agent-sdk` package) in the interpreter that runs the sidecar"
        if not api_key(self.settings):
            return f"no API key: set {API_KEY_VARIABLE} in the environment of the sidecar, or `apiKey` in the agent_sdk block of tools/agentchat/local.json"
        return None

    @staticmethod
    def _sdk_installed() -> bool:
        try:
            return importlib.util.find_spec(SDK_MODULE) is not None
        except (ImportError, ValueError):  # a module already in sys.modules with no spec raises ValueError
            return SDK_MODULE in sys.modules

    def reset(self) -> None:
        with self._lock:
            self._generation += 1
            self._session_id = None

    def run(self, text: str, emit: Emit, cancel: threading.Event) -> None:
        problem = self.configuration_problem()
        if problem:
            raise BackendError(problem)
        with self._lock:
            if self._running:
                raise BackendError("the agent_sdk backend is already running a message")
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

    def _scrub(self, text: str) -> str:
        key = api_key(self.settings)
        if key:
            text = text.replace(key, KEY_MASK)
        return text if len(text) <= MAX_ERROR_CHARS else text[: MAX_ERROR_CHARS - 1] + "…"

    def _run(self, text: str, emit: Emit, cancel: threading.Event, generation: int, session_id: str | None) -> None:
        sdk = self._sdk or importlib.import_module(SDK_MODULE)
        options = build_options(sdk, self.settings, server_command_for_turn(self.server_command, text), agentchat_prompt.load(), session_id, api_key(self.settings))
        parser = StreamParser()
        try:
            asyncio.run(self._consume(sdk, text, options, parser, emit, cancel))
        except (asyncio.CancelledError, Cancelled):
            if parser.has_output:  # the CLI the SDK runs has the conversation on disk from its first output
                self._keep_session(generation, parser.session_id)
            raise Cancelled() from None
        except Exception as error:  # the SDK's own errors (no CLI, no login, a network): the message is what the transcript shows
            message = self._scrub(str(error).strip() or type(error).__name__)
            self.log(f"agent_sdk: the run failed: {message}")
            raise BackendError(message) from None
        if parser.error is not None:
            raise BackendError(self._scrub(parser.error))
        if not parser.finished:
            raise BackendError("the Agent SDK ended the run with no result")
        self._keep_session(generation, parser.session_id)

    async def _consume(self, sdk: ModuleType, text: str, options: Any, parser: StreamParser, emit: Emit, cancel: threading.Event) -> None:
        stop = threading.Event()
        task = asyncio.current_task()
        watcher = threading.Thread(target=self._watch, args=(asyncio.get_running_loop(), task, cancel, stop), daemon=True)
        watcher.start()
        try:
            async for message in sdk.query(prompt=text, options=options):
                if cancel.is_set():
                    raise Cancelled()
                session_id = getattr(message, "session_id", None)
                if isinstance(session_id, str) and session_id:
                    parser.session_id = session_id
                event = message_event(message)
                for item in parser.feed_event(event) if event is not None else []:
                    emit(item)
        finally:
            stop.set()

    @staticmethod
    def _watch(loop: asyncio.AbstractEventLoop, task: asyncio.Task, cancel: threading.Event, stop: threading.Event) -> None:
        """Cancels the run's task from outside the loop when `cancel` is set; ends with the run."""
        while not stop.wait(CHECK_CANCEL_S):
            if cancel.is_set():
                try:
                    loop.call_soon_threadsafe(task.cancel)
                except RuntimeError:  # the loop closed between the check and the call: the run is over
                    pass
                return
