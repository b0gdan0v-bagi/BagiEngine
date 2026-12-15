"""What the agent may use: the names of its tools and the built-in tools of Claude Code it never gets.

The one list the tool server (agentchat_mcp.py), the backends and the tests read. It imports nothing: a backend loads it in a process that
may have no `mcp`. A tool is allowed by being listed here, never by a prompt to the model (tools/agentchat/CLAUDE.md, "The agent's tools").
"""

# The name the model's program gives the server, so its tools are `mcp__bagi__<tool>`
SERVER_NAME = "bagi"
TOOL_PREFIX = f"mcp__{SERVER_NAME}__"

# The content editing tools of tools/control/bagi_mcp.py (tools/control/CLAUDE.md, "Content editing") and the readers a model needs before it writes.
# The `script_*` ones are the only way the agent writes code: a `.luau` under assets/, which the editor's own path check holds it to.
# No screenshot: it is the editor window; the Viewport's picture is `viewport_screenshot` of the context tools.
CONTENT_TOOLS = (
    "scene_tree",
    "scene_get",
    "scene_set",
    "scene_set_node",
    "scene_add_node",
    "scene_remove_node",
    "scene_move_node",
    "scene_rename_node",
    "scene_add_component",
    "scene_remove_component",
    "scene_list_insert",
    "scene_list_remove",
    "scene_snapshot",
    "scene_put",
    "undo",
    "redo",
    "history",
    "scene_save",
    "content_validate",
    "doc_list",
    "doc_open",
    "doc_get",
    "doc_set",
    "doc_snapshot",
    "doc_save",
    "list_types",
    "describe_type",
    "schema",
    "editor_state",
    "script_list",
    "script_read",
    "script_write",
    "script_reload",
    "script_log",
)

# The tools that write the scene (or a document the scenes read): the editor's call gate gives them to the owner of an open edit group alone, so the
# tool server opens the turn's group before the first of them (agentchat_group.py). `accept_image` is not one: it writes assets and the library, no scene command.
# A test compares this list with `kWriteMethods` of SceneControlGroup.cpp.
SCENE_WRITE_TOOLS = (
    "scene_set",
    "scene_set_node",
    "scene_add_node",
    "scene_remove_node",
    "scene_move_node",
    "scene_rename_node",
    "scene_add_component",
    "scene_remove_component",
    "scene_list_insert",
    "scene_list_remove",
    "scene_put",
    "doc_set",
)

# The tools the editor refuses while a group is open, its owner included, and `script_run`, whose Play ends a group: the server commits the turn's
# group before them
GROUP_ENDING_TOOLS = ("undo", "redo", "scene_save", "doc_save", "script_run")

# The tools of agentchat_artgen.py over the editor's art session
ARTGEN_TOOLS = ("generate_image", "generate_status", "accept_image")

# What writing a script needs beyond the control methods of CONTENT_TOOLS (bagi_scripts.py, agentchat_scripts.py)
SCRIPT_TOOLS = ("script_guide", "script_run")

# What the agent may ask for besides editing: the editor's selection and the Viewport's picture (control methods of the same names),
# a picture of a variant of the current art run and the game's docs (agentchat_files.py)
CONTEXT_TOOLS = ("editor_selection", "viewport_screenshot", "view_variant", "game_docs")

# How to use the tools, for a model that has no file of the repository. Served with no editor connected
GUIDE_TOOLS = ("guide",)

# What a client of the remote gateway gets: no art tool (the art service of the editor's machine), no file tool, which opens a file on the
# gateway's own disk at a path the other end names, and no script tool: nothing at the other end of a network writes the editor's code
REMOTE_CONTEXT_TOOLS = ("editor_selection", "viewport_screenshot")
REMOTE_TOOLS = tuple(name for name in CONTENT_TOOLS if not name.startswith("script_")) + REMOTE_CONTEXT_TOOLS + GUIDE_TOOLS

# A method of the editor's own server only: the log tail and the Viewport capture's path it answers are this machine's, which the remote
# gateway's client never sees
EDITOR_CONTEXT_TOOLS = ("editor_context",)

# What the editor's own MCP server gets (tools/control/export_mcp.py), for a program on the editor's machine: the scripts too, but no `script_run`
# (it does not play the game), and no art or file tool, which the Python sidecar has to serve
APP_TOOLS = CONTENT_TOOLS + ("script_guide",) + REMOTE_CONTEXT_TOOLS + EDITOR_CONTEXT_TOOLS + GUIDE_TOOLS

ALLOWED_TOOLS = tuple(f"{TOOL_PREFIX}{name}" for name in CONTENT_TOOLS + ARTGEN_TOOLS + SCRIPT_TOOLS + CONTEXT_TOOLS + GUIDE_TOOLS)

# Every built-in tool of Claude Code that reads or writes files, runs a program, reaches the network or starts another agent
DENIED_BUILT_INS = (
    "Bash",
    "Read",
    "Write",
    "Edit",
    "MultiEdit",
    "Glob",
    "Grep",
    "WebFetch",
    "WebSearch",
    "Task",
    "NotebookEdit",
    "TodoWrite",
    "BashOutput",
    "KillShell",
    "SlashCommand",
    "ExitPlanMode",
)
