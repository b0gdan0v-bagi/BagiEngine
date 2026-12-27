"""The short texts of the editor's own MCP server: what `tools/list` of `assets/mcp/editor.json` says of a tool.

Only `export_mcp.py` reads this file. The docstrings of `bagi_mcp.py` stay the text of the local server and the gateway; what a model of
the editor's own server needs beyond one line (answer shapes, rules, error codes) is the guide topic `tools` (`guide/tools.md`, a `## <tool>` section per
tool). The budget of both texts is a ctest (`tools/control/CLAUDE.md`, "The editor's own MCP server"). Standard library only.
"""

from dataclasses import dataclass, field
from typing import Any

MAX_DESCRIPTION = 160
MAX_NOTE = 80
MAX_NEXT = 120

# The note of an argument that several tools share
TREE_LIMIT = "1 to 5000, default 500"
LIST_PATH = "ends at the list: elements, elements[0].children"
DOC_LIST_PATH = "ends at the list: sprites, elements[0].children"
DOC_NODE = "node file: below its node"
FILE_COMPONENT = "node file: a component type"


@dataclass(frozen=True)
class Text:
    """A tool's one-sentence description and the notes of the arguments whose name does not say it.

    `next` is the call that likely follows, which the server adds to a successful object answer of the tool (not to `tools/list`); with `next_when`, the
    name of an answer member, only when that member is there and is neither null nor false.
    """

    description: str
    arguments: dict[str, str] = field(default_factory=dict)
    next: str = ""
    next_when: str = ""

    def __post_init__(self) -> None:
        if len(self.description) > MAX_DESCRIPTION:
            raise ValueError(f"a description is at most {MAX_DESCRIPTION} characters, this has {len(self.description)}: {self.description}")
        for name, note in self.arguments.items():
            if len(note) > MAX_NOTE:
                raise ValueError(f"the note of `{name}` is at most {MAX_NOTE} characters, this has {len(note)}: {note}")
        if len(self.next) > MAX_NEXT:
            raise ValueError(f"a next is at most {MAX_NEXT} characters, this has {len(self.next)}: {self.next}")
        if self.next_when and not self.next:
            raise ValueError(f"next_when `{self.next_when}` has no next")


TEXTS: dict[str, Text] = {
    "scene_tree": Text(
        "Lists the active scene's nodes with ids and components.",
        {"limit": TREE_LIMIT},
    ),
    "scene_find": Text(
        "Finds nodes by name, component or a field's value.",
        {"name": "a part of the name", "field": "a path in `component`; needs `value`", "limit": TREE_LIMIT},
        next="scene_get reads a found node's component.",
    ),
    "scene_get": Text(
        "Reads a component or field; a body's live speed.",
        {"path": "x, color.r; none: every saved field"},
    ),
    "scene_set": Text(
        "Writes a field, unsaved; vector 'x,y,z'; rotation degrees too.",
        {"path": "x, color, elements[0].width"},
        next="Several fields or a whole element: edit scene_snapshot's JSON and give it to scene_put.",
    ),
    "scene_set_node": Text("Sets a node's draw layer; higher draws above."),
    "scene_add_node": Text(
        "Adds a node; without `parent`, below the scene root.",
        {"components": "as in scene_snapshot"},
        next="scene_set changes a field, scene_add_component adds one more component.",
    ),
    "scene_remove_node": Text("Removes a node and what is below it."),
    "scene_move_node": Text("Moves a node below another.", {"parent": "null is the scene root"}),
    "scene_rename_node": Text("Renames a node; its path changes."),
    "scene_duplicate_node": Text(
        "Copies a subtree as '<name> (copy)'; `node` is its path.",
        {"step": "{x,y}", "columns": "a grid, with rowStep"},
        next="scene_set or scene_rename_node changes the copy.",
    ),
    "scene_add_component": Text(
        "Adds a component with default fields.",
        {"component": "from list_types"},
        next="scene_set writes its fields, scene_get reads them.",
    ),
    "scene_remove_component": Text("Removes a node's component."),
    "scene_move_component": Text("Reorders a node's scripts, which run in order.", {"to": "new place, from 0"}),
    "scene_list_insert": Text(
        "Adds a default element, or `value`, to a component's list.",
        {"path": LIST_PATH, "at": "position from 0; none: the end", "type": "class, for a list of several", "value": "as scene_snapshot shows one"},
        next="scene_set writes one field of it; several: edit scene_snapshot's JSON and give it to scene_put.",
    ),
    "scene_list_remove": Text("Removes an element of a component's list."),
    "scene_snapshot": Text(
        "Reads a node and all below as exact JSON, for scene_put.",
        {"node": "none: the scene root", "depth": "0: the node alone; none: all"},
    ),
    "scene_put": Text(
        "Makes a node match a snapshot, all or nothing. A child without `id` is new; what a given children or components list omits is removed.",
        {"node": "null is the scene root", "snapshot": "from scene_snapshot"},
    ),
    "scene_import_layout": Text(
        "Makes or updates a layout .glb's nodes by name; read `skipped`.",
    ),
    "undo": Text("Undoes steps of the scene's history, or of a document's."),
    "redo": Text("Redoes what undo undid."),
    "history": Text("Lists the newest undo steps."),
    "scene_save": Text("Saves the scene to its file."),
    "content_validate": Text(
        "Checks the scene, a document or the project; writes nothing.",
        {"cook": "also cook, before a save", "project": "not with document"},
    ),
    "doc_list": Text(
        "Lists the content documents.",
        {"kind": "scene, nodeFile, config, library, uiDocument, material or appDocument", "scope": "app (default), editor or all"},
    ),
    "doc_open": Text(
        "Opens a content file as a document.",
        {"create": "new file; words and paths: doc_list creatable", "of": "a material's shader"},
        next="The row's id is the `document` of doc_get and doc_set.",
    ),
    "doc_get": Text("Reads one value of a document.", {"node": DOC_NODE}),
    "doc_set": Text("Writes one value of a document; in memory until doc_save."),
    "doc_put": Text(
        "Replaces a value, object, list or element of a document by JSON.",
        {"value": "JSON as doc_snapshot shows it", "component": FILE_COMPONENT},
    ),
    "doc_list_insert": Text(
        "Adds an element to a document's list.",
        {
            "path": DOC_LIST_PATH,
            "value": "as a file holds it; none: a default one",
        },
    ),
    "doc_list_remove": Text("Removes an element of a document's list."),
    "doc_snapshot": Text("Reads a document, or what an address names, as JSON."),
    "doc_save": Text("Saves a document to its file."),
    "list_types": Text(
        "Lists type names: groups with no argument, rows with `base` or `query`.",
        {
            "base": "only types derived from it",
            "query": "substring of a type, field or help text",
            "limit": "rows, 1 to 200",
            "fields": "extra: parent, purpose, icon, abstract, creatable, fields, methods",
        },
    ),
    "describe_type": Text("Describes a type: bases, fields, ranges.", {"fields": "methods, allEvents, derived, help, example"}),
    "editor_state": Text("Lists the editor's documents and unsaved changes."),
    "script_list": Text("Lists the Luau script files."),
    "script_read": Text("Reads a Luau script file."),
    "script_write": Text(
        'Writes a Luau script; first guide("scripts") and script_guide.',
        {"path": "assets/...luau", "text": "the file, or the new piece", "old": "found once"},
    ),
    "script_reload": Text("Reloads changed scripts."),
    "script_log": Text("Reads script output and errors.", {"mark": "`next` of an answer"}),
    "script_guide": Text("The Luau script API and UI element paths.", {"type": "one type; none: the index"}),
    "scenario_list": Text("Lists playtest scenarios; `name` reads one."),
    "scenario_write": Text("Writes a scenario; first guide(\"playtest\").", {"text": "the whole file"}),
    "scenario_run": Text(
        "Plays one scenario, or all; answers `job`.",
        {"name": "none: all", "update": "writes reference pictures"},
        next="job_status(id, wait=30) on `job`; its `result` is the report.",
        next_when="job",
    ),
    "editor_selection": Text("The person's selection; `primary` is their \"this\"."),
    "viewport_screenshot": Text("The Viewport's picture: no gizmos or panels."),
    "editor_changes": Text("Lists agent changes not kept or reverted."),
    "editor_change_settle": Text("Keeps or reverts an editor_changes row, or all."),
    "project_history": Text("Lists restore points, or one's files."),
    "project_restore": Text("Restores project files to a point.", {"paths": "none: all"}),
    "asset_list": Text(
        "Lists content files by path.",
        {"kind": "Texture, Model, Node, ...", "limit": "1 to 500, default 200"},
    ),
    "asset_import": Text(
        "Copies a picture, sound, font, model or .r16 into assets/.",
        {"source": "file or folder", "person_agreed": "they agreed"},
        next="`path` is what scene_set or doc_set writes into a field.",
    ),
    "asset_make": Text(
        "Makes a simple PNG, WAV or flat .r16 in assets/; never replaces.",
        {"kind": "circle, ring, square, rounded, triangle, star; beep, hit, coin; heightmap", "color": "#RRGGBB"},
    ),
    "asset_delete": Text(
        "Deletes an assets/ file: only yours, or on request.",
    ),
    "model_check": Text("Checks a .glb as import would.", {"source": "absolute path, or assets/..."}),
    "model_make_lods": Text("Writes levels of detail into an assets/ .glb.", {"levels": "1 removes them"}),
    "terrain_edit": Text(
        "Reshapes a .r16 by `ops`, or `undo`; first guide(\"tools\").",
        {"ops": "{op: level|noise|hill|flat|road, ...}", "tile_size": "{x,y}"},
    ),
    "terrain_paint": Text(
        "Paints a terrain weight map PNG; first guide(\"tools\").",
        {"rules": "{layer, where: fill|slope|height|circle|road, ...}"},
    ),
    "editor_commands": Text(
        "Lists editor commands: groups, rows, or one row.",
        {"query": "words of a row's label"},
    ),
    "editor_command": Text(
        "Runs a command row as a click; `ran` means sent, not changed. Long: `job`.",
        next="`job`: job_status(id, wait=30), never without wait. No `job`: `watch` says why.",
        next_when="started",
    ),
    "editor_panels": Text(
        "Lists panels and their places, or reads one's fields.",
        {"id": "a panel id; none: the list", "since": "`version`: waits for a change"},
    ),
    "editor_panel_set": Text("Sets one field of an open panel."),
    "job_status": Text(
        "Reads a job of editor_command or scenario_run.",
        {"wait": "seconds to wait"},
    ),
    "job_cancel": Text("Asks a job to cancel."),
    "job_list": Text("Lists the jobs, the running first."),
    "artgen_state": Text("Art generation: sign-in, presets, the run, its variants; first guide(\"art\")."),
    "artgen_generate": Text(
        "Orders pictures, a sound or a 3D model of a preset.",
        {"preset": "a name of artgen_state's", "count": "1 to 16, default 4", "reference": "{mode, image, weight?}", "provider": "gpu or comfyui"},
        next="artgen_state shows the run; ask again every few seconds until it ends.",
    ),
    "artgen_cancel": Text("Cancels the art run in work."),
    "artgen_accept": Text(
        "Writes a variant into the app: a picture as `sprite`, else `name`.",
        {"clip": "an app's sound to replace"},
    ),
    "artgen_inbox": Text("Art that has arrived; first guide(\"art\").", {"choice": "chosen, rejected, none"}),
    "artgen_sources": Text("Where art can be made and which is the default; first guide(\"art\").", {"target": "comfyui or gpu: the new default"}),
    "play": Text(
        "Starts the app on the open scene; no scene save until stop.",
        {"paused": "true holds it, false releases"},
        next="It runs between calls: play(paused=true) holds it so step is exact; editor_command play.timeScale 0.05..8 sets speed.",
    ),
    "stop": Text("Stops the app; scenes are as at play."),
    "step": Text(
        "Runs frames. The app runs between calls unless play(paused=true) holds it.",
        {"frames": "1 to 36000; at most 1800 a call", "dt": "ignored here"},
    ),
    "walk_to": Text(
        "Walks a character there, running frames.",
        {"target": "or give `to`", "to": "{x,y,z}", "timeout": "game s, 30, max 60"},
    ),
    "state_dump": Text("Saves the playing app's moment to a file.", {"path": "ends in .state.xml"}),
    "state_load": Text("Returns the app to a state_dump file."),
    "status": Text("Clock, playState, runMode, window and log counts."),
    "frame_stats": Text("Cost of the last frames: times, draws, allocations.", {"frames": "1 to 240"}),
    "frame_costs": Text("The heaviest sources of one 3D frame.", {"sort": "triangles or drawCalls"}),
    "render_quality_preview": Text("Previews a quality level.", {"level": "or off"}),
    "script_profile": Text("Where scripts spend time, while enabled."),
    "script_state": Text(
        "Reads or sets a running script's self.",
        {"member": "a path: score, dir.x, turns[1]", "script": "with several: this or index"},
    ),
    "screenshot": Text("Picture of the editor window.", {"max_size": "longer side, default 1024"}),
    "device_screenshot": Text("Screen of export.runOnDevice."),
    "audio_state": Text("Recent sounds, music and levels of the app."),
    "audio_set": Text("Sets a volume or mute.", {"bus": "master, sfx, music or ui", "volume": "0 to 1"}),
    "ui_tree": Text("The app UI of the active scene, as last drawn."),
    "ui_click": Text(
        "Presses a button, toggle, slider or tree node.",
        {"canvas": "when the name repeats", "at": "0 to 1 across; sets a slider", "node": "a key of tree `name`", "select": "add, remove, toggle, range"},
    ),
    "ui_back": Text("Presses Back in the app."),
    "ui_type": Text("Types into an app text field: clicks `name`, else the focused one.", {"keys": "Enter, Backspace, SelectAll, ..."}),
    "click_at": Text(
        "Clicks a point of the app.",
        {"space": "output (default) or scene units", "button": "left (default), right or middle"},
    ),
    "drag_at": Text("Drags to to_x, to_y, as click_at."),
    "scene_click": Text("Clicks a 3D node of the app by name."),
    "scene_pick": Text("Names the node at x, y (0 to 1) of viewport_screenshot."),
    "key_down": Text("Holds a key of the app until key_up.", {"key": "Space, Left, A"}),
    "key_up": Text("Releases a key."),
    "input_action": Text("Presses or holds an action, or sets an axis, by name.", {"state": "press (default), down, up", "value": "axis: -1 to 1"}),
    "mouse_move": Text("Moves or locks the mouse."),
    "input_play": Text(
        "Plays keys, actions, frames; no clicks.",
        {"steps": "{key|name, value?, hold?, wait?, times?}"},
    ),
    "input_state": Text("The mapped actions and axes, held or not."),
    "log_mark": Text("A mark of the log now, for log_since."),
    "log_since": Text(
        "Warnings and errors logged since a mark.",
        {"mark": "0 is the start", "level": "warning or error"},
    ),
    "guide": Text(
        "How to use these tools; read it first.",
        {"topic": "content, tools, commands, ...", "recipe": "a name howto gives"},
    ),
    "howto": Text("Searches recipes, commands and types."),
}


def apply(tools: list[dict[str, Any]]) -> list[dict[str, Any]]:
    """The tools with the description of their row and the notes of its arguments; a tool with no row keeps its own text.

    A row of a tool that is not listed, or a note for an argument the tool lacks, is an error: the table must not say what is not served.
    """
    names = {tool["name"] for tool in tools}
    missing = sorted(TEXTS.keys() - names)
    if missing:
        raise ValueError(f"texts for tools that are not served: {', '.join(missing)}")
    result = []
    for tool in tools:
        text = TEXTS.get(tool["name"])
        if text is None:
            result.append(tool)
            continue
        properties = tool["inputSchema"].get("properties", {})
        absent = sorted(text.arguments.keys() - properties.keys())
        if absent:
            raise ValueError(f"{tool['name']} has no argument {', '.join(absent)}")
        noted = {name: {**schema, "description": text.arguments[name]} if name in text.arguments else schema for name, schema in properties.items()}
        row = {**tool, "description": text.description, "inputSchema": {**tool["inputSchema"], "properties": noted}}
        if text.next:
            row["next"] = text.next
        if text.next_when:
            row["nextWhen"] = text.next_when
        result.append(row)
    return result
