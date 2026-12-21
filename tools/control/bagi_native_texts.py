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
NODE = "path or id"
INDEX = "of that type, from 0"
DOCUMENT = "id from doc_list"
CHILD_INDEX = "child position; none: last"
TREE_LIMIT = "1 to 5000, default 500"
FIELD_PATH = "x, color.r, elements[0].text"
LIST_PATH = "ends at the list: elements, elements[0].children"
DOC_LIST_PATH = "ends at the list: sprites, elements[0].children"
DOC_NODE = "scene: path or id; node file: below its node"
FILE_NODE = "node file: below its node"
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
        "Lists the active scene's nodes depth first: path, id, layer, name, components.",
        {"limit": TREE_LIMIT},
    ),
    "scene_find": Text(
        "Finds nodes by name, component or a field's value.",
        {"name": "text the node's name contains", "field": "a path in `component`; needs `value`", "limit": TREE_LIMIT},
        next="scene_get reads a found node's component.",
    ),
    "scene_get": Text(
        "Reads a component of a node, or one field of it.",
        {"node": NODE, "component": "e.g. TransformComponent", "index": INDEX, "path": "x, color.r; none: every saved field"},
    ),
    "scene_set": Text(
        "Writes one field of a component; the scene stays unsaved.",
        {"node": NODE, "component": "e.g. TransformComponent", "index": INDEX, "path": FIELD_PATH},
    ),
    "scene_set_node": Text("Sets a node's draw layer; a higher one is drawn above.", {"node": NODE}),
    "scene_add_node": Text(
        "Adds an empty node; without `parent`, below the scene root.",
        {"parent": NODE, "index": CHILD_INDEX},
        next="scene_add_component gives the new node its components.",
    ),
    "scene_remove_node": Text("Removes a node and what is below it.", {"node": NODE}),
    "scene_move_node": Text("Moves a node below another.", {"node": NODE, "parent": "path or id; null is the scene root", "index": CHILD_INDEX}),
    "scene_rename_node": Text("Renames a node; a path through the old name may then mean another node.", {"node": NODE}),
    "scene_duplicate_node": Text(
        "Copies a node with all below it and answers the copy.",
        {"node": NODE, "name": "none: 'Name (copy)'"},
        next="scene_set or scene_rename_node changes the copy.",
    ),
    "scene_add_component": Text(
        "Adds a component with default fields.",
        {"node": NODE, "component": "a creatable type, from list_types"},
        next="scene_set writes its fields, scene_get reads them.",
    ),
    "scene_remove_component": Text("Removes a component of a node by its type.", {"node": NODE, "index": INDEX}),
    "scene_list_insert": Text(
        "Inserts a default element into a list of a component.",
        {"node": NODE, "index": INDEX, "path": LIST_PATH, "at": "position from 0; none: the end", "type": "class, for a list of several"},
    ),
    "scene_list_remove": Text(
        "Removes an element of a list of a component.",
        {"node": NODE, "index": INDEX, "path": LIST_PATH, "at": "position from 0"},
    ),
    "scene_snapshot": Text(
        "Reads a node and all below it as exact JSON, to edit and give to scene_put.",
        {"node": "path or id; none: the scene root", "depth": "0: the node alone; none: all"},
    ),
    "scene_put": Text(
        "Makes a node and all below it match an edited snapshot, all or nothing.",
        {"node": "path or id; null is the scene root", "snapshot": "from scene_snapshot"},
    ),
    "undo": Text("Undoes steps of the scene's history, or of a document's.", {"steps": "how many, default 1", "document": DOCUMENT + "; none: the scene"}),
    "redo": Text("Redoes undone steps of the scene's history, or of a document's.", {"steps": "how many, default 1", "document": DOCUMENT + "; none: the scene"}),
    "history": Text("Lists the newest history steps of the scene, or of a document.", {"limit": "default 50", "document": DOCUMENT + "; none: the scene"}),
    "scene_save": Text("Writes the active scene to its file."),
    "content_validate": Text(
        "Checks the scene, a document or the whole project; writes nothing.",
        {"cook": "also cook; use before a save", "document": DOCUMENT + "; none: the scene", "project": "every scene and document"},
    ),
    "doc_list": Text(
        "Lists the content documents: id, kind, path, whether unsaved.",
        {"kind": "scene, nodeFile, config, library, uiDocument, material or appDocument", "scope": "app (default), editor or all"},
    ),
    "doc_open": Text(
        "Opens a content file; the answered `id` is the `document` of the doc tools.",
        {"path": "as doc_list gives it"},
        next="The row's id is the `document` of doc_get and doc_set.",
    ),
    "doc_get": Text("Reads one value of a document.", {"document": DOCUMENT, "path": FIELD_PATH, "node": DOC_NODE, "index": INDEX}),
    "doc_set": Text("Writes one value of a document; in memory until doc_save.", {"document": DOCUMENT, "path": FIELD_PATH, "node": DOC_NODE, "index": INDEX}),
    "doc_put": Text(
        "Replaces a value, object, list or element of a document by JSON.",
        {"document": DOCUMENT, "value": "JSON as doc_snapshot shows it", "node": FILE_NODE, "component": FILE_COMPONENT},
    ),
    "doc_list_insert": Text(
        "Adds an element to a list of a document.",
        {
            "document": DOCUMENT,
            "path": DOC_LIST_PATH,
            "at": "position from 0; none: the end",
            "type": "class, for a list of several",
            "value": "as a file holds it; none: a default one",
            "node": FILE_NODE,
            "component": FILE_COMPONENT,
        },
    ),
    "doc_list_remove": Text(
        "Removes an element of a list of a document.",
        {"document": DOCUMENT, "path": DOC_LIST_PATH, "at": "position from 0", "node": FILE_NODE, "component": FILE_COMPONENT},
    ),
    "doc_snapshot": Text("Reads a document, or what an address names, as JSON.", {"document": DOCUMENT, "node": DOC_NODE}),
    "doc_save": Text("Writes a document's unsaved edits to its file.", {"document": DOCUMENT}),
    "list_types": Text(
        "Lists type names in tiers: groups with no argument, rows with `base` or `query`.",
        {
            "base": "only types derived from this one",
            "query": "substring of a type, field or help text",
            "limit": "rows, 1 to 200",
            "fields": "extra: parent, purpose, icon, abstract, creatable, fields, methods",
        },
    ),
    "describe_type": Text("Describes a type: bases, fields and their ranges.", {"fields": "extra: methods, allEvents, derived, help"}),
    "editor_state": Text("Lists the editor's documents and their unsaved changes."),
    "script_list": Text("Lists the Luau script files."),
    "script_read": Text("Reads a Luau script file.", {"path": "assets/...luau"}),
    "script_write": Text(
        "Writes a whole Luau script file, with no undo; read script_guide first.",
        {"path": "assets/...luau", "text": "the whole file"},
    ),
    "script_reload": Text("Reloads changed script files into the running code."),
    "script_log": Text("Reads what scripts printed and their errors.", {"mark": "the `next` of a script_log answer"}),
    "script_guide": Text("The Luau script API and UI element paths.", {"type": "one type; none: the overview"}),
    "editor_selection": Text("What the person selected; `primary` is the node they mean by \"this\"."),
    "viewport_screenshot": Text("Picture of the Viewport: the app without gizmos or panels."),
    "asset_list": Text(
        "Lists the app's content files, sorted by path.",
        {"kind": "Texture, Font, Sound, Model, UiDocument, Node, Config, ...", "limit": "1 to 500, default 200"},
    ),
    "asset_import": Text(
        "Copies a picture, sound, font or model into assets/; never replaces a file.",
        {"source": "absolute path", "folder": "under assets/", "name": "without extension", "sprite": "picture only: a sprite of this name"},
        next="`path` is what scene_set or doc_set writes into a field.",
    ),
    "asset_delete": Text(
        "Deletes a file of assets/ for good: only one you made or were told to remove.",
        {"path": "assets/..."},
    ),
    "model_check": Text("Checks a .glb with the engine's import; imports nothing.", {"source": "absolute path, or assets/..."}),
    "editor_commands": Text(
        "Lists editor commands (menus, toolbar, palette): groups, rows, or one row.",
        {"query": "words of a row's label", "id": "one row, read in full"},
    ),
    "editor_command": Text(
        "Runs a command row as a click; `ran` means sent, not changed. A long one answers `job`.",
        {"id": "a row id from editor_commands", "argument": "only for a row that takes one"},
        next="`job`: job_status(id, wait=30), never without wait. No `job`: `watch` says why.",
        next_when="started",
    ),
    "editor_panels": Text(
        "Lists the editor's panels, or reads one panel's controls and values.",
        {"id": "a panel id; none: the list", "since": "a `version` read before: waits for a change"},
    ),
    "editor_panel_set": Text("Sets one field of an open panel, as typing does."),
    "job_status": Text(
        "Reads a job of editor_command: state, progress, lines, result.",
        {"wait": "seconds to wait for the end, instead of looping"},
    ),
    "job_cancel": Text("Asks a job to cancel."),
    "job_list": Text("Lists the jobs, the running first."),
    "play": Text(
        "Starts the app on the open scene; no scene save until stop.",
        next="The app runs between calls too: editor_command play.pause (a toggle, stop releases) makes step exact; stop ends it.",
    ),
    "stop": Text("Stops the app; scenes are as at play."),
    "step": Text(
        "Runs frames. The app runs between calls too unless editor_command play.pause (a toggle, stop releases) holds it.",
        {"frames": "1 to 36000; keep to hundreds", "dt": "ignored here"},
    ),
    "status": Text("The editor's clock, playState, runMode, window and log counts."),
    "screenshot": Text("Picture of the whole editor window.", {"max_size": "longer side in pixels, default 1024"}),
    "ui_tree": Text("The app UI of the active scene, as last drawn."),
    "ui_click": Text("Presses a button, toggle or slider of the playing app.", {"canvas": "when the name repeats", "at": "0 to 1 across the width; sets a slider"}),
    "click_at": Text(
        "Clicks a point of the playing app.",
        {"space": "output (default, as outputRect) or scene units", "button": "left (default), right or middle"},
    ),
    "log_mark": Text("A mark of the log now, for log_since."),
    "log_since": Text(
        "Warnings and errors logged since a mark.",
        {"mark": "from log_mark; 0 is the start", "level": "\"warning\" (warnings and errors) or \"error\""},
    ),
    "guide": Text(
        "How to use these tools; read it first.",
        {"topic": "content, tools, commands, ...", "recipe": "a section, by the name howto gives"},
    ),
    "howto": Text("Searches the recipes, editor commands and types for what to do."),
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
