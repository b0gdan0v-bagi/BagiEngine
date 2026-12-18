"""The short texts of the editor's own MCP server: what `tools/list` of `assets/mcp/editor.json` says of a tool.

Only `export_mcp.py` reads this file. The docstrings of `bagi_mcp.py` stay the text of the local server, the gateway and the sidecar; what a model of
the editor's own server needs beyond one line (answer shapes, rules, error codes) is the guide topic `tools` (`guide/tools.md`, a `## <tool>` section per
tool). The budget of both texts is a ctest (`tools/control/CLAUDE.md`, "The editor's own MCP server"). Standard library only.
"""

from dataclasses import dataclass, field
from typing import Any

MAX_DESCRIPTION = 160
MAX_NOTE = 80
MAX_NEXT = 120

# The note of an argument that several tools share
NODE = "a node path (string) or id (number), as scene_tree lists them"
INDEX = "which of several of that type, from 0"
DOCUMENT = "id from doc_list"
DOC_NODE = "scene/node file: path or id"
DOC_ONLY = "scene/node file only"
LIST_PATH = "path that ends at the list: elements, elements[0].children"
LIST_PATH_DOC = "list path: sprites, sinks, elements[0].children, a node's components"
EDIT_PATH = "field names joined by dots, [i] for a list element"
WRITE_NODE = "node file: a path below its node"
WRITE_COMPONENT = "node file: a component type"
WRITE_INDEX = "of several of the type"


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
        "Lists the nodes of the active scene depth first: path, id, layer, name and component types.",
        {"limit": "most nodes, 1 to 5000, default 500", "node": "list only this node and what is below it"},
    ),
    "scene_find": Text(
        "Finds the nodes of the active scene by name, component or a field's value; answers as scene_tree.",
        {
            "name": "text the node's name contains",
            "component": "a type name the node holds",
            "field": "path in component; needs value",
            "value": "equals the field: number, string or bool",
            "limit": "most nodes, 1 to 5000, default 500",
        },
        next="scene_get reads a found node's component.",
    ),
    "scene_get": Text(
        "Reads a component of a node, or one field of it with `path`.",
        {"node": NODE, "component": "a type name, e.g. TransformComponent", "index": INDEX, "path": "one field: x, color.r; none: every saved field"},
    ),
    "scene_set": Text(
        "Writes one field of a component as the inspector does; the scene stays unsaved until it is saved.",
        {"node": NODE, "component": "a type name, e.g. TransformComponent", "index": INDEX, "path": "the field: x, color.r, elements[0].text", "value": "the new value"},
    ),
    "scene_set_node": Text("Sets the draw layer of a node (a higher one is drawn above); one history step.", {"node": NODE}),
    "scene_add_node": Text(
        "Adds an empty node below a parent; one history step.",
        {"parent": "a node path or id; none: the scene root", "index": "place among its children; none: the last"},
        next="scene_add_component gives the new node its components.",
    ),
    "scene_remove_node": Text("Removes a node and what is below it; one history step.", {"node": NODE}),
    "scene_move_node": Text(
        "Moves a node below another; `parent` is required and null is the scene root; one history step.",
        {"node": NODE, "parent": "a node path or id; null is the scene root", "index": "place among its children; none: the last"},
    ),
    "scene_rename_node": Text("Renames a node; paths through the old name may name another node after.", {"node": NODE}),
    "scene_duplicate_node": Text(
        "Copies a node with its components and children right after it and answers the copy; one history step.",
        {"node": NODE, "name": "name of the copy; none: 'Name (copy)'"},
        next="scene_set or scene_rename_node changes the copy.",
    ),
    "scene_add_component": Text(
        "Adds a component of a creatable type with its default fields; scene_set then writes them.",
        {"node": NODE, "component": "a creatable type, from list_types"},
        next="scene_set writes its fields, scene_get reads them.",
    ),
    "scene_remove_component": Text("Removes a component of a node by its type; one history step.", {"node": NODE, "component": "a type name", "index": INDEX}),
    "scene_list_insert": Text(
        "Inserts a default element into a list of a component, e.g. the `elements` of a canvas.",
        {
            "node": NODE,
            "component": "a type name",
            "index": INDEX,
            "path": LIST_PATH,
            "at": "position from 0; none: the end",
            "type": "a class of the list's factory, for mixed lists; else none",
        },
    ),
    "scene_list_remove": Text(
        "Removes the element at a position of a list of a component.",
        {"node": NODE, "component": "a type name", "index": INDEX, "path": LIST_PATH, "at": "position from 0"},
    ),
    "scene_snapshot": Text(
        "Reads a node and what is below it as exact JSON, to edit and give to scene_put.",
        {"node": "a node path or id; none: the scene root", "depth": "levels below the node; 0: that node alone; none: all"},
    ),
    "scene_put": Text(
        "Makes a node and what is below it match an edited snapshot, all or nothing; one history step.",
        {"node": "a node path or id; null is the scene root", "snapshot": "an entry of a scene_snapshot answer"},
    ),
    "undo": Text("Takes back steps of the scene's edit history, or of one document's; dropped: a step that no longer fits was skipped.", {"steps": "how many, default 1", "document": DOCUMENT + "; none: the scene"}),
    "redo": Text("Re-applies undone steps of the scene's edit history, or of one document's; dropped: as undo.", {"steps": "how many, default 1", "document": DOCUMENT + "; none: the scene"}),
    "history": Text(
        "Lists the newest steps of the scene's edit history, oldest first, or of one document's; a field edit names node, component and its edits (path, before, after).",
        {"limit": "most steps, default 50", "document": DOCUMENT + "; none: the scene"},
    ),
    "scene_save": Text("Writes the active scene to its file; refused while an edit group is open."),
    "content_validate": Text(
        "Checks the active scene, a document or with `project` the whole project, unsaved edits included; writes nothing.",
        {"cook": "also run the cook; use it before a save", "document": DOCUMENT + "; none: the scene", "project": "every scene and document, not with document"},
    ),
    "doc_list": Text(
        "Lists the content documents the editor can edit: id, kind, path and whether unsaved.",
        {
            "kind": "scene, nodeFile, config, library, uiDocument or material",
            "scope": "game (default: the product's), editor (the editor's own panel files) or all",
        },
    ),
    "doc_open": Text(
        "Opens an existing content file and answers its row; the row's id is the `document` of the other doc tools.",
        {"path": "virtual path of a doc_list row"},
        next="The row's id is the `document` of doc_get and doc_set.",
    ),
    "doc_get": Text(
        "Reads one value of a document by its address.",
        {"document": DOCUMENT, "path": EDIT_PATH, "node": DOC_NODE, "component": DOC_ONLY, "index": INDEX},
    ),
    "doc_set": Text(
        "Writes one value of a document as one history step; it stays in memory until doc_save.",
        {"document": DOCUMENT, "path": EDIT_PATH, "value": "the new value", "node": DOC_NODE, "component": DOC_ONLY, "index": INDEX},
    ),
    "doc_put": Text(
        "Replaces a leaf, an object, a list or an element of a document by JSON, as one history step, all or nothing.",
        {"document": DOCUMENT, "path": EDIT_PATH, "value": "JSON of the field's own types, as doc_snapshot shows", "node": WRITE_NODE, "component": WRITE_COMPONENT, "index": WRITE_INDEX},
    ),
    "doc_list_insert": Text(
        "Adds an element to a list of a document (a sprite, a sink, a screen element) as one history step.",
        {
            "document": DOCUMENT,
            "path": LIST_PATH_DOC,
            "at": "position from 0; none: the end",
            "type": "a class of the list's factory (a sink); else none",
            "value": "the new element as a file holds it; none: a default one",
            "node": WRITE_NODE,
            "component": WRITE_COMPONENT,
            "index": WRITE_INDEX,
        },
    ),
    "doc_list_remove": Text(
        "Removes the element at a position of a list of a document, as one history step.",
        {"document": DOCUMENT, "path": LIST_PATH_DOC, "at": "position from 0", "node": WRITE_NODE, "component": WRITE_COMPONENT, "index": WRITE_INDEX},
    ),
    "doc_snapshot": Text(
        "Reads a document, or what an address names, as JSON.",
        {"document": DOCUMENT, "path": EDIT_PATH, "node": DOC_NODE, "component": DOC_ONLY, "index": INDEX},
    ),
    "doc_save": Text("Writes the unsaved edits of a document to its file.", {"document": DOCUMENT}),
    "list_types": Text(
        "Lists reflected type names in tiers: groups and counts, or rows of types scene_add_component takes as `component`; scene_list_insert and snapshots as `type`.",
        {
            "base": "only types derived from this one; with none and no query: groups and counts",
            "creatable": "only types a factory can make",
            "recursive": "false: direct ones only; default true",
            "query": "substring of a type, field or help text",
            "limit": "rows, 1 to 200",
            "fields": "extra members: parent, purpose, icon, abstract, creatable, fields, methods",
        },
    ),
    "describe_type": Text(
        "Describes one reflected type: bases, the fields with their ranges and owners; more by `fields`.",
        {"name": "a type name, from list_types", "fields": "extra members: methods, allEvents, derived, help"},
    ),
    "editor_state": Text("Lists the editor's documents and whether each has unsaved changes."),
    "script_list": Text("Lists the Luau script files under assets/."),
    "script_read": Text("Reads the text of a Luau script file.", {"path": "assets/...luau, as script_list gives it"}),
    "script_write": Text(
        "Writes a whole Luau script file, new or over the old one, with no undo; read script_guide first.",
        {"path": "assets/...luau", "text": "the whole file, at most 64 KiB"},
    ),
    "script_reload": Text("Reads changed script files again and replaces the running code.", {"path": "reload only this script"}),
    "script_log": Text("Reads what scripts printed and their errors, with file and line.", {"mark": "the `next` of an earlier answer; none: every kept line"}),
    "script_guide": Text(
        "The guide of the Luau script API of this game; read it before you write a script.",
        {"type": "one type, for its fields and methods; none: the overview"},
    ),
    "editor_selection": Text("What the person has selected in the Scene Editor; `primary` is the node they mean by \"this\"."),
    "viewport_screenshot": Text(
        "A picture of the Viewport: what the game draws in the scene being edited, without gizmos, outlines or panels.",
        {"max_size": "longer side in pixels, 16 to 4096, default 1024"},
    ),
    "asset_list": Text(
        "Lists the game's content files by kind, folder or name part, sorted by path.",
        {"kind": "Texture, Font, Sound, Model, UiDocument, Node, Config, ...", "folder": "every file below this virtual folder", "limit": "1 to 500, default 200"},
    ),
    "asset_import": Text(
        "Copies a picture, sound, font or model of this machine into assets/, answers its path; never replaces a file.",
        {"source": "absolute path on this machine", "folder": "under assets/; none: by kind", "name": "without extension; none: the source's", "sprite": "picture only: its sprite entry"},
        next="`path` is what scene_set or doc_set writes into a field.",
    ),
    "model_check": Text(
        "Checks a .glb with the engine's import: counts and warnings, or why it is refused. Imports nothing.",
        {"source": "absolute path, or assets/..."},
    ),
    "editor_commands": Text(
        "Lists the editor's command rows (menus, toolbar, palette): the groups, the rows of a group or a search, or one row in full.",
        {"group": "a group of the no-argument list: its rows", "query": "words of a row's label: the rows that match", "id": "one row, read in full"},
    ),
    "editor_command": Text(
        "Runs a command row as a click does; `ran` means sent, not changed. A long row also answers `started`, `watch`, `job`.",
        {"id": "a row id from editor_commands", "argument": "a string, or a number for a number row; none for most rows"},
        next="`job`: job_status(id, wait=30), never without wait. No `job`: `watch` says why.",
        next_when="started",
    ),
    "editor_panels": Text(
        "Lists the editor's panels, or reads one panel's controls, read-outs and state; `since` waits for a change.",
        {
            "id": "a panel id: its controls and state; none: the list of panels",
            "bind": "one binding of that panel; a table's first rows too",
            "since": "a `version` read before: waits a few frames for it to move",
        },
    ),
    "editor_panel_set": Text(
        "Sets one field of an open panel as typing in it does and reads the value back.",
        {"id": "a panel id from editor_panels", "bind": "the field, from the controls of editor_panels", "value": "text or choice: string; check box: boolean; number: number"},
    ),
    "job_status": Text(
        "Reads a job that editor_command started: state, progress, lines, result. `wait` waits for the end.",
        {"id": "the `job` of editor_command", "wait": "seconds, 0 to 30; never loop without it", "since": "a `logNext` read before"},
    ),
    "job_cancel": Text("Asks a job to cancel, as the panel's Cancel does; answers its state.", {"id": "a job id"}),
    "job_list": Text("Lists the jobs, the running first."),
    "play": Text(
        "Starts the game from the scenes being edited; the scene cannot be saved until stop.",
        next="step runs frames, status reads the clock, stop brings the scenes back.",
    ),
    "stop": Text("Stops the game and brings the scenes back as they were at play."),
    "step": Text(
        "Lets the game run `frames` frames of the editor's real clock and answers the clock after them; keep it to a few hundred.",
        {"frames": "1 to 36000", "dt": "0 to 0.25 s; the editor ignores it"},
    ),
    "status": Text("The editor's clock, playState, runMode, window, engineVersion and the warnings and errors logged since its start."),
    "screenshot": Text(
        "A picture of the whole editor window, panels included; viewport_screenshot is the game alone.",
        {"max_size": "longer side in pixels, 16 to 4096, default 1024"},
    ),
    "ui_tree": Text("The in-game UI of the active scene: canvases, elements, rects and layout issues, as of the last drawn frame."),
    "log_mark": Text("A mark of the editor's log now; pass it to log_since after a run."),
    "log_since": Text(
        "The warnings and errors logged since a mark of log_mark (0 is the start): the newest 200 lines and the totals.",
        {"mark": "from log_mark; 0 is the start", "level": "\"warning\" (warnings and errors) or \"error\""},
    ),
    "guide": Text(
        "How to use these tools; read it first. `guide(\"tools\")` says what a tool takes and answers.",
        {"topic": "a topic of the start topic's list: content, tools, commands, ...", "recipe": "one section of the topic: its name as howto gives it"},
    ),
    "howto": Text(
        "Searches the guide's recipes, editor commands and types for what to do; answers up to 5 hits and where to read them.",
        {"query": "words of what you want to do"},
    ),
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
