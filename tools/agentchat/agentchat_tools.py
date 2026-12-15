"""What the sidecar's agent may use: the names of its tools and the built-in tools of Claude Code it never gets.

The one list the tool server (agentchat_mcp.py), the backends and the tests read. What the editor's own server shares with the sidecar is defined in
tools/control/bagi_native_tools.py and re-exported here, so every importer keeps one place to ask. It imports no `mcp`: a backend loads it in a process
that may have none. A tool is allowed by being listed here, never by a prompt to the model (tools/agentchat/CLAUDE.md, "The agent's tools").
"""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "control"))

from bagi_native_tools import (  # noqa: E402,F401
    APP_TOOLS,
    CONTENT_TOOLS,
    DENIED_BUILT_INS,
    EDITOR_CONTEXT_TOOLS,
    GROUP_ENDING_TOOLS,
    GUIDE_TOOLS,
    SCENE_WRITE_TOOLS,
    SERVER_NAME,
)

# The name the model's program gives the server, so its tools are `mcp__bagi__<tool>`
TOOL_PREFIX = f"mcp__{SERVER_NAME}__"

# The tools of agentchat_artgen.py over the editor's art session
ARTGEN_TOOLS = ("generate_image", "generate_status", "accept_image")

# What writing a script needs beyond the control methods of CONTENT_TOOLS (bagi_scripts.py, agentchat_scripts.py)
SCRIPT_TOOLS = ("script_guide", "script_run")

# What the agent may ask for besides editing: the editor's context tools and, of the art run and the game's files, a picture of a variant of the current
# run and the game's docs (agentchat_files.py)
CONTEXT_TOOLS = EDITOR_CONTEXT_TOOLS + ("view_variant", "game_docs")

# What a client of the remote gateway gets: no art tool (the art service of the editor's machine), no file tool, which opens a file on the
# gateway's own disk at a path the other end names, and no script tool: nothing at the other end of a network writes the editor's code
REMOTE_CONTEXT_TOOLS = EDITOR_CONTEXT_TOOLS
REMOTE_TOOLS = tuple(name for name in CONTENT_TOOLS if not name.startswith("script_")) + REMOTE_CONTEXT_TOOLS + GUIDE_TOOLS

ALLOWED_TOOLS = tuple(f"{TOOL_PREFIX}{name}" for name in CONTENT_TOOLS + ARTGEN_TOOLS + SCRIPT_TOOLS + CONTEXT_TOOLS + GUIDE_TOOLS)
