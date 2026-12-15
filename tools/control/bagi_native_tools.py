"""The names of what the editor's own MCP server serves, and the built-in tools of Claude Code its chat never gets.

The one list that tools/control/bagi_native_mcp.py, tools/control/export_mcp.py and the sidecar of tools/agentchat/ read. It imports nothing: a
backend loads it in a process that may have no `mcp`. A tool is allowed by being listed here, never by a prompt to the model
(tools/control/CLAUDE.md, "The editor's own MCP server").
"""

# The name the model's program gives the server, so its tools are `mcp__bagi__<tool>`
SERVER_NAME = "bagi"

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
# sidecar's tool server opens the turn's group before the first of them (agentchat_group.py). `accept_image` is not one: it writes assets and the library,
# no scene command. A test compares this list with `kWriteMethods` of SceneControlGroup.cpp.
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

# The tools the editor refuses while a group is open, its owner included, and `script_run`, whose Play ends a group: the sidecar's server commits the
# turn's group before them
GROUP_ENDING_TOOLS = ("undo", "redo", "scene_save", "doc_save", "script_run")

# The editor's selection and the Viewport's picture (control methods of the same names): the context every served profile has
EDITOR_CONTEXT_TOOLS = ("editor_selection", "viewport_screenshot")

# How to use the tools, for a model that has no file of the repository. Served with no editor connected
GUIDE_TOOLS = ("guide",)

# What the editor's own MCP server gets, for a program on the editor's machine: the scripts too, but no `script_run` (it does not play the game), and
# no art or file tool, which the Python sidecar has to serve
APP_TOOLS = CONTENT_TOOLS + ("script_guide",) + EDITOR_CONTEXT_TOOLS + GUIDE_TOOLS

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
