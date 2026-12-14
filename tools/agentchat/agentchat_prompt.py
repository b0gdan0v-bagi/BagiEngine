"""The system prompt of the agent (tools/agentchat/system_prompt.md), read from the file beside this one.

One text serves two chats. What a `<!-- sidecar -->` ... `<!-- /sidecar -->` pair of lines encloses needs the Python sidecar (the art tools, the file
tools, `script_run`): the editor's own chat, which tools/control/export_mcp.py writes the prompt for, gets the text without it, and with what a
`<!-- editor -->` ... `<!-- /editor -->` pair encloses, which the sidecar does not get.
"""

import re
from pathlib import Path

PROMPT_FILE = Path(__file__).resolve().parent / "system_prompt.md"
_SIDECAR_ONLY = re.compile(r"^<!-- sidecar -->\n(.*?)^<!-- /sidecar -->\n", re.MULTILINE | re.DOTALL)
_EDITOR_ONLY = re.compile(r"^<!-- editor -->\n(.*?)^<!-- /editor -->\n", re.MULTILINE | re.DOTALL)


def load(sidecar: bool = True) -> str:
    """The prompt text of the sidecar, or of the editor's own chat. The file is part of the sidecar: a missing one is a broken checkout, so the error
    is the OS's own."""
    text = PROMPT_FILE.read_text(encoding="utf-8")
    text = _SIDECAR_ONLY.sub(r"\1" if sidecar else "", text)
    return _EDITOR_ONLY.sub("" if sidecar else r"\1", text).strip()
