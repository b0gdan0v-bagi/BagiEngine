"""The names of what the editor's own MCP server serves, and the built-in tools of Claude Code its chat never gets.

The one list that tools/control/bagi_native_mcp.py, tools/control/export_mcp.py and the sidecar of tools/agentchat/ read. It imports nothing: a
backend loads it in a process that may have no `mcp`. A tool is allowed by being listed here, never by a prompt to the model
(tools/control/CLAUDE.md, "The editor's own MCP server").
"""

# The name the model's program gives the server, so its tools are `mcp__bagi__<tool>`
SERVER_NAME = "bagi"

# The content editing tools of tools/control/bagi_mcp.py (tools/control/CLAUDE.md, "Content editing") and the readers a model needs before it writes.
# The `script_*` ones are the only way the agent writes code: a `.luau` under assets/, which the editor's own path check holds it to.
# No screenshot here: it is the editor window and only the editor's own server serves it (EDITOR_RUN_TOOLS); the Viewport's picture is `viewport_screenshot`.
CONTENT_TOOLS = (
    "scene_tree",
    "scene_find",
    "scene_get",
    "scene_set",
    "scene_set_node",
    "scene_add_node",
    "scene_remove_node",
    "scene_move_node",
    "scene_rename_node",
    "scene_duplicate_node",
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
    "scene_duplicate_node",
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

# The command table of the editor and the models of its panels (control methods of the same names): the rows the menus, the toolbar and the palette run,
# and the fields their panels show. A panel field is no scene edit, so neither panel tool is a write or ends a group
COMMAND_TOOLS = ("editor_commands", "editor_command", "editor_panels", "editor_panel_set")

# The long operations a command started (control methods of the same names, `control-jobs-api.md`): a job is no scene edit, so none of them writes or ends a group
JOB_TOOLS = ("job_status", "job_cancel", "job_list")

# The content files by kind and a file of this machine brought into `assets/` (control methods of the same names, registered with `asset_open` by the
# Asset Inspector widget): neither is a scene edit, so neither writes the scene or ends a group. Editor-only: the sidecar and the gateway serve no such method
ASSET_TOOLS = ("asset_list", "asset_import")

# Playing, looking at the game and its log: control methods of the same names. Never `quit`, `call_method`, `set_property`, `batch`, `pause`, `resume`,
# `set_time_scale`, `record_*` or `log_subscribe`: nothing here is safe to hand to an agent without a stop rule or a stream the MCP does not have
EDITOR_RUN_TOOLS = ("play", "stop", "step", "status", "screenshot", "ui_tree", "log_mark", "log_since")

# What ends an open edit group of the editor's own chat: a Play commits it, and a command may do the same or move the history. The sidecar's tool
# server does not serve these, so it keeps GROUP_ENDING_TOOLS alone
NATIVE_GROUP_ENDING_TOOLS = ("play", "stop", "editor_command")

# How to use the tools, for a model that has no file of the repository. Served with no editor connected
GUIDE_TOOLS = ("guide",)

# The search over the guide's recipes: the editor's own server alone serves it, with no editor connected like `guide`
HOWTO_TOOLS = ("howto",)

# CONTENT_TOOLS the editor's own server leaves out: the whole reflection is 285 KB, so its `list_types` and `describe_type` answer in tiers and the
# sidecar and the gateway keep `schema`
NATIVE_OMITTED_TOOLS = ("schema",)

# What the editor's own MCP server gets, for a program on the editor's machine: the scripts too, and the commands and the play of the editor itself (no
# `script_run`: it plays for the sidecar), but no art or file tool, which the Python sidecar has to serve
APP_TOOLS = (
    tuple(name for name in CONTENT_TOOLS if name not in NATIVE_OMITTED_TOOLS)
    + ("script_guide",)
    + ASSET_TOOLS
    + EDITOR_CONTEXT_TOOLS
    + COMMAND_TOOLS
    + JOB_TOOLS
    + EDITOR_RUN_TOOLS
    + GUIDE_TOOLS
    + HOWTO_TOOLS
)

# The tools only the sidecar of tools/agentchat/ serves (its art run, its script runner, its file tools): with the tools of the local server and
# APP_TOOLS they are every tool a text of the editor's own server could name wrongly. A test holds the list to the sidecar's own (test_export_mcp.py)
SIDECAR_ONLY_TOOLS = ("script_run", "game_docs", "view_variant", "generate_image", "generate_status", "accept_image")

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
