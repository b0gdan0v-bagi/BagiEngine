"""Makes the backend the settings name (tools/agentchat/CLAUDE.md, "Backends") and the command that starts the tool server the model gets."""

import importlib
import sys
from collections.abc import Callable
from pathlib import Path

from agentchat_backend import Backend
from agentchat_fake import FakeBackend
from agentchat_settings import BACKENDS, Settings

AGENTCHAT_DIR = Path(__file__).resolve().parent
REPOSITORY_ROOT = AGENTCHAT_DIR.parents[1]
TOOL_SERVER = AGENTCHAT_DIR / "agentchat_mcp.py"
VENV_PYTHONS = (Path(".venv") / "bin" / "python", Path(".venv") / "Scripts" / "python.exe")

# The real backends, imported when they are chosen so a machine without the SDK still starts the sidecar on another backend:
# name -> (module, class, the Settings field that holds its block)
REAL_BACKENDS = {
    "claude_code": ("agentchat_claude_code", "ClaudeCodeBackend", "claude_code"),
    "agent_sdk": ("agentchat_agent_sdk", "AgentSdkBackend", "agent_sdk"),
}


def default_python(root: Path = REPOSITORY_ROOT) -> str:
    """The interpreter of the tool server when the settings name none: the checkout's .venv (it has `mcp`) when it exists, else the sidecar's own."""
    for relative in VENV_PYTHONS:
        candidate = root / relative
        if candidate.is_file():
            return str(candidate)
    return sys.executable


def tool_server_command(settings: Settings, host: str, port: int) -> list[str]:
    """The program and arguments that start the tool server on the editor's control port; both real backends hand it to the model's program."""
    python = settings.python or default_python()
    return [python, str(TOOL_SERVER), "--host", host, "--port", str(port)]


def make_backend(name: str, settings: Settings, host: str, port: int, log: Callable[[str], None] = print) -> Backend:
    """The backend `name`. A real one gets its block of the settings, the tool server command and `log`, and says by `configuration_problem`
    when it cannot work; it is made either way. An unknown name is a ValueError (settings and the command line refuse it before)."""
    if name == "fake":
        return FakeBackend()
    if name not in REAL_BACKENDS:
        raise ValueError(f"unknown backend {name!r}, expected one of {', '.join(BACKENDS)}")
    module_name, class_name, field = REAL_BACKENDS[name]
    backend_class = getattr(importlib.import_module(module_name), class_name)
    return backend_class(getattr(settings, field), tool_server_command(settings, host, port), log)
