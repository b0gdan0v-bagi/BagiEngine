#!/usr/bin/env python3
"""Writes assets/mcp/editor.json: what the editor's own MCP server (C++) serves, taken from the Python definitions, which stay the source
(tools/control/CLAUDE.md, "The editor's own MCP server").

    .venv/bin/python tools/control/export_mcp.py [--check]

`--check` writes nothing: exit 0 when the file is what would be written, 1 when it is not, 77 without `mcp`.
"""

import argparse
import asyncio
import inspect
import json
import sys
from pathlib import Path
from typing import Any

CONTROL_DIR = Path(__file__).resolve().parent
ENGINE_ROOT = CONTROL_DIR.parents[1]
sys.path.insert(0, str(CONTROL_DIR))
sys.path.insert(0, str(ENGINE_ROOT / "tools" / "agentchat"))

OUTPUT = ENGINE_ROOT / "assets" / "mcp" / "editor.json"

# `run` of a tool: the C++ server calls the control method of the tool's name, except for these two kinds
RUN_CALL = "call"
RUN_GUIDE = "guide"  # answered from the file's guide topics, with no editor
RUN_IMAGE = "image"  # the method's `png_base64` is answered as an image content
IMAGE_TOOLS = ("viewport_screenshot",)
# The arguments the control method names otherwise
RENAMES = {"viewport_screenshot": {"max_size": "maxSize"}}

EXIT_FRESH = 0
EXIT_STALE = 1
EXIT_SKIPPED = 77


def build() -> dict[str, Any]:
    """The content of the file. Imports `mcp`, so the caller can tell an interpreter without it from a failure."""
    import agentchat_mcp
    import agentchat_prompt
    import bagi_guide
    import bagi_hints
    from agentchat_tools import DENIED_BUILT_INS, GROUP_ENDING_TOOLS, GUIDE_TOOLS, SCENE_WRITE_TOOLS, SERVER_NAME

    # The gateway's own list, so a client sees the same schemas from either server; listing calls no tool, so there is no link
    server = agentchat_mcp.build_server(agentchat_mcp.REMOTE, lambda: None)
    tools = []
    for tool in asyncio.run(server.list_tools()):
        tools.append(
            {
                "name": tool.name,
                # Python 3.13 strips a docstring's indentation and older ones keep it: the file must not depend on who wrote it
                "description": inspect.cleandoc(tool.description or ""),
                "inputSchema": tool.model_dump(mode="json", by_alias=True)["inputSchema"],
                "run": RUN_GUIDE if tool.name in GUIDE_TOOLS else RUN_IMAGE if tool.name in IMAGE_TOOLS else RUN_CALL,
                "renames": RENAMES.get(tool.name, {}),
                "writes": tool.name in SCENE_WRITE_TOOLS,
                "endsGroup": tool.name in GROUP_ENDING_TOOLS,
            }
        )
    return {
        "server": SERVER_NAME,
        "instructions": agentchat_mcp.REMOTE_INSTRUCTIONS,
        "chat": {"instructions": agentchat_mcp.CHAT_INSTRUCTIONS, "systemPrompt": agentchat_prompt.load(sidecar=False)},
        "tools": tools,
        "guide": {topic: bagi_guide.read(topic, bagi_guide.EDITOR) for topic in bagi_guide.topics(bagi_guide.EDITOR)},
        "hints": bagi_hints.HINTS,
        "deniedBuiltIns": list(DENIED_BUILT_INS),
    }


def render(content: dict[str, Any]) -> str:
    return json.dumps(content, sort_keys=True, indent=2, ensure_ascii=False) + "\n"


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Writes assets/mcp/editor.json from the Python tool definitions")
    parser.add_argument("--check", action="store_true", help="write nothing, exit 1 when the file is stale")
    arguments = parser.parse_args(argv)
    try:
        text = render(build())
    except ModuleNotFoundError as error:
        if (error.name or "").split(".")[0] != "mcp":
            raise
        print(f"skipped: {error} (install tools/control/requirements.txt)", file=sys.stderr)
        return EXIT_SKIPPED
    if not arguments.check:
        OUTPUT.parent.mkdir(parents=True, exist_ok=True)
        OUTPUT.write_text(text, encoding="utf-8", newline="\n")
        return EXIT_FRESH
    if OUTPUT.is_file() and OUTPUT.read_text(encoding="utf-8") == text:
        return EXIT_FRESH
    print(f"{OUTPUT} is stale: run `python tools/control/export_mcp.py` with the venv's interpreter and commit the file", file=sys.stderr)
    return EXIT_STALE


if __name__ == "__main__":
    sys.exit(main())
