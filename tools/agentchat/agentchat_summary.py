"""The one-line texts of the transcript's tool rows (a call's input, a result), shared by the real backends.

A tool row is one line in the Chat panel: whitespace collapses, a long text is cut with an ellipsis, so a snapshot of a scene never floods the
panel. The editor cuts again to its own limit; this one is only for a row that reads well.
"""

import json
from typing import Any

from agentchat_tools import TOOL_PREFIX

MAX_SUMMARY_CHARS = 120
ELLIPSIS = "…"


def tool_label(name: str) -> str:
    """The name a row shows: our own tools without the `mcp__bagi__` prefix, any other name as it is."""
    return name.removeprefix(TOOL_PREFIX)


def _one_line(text: str, limit: int = MAX_SUMMARY_CHARS) -> str:
    line = " ".join(text.split())
    return line if len(line) <= limit else line[: limit - len(ELLIPSIS)].rstrip() + ELLIPSIS


def summarize_input(value: Any) -> str | None:
    """What a call was given, as compact JSON on one line; None for no input at all."""
    if value is None or value == {} or value == []:
        return None
    try:
        text = json.dumps(value, ensure_ascii=False, separators=(",", ":"), default=str)
    except (TypeError, ValueError):
        text = str(value)
    return _one_line(text)


def summarize_result(content: Any) -> str | None:
    """What a tool answered: a string, or a list of blocks whose text parts are joined; None when there is no text."""
    if isinstance(content, str):
        text = content
    elif isinstance(content, list):
        parts = [block.get("text", "") if isinstance(block, dict) else str(block) for block in content]
        text = " ".join(part for part in parts if isinstance(part, str))
    elif content is None:
        return None
    else:
        text = str(content)
    line = _one_line(text)
    return line or None
