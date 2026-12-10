"""The system prompt of the agent (tools/agentchat/system_prompt.md), read from the file beside this one."""

from pathlib import Path

PROMPT_FILE = Path(__file__).resolve().parent / "system_prompt.md"


def load() -> str:
    """The prompt text. The file is part of the sidecar: a missing one is a broken checkout, so the error is the OS's own."""
    return PROMPT_FILE.read_text(encoding="utf-8").strip()
