"""The short texts of the editor's own MCP server: what `tools/list` of `assets/mcp/editor.json` says of a tool.

Only `export_mcp.py` reads this file. The docstrings of `bagi_mcp.py` stay the text of the local server, the gateway and the sidecar; what a model of
the editor's own server needs beyond one line (answer shapes, rules, error codes) is the guide topic `tools` (`guide/tools.md`, a `## <tool>` section per
tool). The budget of both texts is a ctest (`tools/control/CLAUDE.md`, "The editor's own MCP server"). Standard library only.
"""

from dataclasses import dataclass, field
from typing import Any

MAX_DESCRIPTION = 160
MAX_NOTE = 80

# The note of an argument that several tools share
NODE = "a node path (string) or id (number), as scene_tree lists them"
INDEX = "which of several of that type, from 0"
DOCUMENT = "id of a document, from doc_list"
DOC_NODE = "scene or node file: a node path or id, as scene_tree lists them"
DOC_ONLY = "scene or node file only"
LIST_PATH = "path that ends at the list: elements, elements[0].children"
EDIT_PATH = "address: field names joined by dots, [i] for a list element"


@dataclass(frozen=True)
class Text:
    """A tool's one-sentence description and the notes of the arguments whose name does not say it."""

    description: str
    arguments: dict[str, str] = field(default_factory=dict)

    def __post_init__(self) -> None:
        if len(self.description) > MAX_DESCRIPTION:
            raise ValueError(f"a description is at most {MAX_DESCRIPTION} characters, this has {len(self.description)}: {self.description}")
        for name, note in self.arguments.items():
            if len(note) > MAX_NOTE:
                raise ValueError(f"the note of `{name}` is at most {MAX_NOTE} characters, this has {len(note)}: {note}")


TEXTS: dict[str, Text] = {
    "scene_tree": Text(
        "Lists the nodes of the active scene depth first: path, id, layer, name and component types.",
        {"limit": "most nodes, 1 to 5000, default 500", "node": "list only this node and what is below it"},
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
    ),
    "scene_remove_node": Text("Removes a node and what is below it; one history step.", {"node": NODE}),
    "scene_move_node": Text(
        "Moves a node below another; `parent` is required and null is the scene root; one history step.",
        {"node": NODE, "parent": "a node path or id; null is the scene root", "index": "place among its children; none: the last"},
    ),
    "scene_rename_node": Text("Renames a node; paths through the old name may name another node after.", {"node": NODE}),
    "scene_add_component": Text(
        "Adds a component of a creatable type with its default fields; scene_set then writes them.",
        {"node": NODE, "type": "a creatable type, from list_types"},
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
    "undo": Text("Takes back steps of the scene's edit history, or of one document's.", {"steps": "how many, default 1", "document": DOCUMENT + "; none: the scene"}),
    "redo": Text("Re-applies undone steps of the scene's edit history, or of one document's.", {"steps": "how many, default 1", "document": DOCUMENT + "; none: the scene"}),
    "history": Text(
        "Lists the newest steps of the scene's edit history, oldest first, or of one document's.",
        {"limit": "most steps, default 50", "document": DOCUMENT + "; none: the scene"},
    ),
    "scene_save": Text("Writes the active scene to its file; refused while an edit group is open."),
    "content_validate": Text(
        "Checks the active scene or a document as a whole, unsaved edits included; writes nothing.",
        {"cook": "also run the cook; use it before a save", "document": DOCUMENT + "; none: the scene"},
    ),
    "doc_list": Text(
        "Lists the content documents the editor can edit: id, kind, path and whether unsaved.",
        {"kind": "scene, nodeFile, config, library, uiDocument or material"},
    ),
    "doc_open": Text("Opens an existing content file and answers its row; the row's id is the `document` of the other doc tools.", {"path": "virtual path of a doc_list row"}),
    "doc_get": Text(
        "Reads one value of a document by its address.",
        {"document": DOCUMENT, "path": EDIT_PATH, "node": DOC_NODE, "component": DOC_ONLY, "index": INDEX},
    ),
    "doc_set": Text(
        "Writes one value of a document as one history step; it stays in memory until doc_save.",
        {"document": DOCUMENT, "path": EDIT_PATH, "value": "the new value", "node": DOC_NODE, "component": DOC_ONLY, "index": INDEX},
    ),
    "doc_snapshot": Text(
        "Reads a document, or what an address names, as JSON.",
        {"document": DOCUMENT, "path": EDIT_PATH, "node": DOC_NODE, "component": DOC_ONLY, "index": INDEX},
    ),
    "doc_save": Text("Writes the unsaved edits of a document to its file.", {"document": DOCUMENT}),
    "list_types": Text(
        "Lists the reflected type names that scene_add_component, scene_list_insert and a snapshot take as `type`.",
        {"base": "only types derived from this one", "creatable": "only types a factory can make", "recursive": "false: direct ones only; default true"},
    ),
    "describe_type": Text("Describes one reflected type: fields, ranges, bases, derived types and events.", {"name": "a type name, from list_types"}),
    "schema": Text("The whole reflection as data; big, so list_types and describe_type are the cheaper reads."),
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
        result.append({**tool, "description": text.description, "inputSchema": {**tool["inputSchema"], "properties": noted}})
    return result
