"""The agent side of the MCP eval: the command that starts a model agent, and the reader of what the agent printed.

The default agent is the `claude` CLI (`-p`, stream-json) allowed one MCP server and no built-in tool. A scenario's
`--agent-command` replaces it (the tests use a fake). Nothing here starts a process, and no token is on a command line:
the MCP config that holds it is a file with mode 0600. Standard library only.
"""

import json
import os
import shlex
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Iterable, Mapping

DEFAULT_COMMAND = "claude"
DEFAULT_MODEL = "haiku"
DEFAULT_SERVER_NAME = "bagi-editor"
CANNOT_PREFIX = "CANNOT:"
# The editor's MCP cannot do everything a person asks; the agent says so in a line the runner can find, instead of wandering.
CANNOT_RULE = (
    f"If the tools you have cannot do what the request asks, do not pretend: end your answer with one line "
    f"`{CANNOT_PREFIX} <what you could not do>`."
)
PLACEHOLDERS = ("{prompt}", "{mcp_config}", "{model}", "{url}")
# What would let the agent find an editor other than the one it was given.
HIDDEN_ENVIRONMENT = ("BAGI_EDITOR_DIR", "BAGI_MCP_URL", "BAGI_MCP_TOKEN")
CONFIG_FILE_MODE = 0o600
ERROR_TEXT_CHARS = 300
UNFINISHED_TEXT = "the stream ended with no result event"
SUCCESS_SUBTYPE = "success"


@dataclass
class AgentSettings:
    command_template: str | None = None  # None: the `claude` command; else a command line with the placeholders
    model: str = DEFAULT_MODEL
    max_budget_usd: float | None = None
    server_name: str = DEFAULT_SERVER_NAME


@dataclass
class AgentRun:
    """What one agent run printed. `answerBytes` is what the model received of the editor (text blocks of tool results, UTF-8),
    `couldNot` the text after `CANNOT:` of each such line of the final answer."""

    turns: int = 0
    answerBytes: int = 0
    imageBytes: int = 0
    toolCalls: list[str] = field(default_factory=list)  # tool names in the order of the calls
    finalText: str = ""
    couldNot: list[str] = field(default_factory=list)
    costUsd: float | None = None
    inputTokens: int | None = None
    outputTokens: int | None = None
    isError: bool = False
    errorText: str = ""
    finished: bool = False  # a `result` event came; false for an agent that was killed or crashed


def mcp_config(url: str, token: str, server_name: str) -> dict[str, Any]:
    """The JSON of `--mcp-config`: the editor's MCP server over HTTP with its bearer token."""
    return {"mcpServers": {server_name: {"type": "http", "url": url, "headers": {"Authorization": f"Bearer {token}"}}}}


def write_mcp_config(path: Path, url: str, token: str, server_name: str) -> None:
    """Writes the config readable by this user alone: a token on a command line shows in `ps`, in a file with the default mode it shows to everyone."""
    descriptor = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, CONFIG_FILE_MODE)
    with os.fdopen(descriptor, "w", encoding="utf-8") as stream:
        json.dump(mcp_config(url, token, server_name), stream)
    os.chmod(path, CONFIG_FILE_MODE)  # an existing file keeps the mode it had


def build_command(settings: AgentSettings, prompt: str, mcp_config_path: Path, url: str = "") -> list[str]:
    """The argument list of one agent run. The prompt is one argument whatever it holds: behind `--` in the default command, and a
    custom command is split before the placeholders are replaced. `url` is only for a custom command's `{url}`."""
    if settings.command_template is not None:
        values = {"{prompt}": prompt, "{mcp_config}": str(mcp_config_path), "{model}": settings.model, "{url}": url}
        return [_replaced(argument, values) for argument in shlex.split(settings.command_template)]
    command = [
        DEFAULT_COMMAND,
        "-p",
        "--output-format", "stream-json",
        "--verbose",
        "--mcp-config", str(mcp_config_path),
        "--strict-mcp-config",
        "--tools", "",
        "--allowedTools", f"mcp__{settings.server_name}",
        "--permission-mode", "dontAsk",
        "--setting-sources", "",
        "--disable-slash-commands",
        "--model", settings.model,
    ]
    if settings.max_budget_usd is not None:
        command += ["--max-budget-usd", str(settings.max_budget_usd)]
    return [*command, "--append-system-prompt", CANNOT_RULE, "--", prompt]


def agent_environment(environ: Mapping[str, str]) -> dict[str, str]:
    """The runner's environment without what points at an editor, so the agent has the one it was given and no other (the CLI keeps its login)."""
    return {name: value for name, value in environ.items() if name not in HIDDEN_ENVIRONMENT}


def parse_stream(lines: Iterable[str]) -> AgentRun:
    """Reads the `stream-json` lines of the CLI. An unknown event or block and a line that is not JSON are ignored: the format grows."""
    run = AgentRun()
    messages: set[str] = set()
    anonymous_messages = 0
    seen_calls: set[str] = set()
    seen_results: set[str] = set()
    last_text = ""
    reported_turns: int | None = None
    for line in lines:
        event = _event(line)
        if event is None:
            continue
        kind = event.get("type")
        if kind == "assistant":
            message = event.get("message")
            if not isinstance(message, dict):
                continue
            identifier = message.get("id")
            if isinstance(identifier, str):
                messages.add(identifier)
            else:
                anonymous_messages += 1
            text = _assistant_blocks(message.get("content"), run, seen_calls)
            if text:
                last_text = text
        elif kind == "user":
            message = event.get("message")
            if isinstance(message, dict):
                _result_blocks(message.get("content"), run, seen_results)
        elif kind == "result":
            run.finished = True
            reported_turns = _read_result(event, run)
    run.turns = reported_turns if reported_turns is not None else len(messages) + anonymous_messages
    if not run.finalText:
        run.finalText = last_text
    run.couldNot = [line.strip()[len(CANNOT_PREFIX):].strip() for line in run.finalText.splitlines() if line.strip().startswith(CANNOT_PREFIX)]
    if not run.finished:
        run.errorText = UNFINISHED_TEXT
    return run


def _replaced(argument: str, values: dict[str, str]) -> str:
    """Replaces the placeholders in one pass, so a prompt that holds `{url}` is not expanded again."""
    out: list[str] = []
    position = 0
    while position < len(argument):
        for placeholder in PLACEHOLDERS:
            if argument.startswith(placeholder, position):
                out.append(values[placeholder])
                position += len(placeholder)
                break
        else:
            out.append(argument[position])
            position += 1
    return "".join(out)


def _event(line: str) -> dict[str, Any] | None:
    line = line.strip()
    if not line:
        return None
    try:
        event = json.loads(line)
    except ValueError:
        return None
    return event if isinstance(event, dict) else None


def _assistant_blocks(content: Any, run: AgentRun, seen_calls: set[str]) -> str:
    """Records the tool calls of one assistant event (the CLI writes one event per content block, so a call is counted once by its id) and gives its text."""
    texts: list[str] = []
    if not isinstance(content, list):
        return ""
    for block in content:
        if not isinstance(block, dict):
            continue
        if block.get("type") == "text" and isinstance(block.get("text"), str):
            texts.append(block["text"])
        elif block.get("type") == "tool_use" and isinstance(block.get("name"), str):
            identifier = block.get("id")
            if isinstance(identifier, str):
                if identifier in seen_calls:
                    continue
                seen_calls.add(identifier)
            run.toolCalls.append(block["name"])
    return "\n".join(texts)


def _result_blocks(content: Any, run: AgentRun, seen_results: set[str]) -> None:
    if not isinstance(content, list):
        return
    for block in content:
        if not isinstance(block, dict) or block.get("type") != "tool_result":
            continue
        identifier = block.get("tool_use_id")
        if isinstance(identifier, str):
            if identifier in seen_results:
                continue
            seen_results.add(identifier)
        answer = block.get("content")
        if isinstance(answer, str):
            run.answerBytes += len(answer.encode("utf-8"))
        elif isinstance(answer, list):
            for part in answer:
                _count_part(part, run)


def _count_part(part: Any, run: AgentRun) -> None:
    if not isinstance(part, dict):
        return
    if part.get("type") == "text" and isinstance(part.get("text"), str):
        run.answerBytes += len(part["text"].encode("utf-8"))
    elif part.get("type") == "image":
        source = part.get("source")
        data = source.get("data") if isinstance(source, dict) else None
        if isinstance(data, str):
            run.imageBytes += len(data)


def _read_result(event: dict[str, Any], run: AgentRun) -> int | None:
    """Takes the final answer, the cost and the usage of the `result` event; gives its `num_turns` when it has one."""
    text = event.get("result")
    if isinstance(text, str):
        run.finalText = text
    if event.get("is_error") is True or event.get("subtype", SUCCESS_SUBTYPE) != SUCCESS_SUBTYPE:
        run.isError = True
        run.errorText = _cut(text) if isinstance(text, str) and text.strip() else f"the run ended with {event.get('subtype', 'an error')}"
    cost = event.get("total_cost_usd")
    if _is_number(cost):
        run.costUsd = float(cost)
    usage = event.get("usage")
    if isinstance(usage, dict):
        run.inputTokens = usage["input_tokens"] if _is_count(usage.get("input_tokens")) else None
        run.outputTokens = usage["output_tokens"] if _is_count(usage.get("output_tokens")) else None
    turns = event.get("num_turns")
    return turns if _is_count(turns) else None


def _cut(text: str) -> str:
    text = " ".join(text.split())
    return text if len(text) <= ERROR_TEXT_CHARS else text[: ERROR_TEXT_CHARS - 3] + "..."


def _is_number(value: Any) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def _is_count(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)
