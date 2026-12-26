"""What every server with script tools answers for `script_guide`: the program's text, and with no type one line in front of it.

How a script runs is the guide topic `scripts`, which `guide` serves, so it is not repeated here: an agent reads each text once.
Takes `call(method, params)`, so it is tested without a server or a program and imports no `mcp`. The list of the API and the types come from
the running program (LuauHost/ScriptGuide.h), so they name what this app really has.
"""

from typing import Any, Callable

# In front of the index of the API; export_mcp.py writes it into the table of the editor's own server
INDEX_HEAD = 'How a script runs and a worked example: guide("scripts"). The index of this app\'s API follows.'

Call = Callable[[str, dict[str, Any]], Any]


def script_guide(call: Call, type: str = "") -> str:
    """With no `type` the index of the app's API, else the annotation of that type and of its ancestors."""
    text = call("script_guide", {"type": type})["text"]
    return text if type else f"{INDEX_HEAD}\n\n{text}"
