"""The guide of the script API that every server with script tools answers: the prose of guide/scripts.md and the program's `script_guide` text.

Takes `call(method, params)`, so it is tested without a server or a program and imports no `mcp`. The list of the API and the types come from
the running program (LuauHost/ScriptGuide.h), so they name what this game really has.
"""

from pathlib import Path
from typing import Any, Callable

from bagi_guide import without_keywords

GUIDE_FILE = Path(__file__).resolve().parent / "guide" / "scripts.md"

Call = Callable[[str, dict[str, Any]], Any]


def script_guide(call: Call, type: str = "") -> str:
    """With no `type` the prose and the index of the game's API, else the annotation of that type and of its ancestors."""
    text = call("script_guide", {"type": type})["text"]
    if type:
        return text
    return f"{without_keywords(GUIDE_FILE.read_text(encoding='utf-8').strip())}\n\n{text}"
