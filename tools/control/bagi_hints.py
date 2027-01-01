"""What to do after a refusal, by the error code of the control API: the second line of the error a tool raises, and the guide topic `errors`.

The local server and the remote gateway show the same sentence, so a tool that only some of them have is followed by where it exists
(`tests/test_recipes.py`). The editor's own server has a table of its own (`hints_for(True)`): it names only tools it serves.
"""

import re

# What a sentence says after a tool that the remote gateway does not serve
LOCAL_ONLY = "only in the server that starts apps"
# After a tool that the editor's own server plays itself: it has these as well
PLAYING_ONLY = f"{LOCAL_ONLY} and in the editor's own server"
# After a tool that no other server has
NATIVE_ONLY = "only in the editor's own server"

HINTS: dict[str, str] = {
    # The program and its mode
    "no_active_app": f"No app is running, the editor shows its scenes: edit them with the content tools, or start it with the tool play ({PLAYING_ONLY}).",
    "not_controllable": f"This app has no state or actions of its own: drive it through its screen with ui_click ({PLAYING_ONLY}).",
    "not_editor": f"Only the editor can do this, and this program runs an app, not the editor: where launch_app exists ({LOCAL_ONLY}) start the program with editor=True.",
    "no_imgui": f"The program shows no editor UI: start it with launch_app and editor=True ({LOCAL_ONLY}).",
    "not_headless": f"Only a headless window can be changed, which is what launch_app opens by default ({LOCAL_ONLY}).",
    "no_object": f"The app has no such object now: an app exists only while it runs, so start it with the tool play ({PLAYING_ONLY}).",
    "unknown_method": "This program or its run mode has no such method: check what is running, the editor's methods need the editor. From node:call the target's script has no such function: check the name in its file.",
    "not_playing": f"The scenes are edited and no app runs: start it with the tool play ({PLAYING_ONLY}), then repeat the call.",
    "dump_version": f"Another build or app wrote the dump and nothing converts it: take a new one of this program with state_dump ({PLAYING_ONLY}).",
    "dump_invalid": f"The app is as it was: the message says what is wrong with the file. Take a new dump with state_dump ({PLAYING_ONLY}) rather than edit this one.",
    "dump_failed": "The dump file could not be read or written, and the message says why: check the path.",
    "not_screen_view": f"Only a running app outside the editor can be picked this way: start one with launch_app without editor ({LOCAL_ONLY}).",
    "viewport_not_shown": "Ask the person to open the Viewport panel of the editor.",
    "capture_failed": "The renderer could not give the picture; the message says why. Try again after a frame.",
    # The command table of the editor
    "unknown_command": f"No row has that id: search with editor_commands and a query ({NATIVE_ONLY}), then take the id from the list.",
    "command_denied": "This row is the person's to run, not the agent's, and the message says why: leave it, and do not look for another way to the same effect.",
    "command_unavailable": f"This editor does not offer the row: pick another one, editor_commands with an id says whether a row is available and why not ({NATIVE_ONLY}).",
    "panel_closed": "The panel of this button or field is closed: run the row the message names to open the panel, then repeat the call.",
    "open_failed": "Nothing was opened, and the message says why: the argument is kind/name of a document that exists, so take both from what the message names and repeat the call.",
    # The panels of the editor
    "unknown_panel": f"No panel has that id: editor_panels with no argument lists them ({NATIVE_ONLY}).",
    "panel_denied": "This panel or field is the person's to use, not the agent's, and the message says why: leave it, and do not look for another way to the same effect.",
    "unknown_binding": f"The panel names no such binding: editor_panels with its id lists them ({NATIVE_ONLY}), and bind is written as listed.",
    "control_disabled": f"The panel disables the field now by the state the message names: change that first, editor_panels with the id shows the state ({NATIVE_ONLY}).",
    "control_hidden": f"The panel does not show the field now by the state the message names: change that first, editor_panels with the id shows the state ({NATIVE_ONLY}).",
    "bad_value": "The value does not fit the field: send a string for a text or a choice (one of its values), a boolean for a check box, a number for a number.",
    # Files of this machine and the app's assets
    "source_not_found": "Nothing is there: the source is the absolute path of a file that exists on this machine (an import takes a folder too); ask the person for the path.",
    "unsupported_asset": "The file is not what the call takes (a picture, sound, font, model or height map of the kind its extension says): the message says what is wrong, or names the tool for a script, scene, node file, screen, material or config.",
    "asset_exists": f"The app has a file of that name: take another name, or use the path that is there (asset_list finds it); asset_import writes over it with replace=true in the spelling given, asset_make never does, terrain_paint over its picture with replace=true ({NATIVE_ONLY}).",
    "needs_consent": "Ask the person in your own words whether this file may be replaced; only when they agree, repeat the call with person_agreed=true. Otherwise import under another name.",
    "sprite_exists": "The sprite library holds that sprite name already: take another name, or use the sprite that is there.",
    "import_failed": "Nothing was kept of the import: the message says why (the disk or the sprite library), so tell the person what to fix and try again.",
    "asset_not_found": f"No file of the content has that path: take it in the letters asset_list gives ({NATIVE_ONLY}).",
    "nothing_to_undo": "No edit of this height map is held: an undo reaches the edits of this run of the editor only.",
    "file_changed": "Somebody else wrote the height map since your last edit of it: an undo would lose that, so leave it and edit from what is there.",
    "asset_protected": "The file is not one a delete or a replace takes, and the message says why: leave it, and do not look for another way to the same effect.",
    "unsaved_changes": "Unsaved edits are in the way: ask the person before you save or drop edits that are not yours, then repeat the call.",
    "asset_in_use": "The message lists what names the file: take the use out and save it, if that is yours to change, or leave the file.",
    "check_incomplete": "A file that could not be read may name this one: tell the person which, and leave the file.",
    "delete_failed": "The disk did not remove the file, and the message says why: tell the person.",
    # Jobs
    "unknown_job": f"No job has that id, or it was among the oldest finished ones and was dropped: job_list names the jobs ({NATIVE_ONLY}), and the command that started the job answered its id.",
    # Playtest scenarios
    "unknown_sheet": "sheet_read with no `sheet` names the sheets of the project.",
    "report_failed": "The message lists every problem, a template's with its line: fix the sheet or the placeholders, then call again.",
    "unknown_scenario": f"No scenario has that name: scenario_list names the ones of the project, scenario_write makes one ({PLAYING_ONLY}).",
    "bad_scenario": f"Nothing was written: the message names the line. The guide topic playtest has the format ({NATIVE_ONLY}).",
    # Walking a character
    "not_walker": f"walk_to ({NATIVE_ONLY}) moves a node with a CharacterControllerComponent and a CapsuleColliderComponent only, once the app has run a frame and made the character: add them, or run one first.",
    "no_path": f"Nothing walks there: the target has to be about the height of the ground (give `to` at ground level, not a pivot above it). Raise `reach` of walk_to ({NATIVE_ONLY}) when the target stands inside something solid, else look for what closes the way (walls and floor are static bodies).",
    "walk_stuck": "Something the path did not see holds the walker, such as a moving body: look at viewport_screenshot (only in the editor's own server), move the obstacle or walk to another point first.",
    "walk_timeout": f"The way is long or the walk slow: call walk_to ({NATIVE_ONLY}) again to go on from where the walker is, or raise `speed`.",
    # Art generation
    "artgen_busy": f"A run or a set is in work: artgen_state shows it ({NATIVE_ONLY}); wait for it to end, or artgen_cancel a run you started.",
    "artgen_no_run": f"Nothing is in work, so there is nothing to cancel: artgen_state says how the last run ended ({NATIVE_ONLY}).",
    "artgen_no_variant": f"The run holds no variant of that seed: take one from run.variants of artgen_state ({NATIVE_ONLY}); a new run replaces them.",
    "artgen_no_order": f"No order that has arrived has that id: take one from artgen_inbox ({NATIVE_ONLY}).",
    "artgen_accept_failed": "Nothing was accepted, and the message says why (the name, the app's sprite library, the selected node): fix that and accept again.",
    # Addresses
    "no_scene": "No scene is active: check what editor_state says, and that the app's scene file loads without errors.",
    "node_not_found": "List the nodes with scene_tree and take a path or id from it: a path changes when nodes are renamed or moved, an id does not survive a restart.",
    "component_not_found": "See the node's components with scene_tree and add a missing one with scene_add_component.",
    "invalid_path": "A path is field names joined by dots, [i] for a list element: read the names with scene_get or scene_snapshot.",
    "not_found": f"Nothing has that name: read what is there first, with scene_tree for a node, scene_get for a field, ui_tree for a UI element ({PLAYING_ONLY}).",
    "not_a_value": "The path ends at an object or a list: name one of its members, such as color.r, or write it whole (scene_put; a document: doc_put).",
    "not_a_list": "The path has to end at a list: read the component with scene_snapshot.",
    # Values and writes
    "unknown_type": "Take a name from list_types (creatable=True for what can be added).",
    "type_mismatch": "Send the JSON type describe_type gives the field. A list insert without `type` takes a class from list_types(base=\"UIElement\"), or \"UIComponent\" for `components`.",
    "out_of_range": "describe_type gives a field's range, and a position has to be inside the list.",
    "read_only": "This value is not written this way: change what it comes from, or the node file it belongs to (doc_open).",
    "hidden": "The field belongs to the engine and no tool writes it.",
    "interning": f"A new name is taken only while the program runs the editor: use a name the app already has, or start the editor with launch_app and editor=True ({LOCAL_ONLY}).",
    "component_exists": "The node holds it already, and only a type such as ScriptComponent allows several: write its fields with scene_set, or take it away first with scene_remove_component.",
    "generated_node": "The program makes this node while it runs and never saves it: edit what makes it, or another node.",
    "bad_snapshot": "Each part of the message starts with a place in the snapshot: fix them all, keeping the JSON type every member has in scene_snapshot.",
    "snapshot_too_large": "Pass depth, or a node lower in the tree.",
    "bad_layout": "The message says what is wrong with the file: give the virtual path of a layout .glb that is under assets/, or export the file again.",
    # Edit groups and documents
    "edit_open": f"An edit group is open: end it with edit_commit or edit_rollback ({LOCAL_ONLY}), or wait until its owner does.",
    "no_edit": f"No edit group is open: open one with edit_begin ({LOCAL_ONLY}).",
    "unknown_document": "List the documents with doc_list; a write takes one that doc_open opened.",
    "not_editable": "This kind takes no edit this way; the message says why (the scene: scene_put and scene_list_*; a material has no list: doc_put its items; a screen's `variants`: edit the file; a file with no document: guide topic content). A panel's read-out is changed by what it shows.",
    "unsupported_kind": "This kind of document has no editor now: doc_list shows what there is.",
    "save_failed": "Nothing was written; the message says why (a check of the document names what to fix; otherwise the program's log).",
    # What agents changed
    "unknown_change": f"editor_changes lists the ids as they are now ({NATIVE_ONLY}): a group that grew, was settled or was undone has another id or none.",
    "revert_blocked": "The message says why: do that first, or keep the change.",
    # Restore points
    "no_history": "Only a project folder the editor opened has restore points; an app with sources keeps its earlier versions in git.",
    # Project notes
    "no_project": "Notes belong to a project folder that the editor has open; an app with sources keeps such notes in its own repository.",
    "notes_full": "Nothing was written: shorten or join sections, or remove one by writing it with an empty text, then write again.",
    "notes_unreadable": "Nothing was read or written, and the message says why: tell the person, who has to remove the link or shorten the file.",
    # Objects and methods
    "unknown_script": "No such script: list the script files again, and reload only a script that a ScriptComponent of a scene holds.",
    "write_failed": "Nothing was written; the message says why.",
    "script_not_started": f"The script of that node has no instance yet: run a frame with the tool step ({PLAYING_ONLY}) and ask again, or fix the error the message names.",
    "unknown_root": f"The root `app` is the running app; schema lists the roots ({LOCAL_ONLY}).",
    "unknown_function": "describe_type(name, fields=[\"methods\"]) lists the methods of a type.",
    "not_callable": "describe_type(name, fields=[\"methods\"]) lists the methods of a type and which can be called. From node:call the target's script cannot run: read the `error` of each of its ScriptComponents.",
    "const_object": "The object is read only, so only a method that changes nothing can be called on it.",
    "bad_arguments": "Match the parameters describe_type(name, fields=[\"methods\"]) lists: a tool passes them by name in an object, a script in order, calling the method with `:` on its object.",
    # A script alone
    "stale_handle": "The object was removed or detached: ask for it again where you use it, with self:find, self:component, self:element or node:element, rather than keeping it.",
    "unknown_event": f"No event has that name: schema lists the global events ({LOCAL_ONLY}), describe_type(name, fields=[\"allEvents\"]) the events of a type.",
    "not_dispatchable": f"That type cannot be subscribed to by name: take an event that schema lists ({LOCAL_ONLY}).",
    "limit_exceeded": "The scripts hold too many subscriptions or new names: subscribe once in start, and do not make a new text for a name field on every frame.",
    "unsupported_type": "A script carries booleans, numbers, texts, enum names and math values: write one of these, or reach an object or a list element by its path.",
    # An app and its input
    "illegal_action": f"Take an action of list_actions as it is ({LOCAL_ONLY}).",
    "game_over": f"Start over with the tool reset ({LOCAL_ONLY}).",
    "not_clickable": f"Run a frame with the tool step, then click something that is shown and not covered ({PLAYING_ONLY}).",
    "not_text_field": f"ui_tree shows which elements are text fields ({PLAYING_ONLY}).",
    "no_focus": f"Name the field to type into with ui_type ({PLAYING_ONLY}).",
}


# What the editor's own server says where the shared sentence names a tool it lacks (it cannot start an app or open an edit
# group), is qualified by LOCAL_ONLY, or has a next call to name that only this server has. A code of HINTS whose sentence needs no change is not here:
# its qualifiers are taken out by `hints_for`
NATIVE_HINTS: dict[str, str] = {
    "not_found": "Nothing has that name: scene_snapshot lists every field and element under a node, describe_type the fields of a type, ui_tree() the UI of the shown scene.",
    "unknown_document": "A write takes an open file: doc_open it, such as doc_open(path=\"project.xml\"); a scene that is not shown is switched with editor_command(id=\"scene.open\", argument=name).",
    "not_editable": "A scene is written with the scene_* tools (scene_set, scene_put, scene_list_insert), never doc_put; for another file the message says what it takes.",
    "save_failed": "Nothing was written: while the app plays call stop() first, else the message says why (a check of the document names what to fix).",
    "not_editor": "The program runs in the Play run mode (status.runMode): editor_command(id=\"mode.toggle\") returns to the editor. Use it when you switched yourself, else tell the person.",
    "no_imgui": "The program shows no editor UI, so its panels and commands are out of reach: status says runMode, and the person has to run the editor.",
    "not_headless": "Only a headless window can be changed, and the window of this editor is the person's: leave it.",
    "not_screen_view": "The editor's screen is not the scene: scene_pick(x, y) picks over the picture of viewport_screenshot().",
    "interning": "A new name is taken only in the Editor run mode (status.runMode, a play included): use a name the app already has, or tell the person which new name is needed.",
    "edit_open": "An edit group is open and belongs to the editor or the chat: wait until its owner ends it, or ask the person to.",
    "no_edit": "No edit group is open: this server has no tool to open one, the editor or the chat does, so wait and repeat the call, or ask the person.",
    "unknown_root": "No such root: the root `app` is the running app and exists only while it plays; for anything else name the reflected type with describe_type(name) or say it is out of reach.",
    "unknown_event": "No event has that name: describe_type(name, fields=[\"allEvents\"]) lists the events of a type; if it has none to name, say the event is out of reach.",
    "not_dispatchable": "That type cannot be subscribed to by name: take an event that describe_type(name, fields=[\"allEvents\"]) lists, or say it is out of reach.",
    "illegal_action": "The app does not take that action now: this server runs no action by name, so press its button with ui_click or tell the person.",
    "game_over": "The game is over: stop() ends the play and play() starts it again from the scenes being edited.",
}

_QUALIFIER = re.compile(f" \\((?:{re.escape(PLAYING_ONLY)}|{re.escape(NATIVE_ONLY)})\\)")


def hints_for(native: bool) -> dict[str, str]:
    """The sentence of each code for a server: `HINTS` for the local server and the gateway, and for the editor's own server (`native`) the
    shared sentences without the qualifiers that say where a tool exists, since all of its tools are there, with `NATIVE_HINTS` laid over them."""
    if not native:
        return HINTS
    return {**{code: _QUALIFIER.sub("", hint) for code, hint in HINTS.items()}, **NATIVE_HINTS}


# The codes of HINTS in the groups the guide topic `errors` has a section for each (a model reads one section, not the whole list); every code of HINTS
# is in exactly one (`tests/test_recipes.py`). At most seven, so that the keywords of a section can name them
HINT_GROUPS: dict[str, tuple[str, ...]] = {
    "the program and its mode": ("no_active_app", "not_controllable", "not_editor", "no_imgui", "not_headless", "no_object", "unknown_method"),
    "a dump of the app": ("not_playing", "dump_version", "dump_invalid", "dump_failed"),
    "the picture of the app": ("not_screen_view", "viewport_not_shown", "capture_failed"),
    "the command table": ("unknown_command", "command_denied", "command_unavailable", "panel_closed", "open_failed", "unknown_job"),
    "the panels of the editor": ("unknown_panel", "panel_denied", "unknown_binding", "control_disabled", "control_hidden", "bad_value"),
    "playtest scenarios": ("unknown_scenario", "bad_scenario"),
    "walking a character": ("not_walker", "no_path", "walk_stuck", "walk_timeout"),
    "art generation": ("artgen_busy", "artgen_no_run", "artgen_no_variant", "artgen_no_order", "artgen_accept_failed"),
    "addresses": ("no_scene", "node_not_found", "component_not_found", "invalid_path", "not_found", "not_a_value", "not_a_list"),
    "types and values": ("unknown_type", "type_mismatch", "out_of_range", "read_only", "hidden", "component_exists"),
    "writes to a scene": ("interning", "generated_node", "bad_snapshot", "snapshot_too_large", "bad_layout"),
    "files of this machine": ("source_not_found", "unsupported_asset", "asset_exists", "sprite_exists", "import_failed", "nothing_to_undo", "file_changed"),
    "deleting or replacing a file": ("asset_not_found", "needs_consent", "asset_protected", "unsaved_changes", "asset_in_use", "check_incomplete", "delete_failed"),
    "edit groups and documents": ("edit_open", "no_edit", "unknown_document", "not_editable", "unsupported_kind", "save_failed"),
    "calculation sheets": ("unknown_sheet", "report_failed"),
    "what agents changed": ("unknown_change", "revert_blocked", "no_history"),
    "the project notes": ("no_project", "notes_full", "notes_unreadable"),
    "objects and methods": ("unknown_script", "write_failed", "unknown_root", "unknown_function", "not_callable", "const_object", "bad_arguments"),
    "a script alone": ("script_not_started", "stale_handle", "unknown_event", "not_dispatchable", "limit_exceeded", "unsupported_type"),
    "an app and its input": ("illegal_action", "game_over", "not_clickable", "not_text_field", "no_focus"),
}


def explain(error: Exception) -> str:
    """The text a model reads for a refusal: `error` as it is and, on a second line, what to do about its code."""
    hint = HINTS.get(getattr(error, "code", None))
    return str(error) if hint is None else f"{error}\n{hint}"
