"""What the agent may use: the names of its tools and the built-in tools of Claude Code it never gets.

The one list the tool server (agentchat_mcp.py), the backends and the tests read. It imports nothing: a backend loads it in a process that
may have no `mcp`. A tool is allowed by being listed here, never by a prompt to the model (tools/agentchat/CLAUDE.md, "The agent's tools").
"""

# The name the model's program gives the server, so its tools are `mcp__bagi__<tool>`
SERVER_NAME = "bagi"
TOOL_PREFIX = f"mcp__{SERVER_NAME}__"

# The content editing tools of tools/control/bagi_mcp.py (tools/control/CLAUDE.md, "Content editing") and the readers a model needs before it writes.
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
    "edit_begin",
    "edit_commit",
    "edit_rollback",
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
)

# The tools of agentchat_artgen.py over the editor's art session
ARTGEN_TOOLS = ("generate_image", "generate_status", "accept_image")

# What the agent may ask for besides editing: the editor's selection and the Viewport's picture (control methods of the same names),
# a picture of a variant of the current art run and the game's docs (agentchat_files.py)
CONTEXT_TOOLS = ("editor_selection", "viewport_screenshot", "view_variant", "game_docs")

ALLOWED_TOOLS = tuple(f"{TOOL_PREFIX}{name}" for name in CONTENT_TOOLS + ARTGEN_TOOLS + CONTEXT_TOOLS)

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
