"""The sidecar's settings file, tools/agentchat/local.json (git-ignored; tools/agentchat/CLAUDE.md, "Settings").

The keys are camelCase as in tools/artgen/local.json. A value is never put into an error: the file may hold an API key.
"""

import json
import re
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

LOCAL_SETTINGS = Path(__file__).resolve().parent / "local.json"
DEFAULT_BACKEND = "fake"
BACKENDS = ("fake", "claude_code", "agent_sdk")
DEFAULT_CLAUDE_COMMAND = "claude"
# What an unknown name may look like to be quoted back in an error: a typo, never a pasted secret
QUOTABLE_NAME = re.compile(r"[A-Za-z0-9_-]{1,32}")

BACKEND_KEY = "backend"
PYTHON_KEY = "python"
CLAUDE_CODE_KEY = "claude_code"
AGENT_SDK_KEY = "agent_sdk"
COMMAND_KEY = "command"
MODEL_KEY = "model"
MAX_BUDGET_KEY = "maxBudgetUsd"
API_KEY_KEY = "apiKey"
MAX_TURNS_KEY = "maxTurns"


class SettingsError(Exception):
    """The file is there and cannot be used; the message names it and the key, never the value."""


@dataclass(frozen=True)
class ClaudeCodeSettings:
    """The `claude_code` block: the CLI of a Claude subscription."""

    command: tuple[str, ...] = (DEFAULT_CLAUDE_COMMAND,)  # the program and its leading arguments, never split by a shell
    model: str = ""  # empty: the CLI's own default
    max_budget_usd: float | None = None


@dataclass(frozen=True)
class AgentSdkSettings:
    """The `agent_sdk` block: the Claude Agent SDK on an API key."""

    api_key: str = ""  # empty: ANTHROPIC_API_KEY
    model: str = ""
    max_turns: int | None = None
    max_budget_usd: float | None = None


@dataclass(frozen=True)
class Settings:
    backend: str = DEFAULT_BACKEND
    python: str = ""  # the interpreter of the tool server; empty: agentchat_backends picks one
    claude_code: ClaudeCodeSettings = field(default_factory=ClaudeCodeSettings)
    agent_sdk: AgentSdkSettings = field(default_factory=AgentSdkSettings)


def _reject_unknown(path: Path, where: str, data: dict[str, Any], known: tuple[str, ...]) -> None:
    for key in data:
        if key not in known:
            shown = key if QUOTABLE_NAME.fullmatch(key) else "(not shown)"
            raise SettingsError(f"{path}: unknown key '{where}{shown}' (known: {', '.join(known)})")


def _string(path: Path, where: str, data: dict[str, Any], key: str, default: str = "") -> str:
    value = data.get(key, default)
    if not isinstance(value, str):
        raise SettingsError(f"{path}: '{where}{key}' must be a string")
    return value


def _number(path: Path, where: str, data: dict[str, Any], key: str, integer: bool) -> float | int | None:
    """A positive number (a whole one when `integer`); null or no key means not set."""
    value = data.get(key)
    if value is None:
        return None
    # bool is an int in Python: `true` is not a count
    kind = int if integer else (int, float)
    if isinstance(value, bool) or not isinstance(value, kind) or value <= 0:
        raise SettingsError(f"{path}: '{where}{key}' must be a positive {'whole number' if integer else 'number'} or null")
    return value


def _block(path: Path, data: dict[str, Any], key: str) -> dict[str, Any]:
    block = data.get(key, {})
    if not isinstance(block, dict):
        raise SettingsError(f"{path}: '{key}' must be an object")
    return block


def _command(path: Path, block: dict[str, Any]) -> tuple[str, ...]:
    value = block.get(COMMAND_KEY, DEFAULT_CLAUDE_COMMAND)
    if isinstance(value, str):
        value = [value]
    if not isinstance(value, list) or not value or not all(isinstance(part, str) and part for part in value):
        raise SettingsError(f"{path}: '{CLAUDE_CODE_KEY}.{COMMAND_KEY}' must be a program name or a list of arguments, none of them empty")
    return tuple(value)


def _claude_code(path: Path, data: dict[str, Any]) -> ClaudeCodeSettings:
    block = _block(path, data, CLAUDE_CODE_KEY)
    where = f"{CLAUDE_CODE_KEY}."
    _reject_unknown(path, where, block, (COMMAND_KEY, MODEL_KEY, MAX_BUDGET_KEY))
    return ClaudeCodeSettings(
        command=_command(path, block),
        model=_string(path, where, block, MODEL_KEY),
        max_budget_usd=_number(path, where, block, MAX_BUDGET_KEY, integer=False),
    )


def _agent_sdk(path: Path, data: dict[str, Any]) -> AgentSdkSettings:
    block = _block(path, data, AGENT_SDK_KEY)
    where = f"{AGENT_SDK_KEY}."
    _reject_unknown(path, where, block, (API_KEY_KEY, MODEL_KEY, MAX_TURNS_KEY, MAX_BUDGET_KEY))
    return AgentSdkSettings(
        api_key=_string(path, where, block, API_KEY_KEY),
        model=_string(path, where, block, MODEL_KEY),
        max_turns=_number(path, where, block, MAX_TURNS_KEY, integer=True),
        max_budget_usd=_number(path, where, block, MAX_BUDGET_KEY, integer=False),
    )


def load_settings(path: Path | None = None, log=print) -> Settings:
    """The settings of the file. No file is the defaults (the fake backend), said in a log line so the sidecar still starts; a file that does not
    parse, is not an object, names an unknown backend or key, or holds a block or a value of the wrong shape is a SettingsError, never a silent fallback."""
    path = LOCAL_SETTINGS if path is None else path
    if not path.is_file():
        log(f"no {path.name} ({path}): the default settings, the {DEFAULT_BACKEND} backend")
        return Settings()
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise SettingsError(f"{path}: cannot be read: {error}") from error
    if not isinstance(data, dict):
        raise SettingsError(f"{path}: must hold a JSON object")
    _reject_unknown(path, "", data, (BACKEND_KEY, PYTHON_KEY, CLAUDE_CODE_KEY, AGENT_SDK_KEY))
    backend = data.get(BACKEND_KEY, DEFAULT_BACKEND)
    if backend not in BACKENDS:
        shown = f" {backend!r}" if isinstance(backend, str) and QUOTABLE_NAME.fullmatch(backend) else ""
        raise SettingsError(f"{path}: '{BACKEND_KEY}'{shown} is not one of {', '.join(BACKENDS)}")
    return Settings(
        backend=backend,
        python=_string(path, "", data, PYTHON_KEY),
        claude_code=_claude_code(path, data),
        agent_sdk=_agent_sdk(path, data),
    )
