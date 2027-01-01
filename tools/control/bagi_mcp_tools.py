"""What a profile may serve: the names of the tools, by kind, and the built-in tools of Claude Code an agent never gets.

The one list the tool server (bagi_mcp_profiles.py), export_mcp.py and the tests read. It imports nothing, so a process with no `mcp` can load it. A tool
is served by being listed here, never by a prompt to the model (tools/control/CLAUDE.md, "The tool profiles").
"""

# The name of the server a client sees, so its tools are `mcp__bagi__<tool>` in Claude Code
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
    "scene_move_component",
    "scene_list_insert",
    "scene_list_remove",
    "scene_snapshot",
    "scene_put",
    "scene_import_layout",
    "undo",
    "redo",
    "history",
    "scene_save",
    "content_validate",
    "sheet_read",
    "doc_list",
    "doc_open",
    "doc_get",
    "doc_set",
    "doc_put",
    "doc_list_insert",
    "doc_list_remove",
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
# table of the editor's own server marks them `writes`. A test compares this list with `kWriteMethods` of SceneControlGroup.cpp.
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
    "scene_move_component",
    "scene_list_insert",
    "scene_list_remove",
    "scene_put",
    "scene_import_layout",
    "doc_set",
    "doc_put",
    "doc_list_insert",
    "doc_list_remove",
)

# The tools the editor refuses while a group is open, its owner included: a server that holds a group commits it before them
GROUP_ENDING_TOOLS = ("undo", "redo", "scene_save", "doc_save")

# What writing a script needs beyond the control methods of CONTENT_TOOLS (bagi_scripts.py)
SCRIPT_TOOLS = ("script_guide",)

# The playtest scenarios of the project, control methods of the same names (`control-scenario-api.md`). Editor-only: the gateway runs nothing
SCENARIO_TOOLS = ("scenario_list", "scenario_write", "scenario_run")

# The editor's selection and the Viewport's picture (control methods of the same names): the context every served profile has
EDITOR_CONTEXT_TOOLS = ("editor_selection", "viewport_screenshot")

# The command table of the editor and the models of its panels (control methods of the same names): the rows the menus, the toolbar and the palette run,
# and the fields their panels show. A panel field is no scene edit, so neither panel tool is a write or ends a group
COMMAND_TOOLS = ("editor_commands", "editor_command", "editor_panels", "editor_panel_set")

# What agents changed and nobody has kept or reverted (control methods of the same names): the list the person sees, read and settled
CHANGE_TOOLS = ("editor_changes", "editor_change_settle")

# The restore points of the open project's files, read and gone back to (control methods of the same names)
HISTORY_TOOLS = ("project_history", "project_restore")

# What an agent or a person wrote about the open project, read and written a section at a time (control methods `project_notes` and `project_note_write`).
# Like the restore points, no tool of the gateway, which edits content alone
NOTE_TOOLS = ("project_notes", "project_note_write")

# A calculation sheet written out as a file: LaTeX, or a filled report template (control method `sheet_export`). Like the notes, no tool of the gateway, which
# edits content alone
EXPORT_TOOLS = ("sheet_export",)

# The long operations a command started (control methods of the same names, `control-jobs-api.md`): a job is no scene edit, so none of them writes or ends a group
JOB_TOOLS = ("job_status", "job_cancel", "job_list")

# The content files by kind, a file of this machine brought into `assets/`, a simple one made there, one of the app's deleted, the check and the levels of detail of a model file, and the edit of a height map
# and the painting of its weight map (control methods of the same names, registered with `asset_open` by the Asset Inspector widget): none is a scene edit, so none writes the scene or ends a group.
# Editor-only: the gateway serves no such method
ASSET_TOOLS = ("asset_list", "asset_import", "asset_make", "asset_delete", "model_check", "model_make_lods", "terrain_edit", "terrain_paint")

# Art from the owner's GPU machine or the art service, control methods of the same names (`control-artgen-api.md`), registered by the Generate panel's
# model. Editor-only: the gateway serves no art. Signing in has no method, so it stays the person's
ART_TOOLS = ("artgen_state", "artgen_generate", "artgen_cancel", "artgen_accept", "artgen_inbox", "artgen_sources")

# Those of ART_TOOLS that write what an edit group covers (a node's sprite, clip or model under `useOnSelected`), so the table marks them `writes`
ART_WRITE_TOOLS = ("artgen_accept",)

# Playing, saving and loading a moment of it, looking at the app and its log: control methods of the same names. Never `quit`, `call_method`, `set_property`, `batch`, `pause`, `resume`,
# `set_time_scale`, `record_*` or `log_subscribe`: nothing here is safe to hand to an agent without a stop rule or a stream the MCP does not have
EDITOR_RUN_TOOLS = (
    "play",
    "stop",
    "step",
    "walk_to",
    "state_dump",
    "state_load",
    "status",
    "frame_stats",
    "frame_costs",
    "render_quality_preview",
    "script_profile",
    "script_state",
    "screenshot",
    "device_screenshot",
    "audio_state",
    "audio_set",
    "ui_tree",
    "ui_click",
    "ui_back",
    "ui_type",
    "click_at",
    "drag_at",
    "scene_click",
    "scene_pick",
    "key_down",
    "key_up",
    "input_action",
    "mouse_move",
    "input_play",
    "input_state",
    "log_mark",
    "log_since",
)

# What else ends an open edit group of a client of the editor's own server: a Play (a scenario run plays) commits it, a load of a dump drops the edits of the run, a
# command may do either, and an open group is neither listed nor reverted by the changes tools
NATIVE_GROUP_ENDING_TOOLS = ("play", "stop", "state_load", "scenario_run", "editor_command", "editor_changes", "editor_change_settle", "project_restore")

# What a client of the remote gateway gets: no art tool (the art service of the editor's machine), no file tool, which opens a file on the gateway's own disk
# at a path the other end names, and no script tool: nothing at the other end of a network writes the editor's code
REMOTE_TOOLS = tuple(name for name in CONTENT_TOOLS if not name.startswith("script_")) + EDITOR_CONTEXT_TOOLS + ("guide",)

# How to use the tools, for a model that has no file of the repository. Served with no editor connected
GUIDE_TOOLS = ("guide",)

# The search over the guide's recipes: the editor's own server alone serves it, with no editor connected like `guide`
HOWTO_TOOLS = ("howto",)

# CONTENT_TOOLS the editor's own server leaves out: the whole reflection is 285 KB, so its `list_types` and `describe_type` answer in tiers and the
# gateway keeps `schema`
NATIVE_OMITTED_TOOLS = ("schema",)

# What the editor's own MCP server gets, for a program on the editor's machine: the scripts and content files too, and the commands and the play of the
# editor itself
APP_TOOLS = (
    tuple(name for name in CONTENT_TOOLS if name not in NATIVE_OMITTED_TOOLS)
    + SCRIPT_TOOLS
    + SCENARIO_TOOLS
    + ASSET_TOOLS
    + CHANGE_TOOLS
    + HISTORY_TOOLS
    + NOTE_TOOLS
    + EXPORT_TOOLS
    + EDITOR_CONTEXT_TOOLS
    + COMMAND_TOOLS
    + JOB_TOOLS
    + ART_TOOLS
    + EDITOR_RUN_TOOLS
    + GUIDE_TOOLS
    + HOWTO_TOOLS
)

def read_job(call, id: str, wait: float, since) -> dict:
    """The control call behind the `job_status` tools, which the local server and a profile declare apart: their schemas differ."""
    params = {"id": id, "wait": wait}
    if since is not None:
        params["since"] = since
    return call("job_status", params)
