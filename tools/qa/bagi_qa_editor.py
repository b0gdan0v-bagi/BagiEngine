"""The editor's moves over a `QaSession` of an editor run (`launch(editor=True)`): what a person does with the Scene Editor, as ImGui events.

The editor is the engine's, so an app's charter script uses this file as it is. Every name the editor shows (a window, a menu item, a button, a hidden
label) is a constant here, the one place to fix when the editor renames it. What the control API cannot do is done the way a person does it:

- **No scene method exists**, so nothing here opens a scene (an app's `reset`, in a Play, shows one in the Scene Editor) or reloads one.
- **A click is a move first.** A header or a field takes a press only when the pointer was over it in an earlier frame, so `click_item` moves, then clicks.
- **A control's name is not always its label.** The generic inspector gives a number's field the label `##<index>` (the index of the field in its component)
  and draws the name after it as an item of its own (`<name>##label_<index>`), which a drag changes the number by; so a number is found by its component
  and index (`field_label`).
- **A number is typed**: Ctrl+click on a drag field turns it into a text field (Ctrl is Cmd on macOS, which `imgui_input` means by `ctrl`), select all, text,
  Enter. A text field takes the same without the Ctrl.
- **The dirty state is not an item** ("(unsaved changes)" is text): `dirty` reads the scene document of `editor_state`, which is what the marker shows.
- **A first start shows the Viewport alone**, so a panel is opened by its menu (`open_panel`) before anything is done in it. One panel stands on the
  left at a time.
- **A panel also has a tab on the rail** at the left edge (`press_tab`): the pinned ones always, others while open. A press opens a closed panel, brings
  one behind another tab to the front and closes the one in front. "Reset to Defaults" brings back the start layout.
- **The rail's last button, "All",** opens a popup with every panel, a search field and a pin per row (`open_from_all`, `pin_from_all`). A row and a
  tab name a panel by its short label (`tab_label`), and `places` of `editor_panels` says where each stands and whether it is pinned (`panel_row`).
- **A panel's header has a button** for each place it is not at and, while it is not pinned, a pin (`press_header`). A docked panel's buttons are items of
  the dock space's window, not of the panel's, so they are found by where they stand; `shown_place` reads the place off the screen.
- **What agents changed is in cards** (`editor_changes` says which; `keep_change`, `revert_change`, `keep_file_change` press them). The calls of
  the session are an agent's, so its own writes make cards, and where no chat can be made they open the chat column.
- **A menu under the pointer opens again** after Escape, so the pointer leaves a menu before it is closed (`menu_items`).
- **A panel is as wide as the dock gave it.** `widen_left_dock` drags the splitter between the left column and the viewport, as a person would, for a
  value too long for the column. What is scrolled out of the Scene Editor's hierarchy or of the inspector under it is not `visible`.

A move that cannot do what was asked raises `SessionError` (kept in `session_errors` by the session) naming what the editor showed instead.
"""

import re
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Sequence

QA_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(QA_DIR.parent / "control"))
sys.path.insert(0, str(QA_DIR))

from bagi_session import SessionError  # noqa: E402

MENU_VIEW = "View"
MENU_BUTTON_MARK = "##mainMenu"  # ends the label of the toolbar's button that opens the popup of the menus
MENU_POPUP = "##Popup"  # starts the name of that popup's window, which lists the menus by their titles
MENU_ESCAPES = 2  # the first Escape closes the open menu, the second the popup of the menus
MENU_WINDOW_MARK = "###Menu_"  # an open menu is a window `<title>###Menu_00`; imgui_find names it by what precedes the ##, so a panel of the same title matches too
SCENE_EDITOR = "Scene Editor"
CHILD_WINDOWS = f"{SCENE_EDITOR}/"  # a child window is `<parent>/##<name>_<hash>`: the part before the ## is the parent and a slash
HIERARCHY_CHILD = "##hierarchy"
INSPECTOR_CHILD = "##inspector"
SEARCH_FIELD = "##search"
CLEAR_SEARCH_BUTTON = "clear_search"
SAVE_BUTTON = "Save"
SCENE_KIND = "scene"  # the `kind` of the scene row of `editor_state`
ADD_NODE_BUTTON = "Add Node"
NAME_FIELD = "##node_name"
LAYER_FIELD = "##node_layer"
PALETTE_QUERY_FIELD = "##query"
PALETTE_LIST_CHILD = "##list"
PALETTE_POPUP = "##Popup"  # starts the palette's window name; a panel may have a child called `##list` too
PALETTE_CHORD = ("P", ("ctrl",))  # `view.commandPalette`, rebindable
APP_PANEL_CHORD = ("G", ("ctrl", "shift"))  # `view.app`, rebindable
PALETTE_ESCAPES = 2  # the first Escape leaves the focused query field, the second closes the popup
FIELD_LABEL_FORMAT = "##{}"
ICON_ROW = re.compile("^[\ue000-\uf8ff] (?P<name>[^#]+)$")  # a hierarchy row is a Lucide glyph, a space and the node's name
FIELD_LABEL = re.compile(r"^##\d+$")
# the header of a component's card in the inspector: a Lucide glyph, a space, the type name and `##card`; of a type a node holds several of,
# the file it is of in parentheses (a script) and `###card`
COMPONENT_TYPE = re.compile("^[\ue000-\uf8ff] (?P<type>[A-Za-z_][A-Za-z0-9_]*)(?: \\((?P<instance>.*)\\))?#?##card$")
CARD_MENU_MARK = "##card_menu"  # ends the label of the "..." button on a card's header, which is neither a header nor a field
CARD_ENABLED_MARK = "##card_enabled"  # ends the label of the checkbox on a card's header, neither of those either

LEFT_DOCK_SPLITTER_OFFSET = 1.0  # from the right edge of the Scene Editor into the gap to the viewport (output pixels)
LEFT_DOCK_PRESS_Y = 400.0  # a height at which the left column is beside the viewport
LEFT_DOCK_DRAG_WIDTHS = (500.0, 700.0)  # the widths the column is dragged through, from its left edge, which the rail precedes
ROW_CLICK_OFFSET = 60.0  # a hierarchy row also holds hide and lock toggles at its right end: click near its left
ITEM_LIMIT = 500
MENU_RESET_LAYOUT = "Reset to Defaults"
TOOLBAR_CHILD = "##MainToolbar"  # the child window of the main toolbar; an app's workspace button there is labelled with the workspace's name alone
RAIL_CHILD = "##PanelRail"  # the child window of the rail; a tab there is a button labelled with the panel's tab label
LAYOUT_FRAMES = 6  # the editor builds the layout in the frames after the click, then docks the windows
# the pinned panels of the rail that `PANELS` knows (Todo has a tab too), tab label to menu item
RAIL_TABS = {"Scene": "Scene Editor", "Files": "Files", "App": "App Panel", "Generate": "Generate Art", "Console": "Console", "Profiler": "Profiler"}
# what a tab, "All" and `places` call a panel whose menu item says something else
TAB_LABELS = {**{title: label for label, title in RAIL_TABS.items()}, "File Changes": "File changes"}
ALL_TAB = "All"  # the rail's last button
ALL_QUERY_FIELD = "##panelQuery"
ALL_ROW_MARK = "##all"  # ends the label of a row of "All"
PIN_LABEL = "##pin.{}"  # the pin of a row of "All", by the panel's id
HEADER_LEFT = "##panelLeft"
HEADER_BOTTOM = "##panelBottom"
HEADER_WINDOW = "##panelWindow"
HEADER_PIN = "##panelPin"
DOCK_SPACE_CHILD = "##EditorRoot/DockSpace"  # the window that holds the header buttons of docked panels
PLACE_LEFT = "Left"  # the places as `places` of `editor_panels` names them
PLACE_BOTTOM = "Bottom"
PLACE_WINDOW = "Window"
EDGE_TOLERANCE = 1.0  # output pixels
PANEL_CLOSE_FRAMES = 12  # at the default step, longer than the fade of a closing panel, whose window is drawn until it ends
CARDS_CHILD = "##agentChanges"  # the child window that holds the cards of what agents changed, in a chat window or in the chat column's own
CARD_CHILD = "/##card_"  # one card, newest first
FILES_CARD_CHILD = "/##files_"  # the block of the files made or deleted, which can only be kept
KEEP_BUTTON = "Keep"
REVERT_BUTTON = "Revert"


@dataclass(frozen=True)
class Panel:
    """A panel with a toggle in a menu: the category menu that lists it, its item there and how `imgui_find` names its window (`contains` when the title carries
    a changing part). A category menu is built from the command table, so a new panel shows up in the menu of its category; this table needs a row for it."""

    menu: str
    menu_item: str
    window: str
    contains: bool = False


PANELS = (
    Panel("Scene", "Viewport", "Viewport"),
    Panel("Scene", "Scene Editor", SCENE_EDITOR),
    Panel("Assets", "File Changes", "File changes"),
    Panel("Assets", "Files", "Files"),
    Panel("App", "App Panel", "App"),
    Panel("Tools", "Console", "Console", contains=True),  # the title counts the errors and warnings
    Panel("Assets", "Generate Art", "Generate", contains=True),  # the window is `Generate###Generate`
    Panel("Assets", "Art Inbox", "Art Inbox"),
    Panel("Tools", "Profiler", "Profiler"),
    Panel("Tools", "Field Help", "Field Help"),
)
PANEL_MENUS = ("Scene", "Assets", "App", "Agents", "Build", "Tools")  # the menus built from the command table: one per category that has panels
VIEW_MENU_COMMANDS = ("Find...", "Preferences...", "Layouts", "Save Layout As...", "Delete Layout", MENU_RESET_LAYOUT, "Layout", "All Panels")  # View's items: no panel
CATEGORY_MENU_COMMANDS = ("Save Scene", "Play / Stop", "Pause / Resume", "Step One Frame", "New Chat...")  # items of a panel menu that open no panel


@dataclass(frozen=True)
class HierarchyRow:
    name: str
    item: dict[str, Any]


def field_label(index: int) -> str:
    """The hidden label of the `index`-th field of a component in the generic inspector (`##0` is the first reflected field)."""
    return FIELD_LABEL_FORMAT.format(index)


def click_item(session: Any, item: dict[str, Any], **click: Any) -> dict[str, Any]:
    """Moves the pointer to the centre of an `imgui_find` match, then clicks it (`mods`, `count`, `button` as `imgui_click` takes them)."""
    x, y = item["x"] + item["width"] / 2, item["y"] + item["height"] / 2
    session.imgui_input([{"type": "move", "x": x, "y": y}])
    return session.imgui_click(x=x, y=y, **click)


def find_items(session: Any, window: str | None = None, child: str | None = None, **filters: Any) -> list[dict[str, Any]]:
    """The items `imgui_find` lists in `window` (and, with `child`, only those of the child window whose name holds that text), in the order they were drawn."""
    matches = session.imgui_find(window=window, kind="item", limit=ITEM_LIMIT, **filters)["matches"]
    return [match for match in matches if child is None or child in match.get("window", "")]


def find_item(session: Any, window: str | None = None, child: str | None = None, **filters: Any) -> dict[str, Any]:
    """The one visible item, else a SessionError that lists the labels the window does show."""
    found = [item for item in find_items(session, window, child, **filters) if item["visible"]]
    if len(found) == 1:
        return found[0]
    where = f"'{window}'" if window else "the editor"
    shown = ", ".join(repr(item["label"]) for item in find_items(session, window, child) if item["label"] and item["visible"])
    raise SessionError(f"{len(found)} visible items match {filters} in {where}{f' (child {child})' if child else ''}; it shows: {shown}")


def _panel(title: str) -> Panel:
    for panel in PANELS:
        if title in (panel.menu_item, panel.window):
            return panel
    raise SessionError(f"'{title}' is not a panel this module knows: {[panel.menu_item for panel in PANELS]}")


def panel_open(session: Any, title: str) -> bool:
    """Whether the panel's window was drawn in the last frame (a closed panel, and one hidden behind another tab, draws none)."""
    panel = _panel(title)
    filters = {"label_contains": panel.window} if panel.contains else {"label": panel.window}
    return bool(session.imgui_find(kind="window", **filters)["matches"])


def menu_items(session: Any, menu: str) -> list[str]:
    """The names of a menu's items in the order it lists them (a label without its `###<id>`); the menu is closed again (Escape) when this returns."""
    button = _open_menu(session, menu)
    labels = [item["label"].split("##")[0] for item in _menu_window_items(session, menu) if item["label"]]
    session.imgui_input([{"type": "move", "x": button["x"] + button["width"] / 2, "y": button["y"] + button["height"] / 2}])
    for _ in range(MENU_ESCAPES):
        session.imgui_key("Escape")
    return labels


def view_panels(session: Any) -> tuple[list[str], list[str]]:
    """The items of the panel menus and of View that this module knows as panels, and the ones it does not know at all (a new panel, or a new command)."""
    known_names = [panel.menu_item for panel in PANELS]
    known: list[str] = []
    unknown: list[str] = []
    for menu in (*PANEL_MENUS, MENU_VIEW):
        for item in menu_items(session, menu):
            if item in known_names:
                known.append(item)
            elif item not in VIEW_MENU_COMMANDS and item not in CATEGORY_MENU_COMMANDS:
                unknown.append(item)
    return known, unknown


def open_panel(session: Any, title: str) -> None:
    """Opens a panel through the menu of its category; one that is already open is left alone (the menu item toggles). SessionError when no window shows up."""
    if panel_open(session, title):
        return
    _toggle_from_menu(session, title)
    if not panel_open(session, title):
        raise SessionError(f"the panel '{title}' did not open after {_panel(title).menu}, {_panel(title).menu_item}")


def close_panel(session: Any, title: str) -> None:
    """Closes an open panel through the menu of its category; a closed one is left alone."""
    if not panel_open(session, title):
        return
    _toggle_from_menu(session, title)
    session.step(PANEL_CLOSE_FRAMES)
    if panel_open(session, title):
        raise SessionError(f"the panel '{title}' did not close after {_panel(title).menu}, {_panel(title).menu_item}")


def _toggle_from_menu(session: Any, title: str) -> None:
    panel = _panel(title)
    _click_menu_item(session, panel.menu, panel.menu_item)


def _open_menu(session: Any, menu: str) -> dict[str, Any]:
    """Opens the popup of the toolbar's menu button and in it the menu `menu`. A tab of the rail (Scene, App) or a toolbar button of an app's workspace can
    carry the same text, so the title is read from the popup. The answer is the button."""
    button = find_item(session, child=TOOLBAR_CHILD, label_contains=MENU_BUTTON_MARK)
    click_item(session, button)
    found = [item for item in find_items(session, label=menu) if item["visible"] and item.get("window", "").startswith(MENU_POPUP)]
    if len(found) != 1:
        raise SessionError(f"{len(found)} visible menus of the menu button are called '{menu}'")
    click_item(session, found[0])
    return button


def _menu_window_items(session: Any, menu: str) -> list[dict[str, Any]]:
    """The items of the open menu `menu` (a panel with the same title is another window)."""
    return [item for item in find_items(session, menu) if MENU_WINDOW_MARK in item.get("window", "")]


def _click_menu_item(session: Any, menu: str, menu_item: str) -> None:
    _open_menu(session, menu)
    found = [item for item in _menu_window_items(session, menu) if item["visible"] and item["label"].split("##")[0] == menu_item]
    if len(found) != 1:
        shown = ", ".join(repr(item["label"].split("##")[0]) for item in _menu_window_items(session, menu) if item["label"] and item["visible"])
        raise SessionError(f"{len(found)} visible items are called '{menu_item}' in the {menu} menu; it shows: {shown}")
    click_item(session, found[0])


def press_tab(session: Any, label: str) -> None:
    """Presses the tab of the rail called `label` and waits until a panel it closes has faded."""
    click_item(session, find_item(session, child=RAIL_CHILD, label=label))
    session.step(PANEL_CLOSE_FRAMES)


def reset_layout(session: Any) -> None:
    """View, "Reset to Defaults": the start layout, with the Viewport alone and default places and widths."""
    _click_menu_item(session, MENU_VIEW, MENU_RESET_LAYOUT)
    session.step(LAYOUT_FRAMES)


def tab_label(title: str) -> str:
    """What the panel of the menu item `title` is called on its tab and in "All"."""
    return TAB_LABELS.get(title, title)


def has_tab(session: Any, title: str) -> bool:
    return any(item["visible"] for item in find_items(session, child=RAIL_CHILD, label=tab_label(title)))


def panel_row(session: Any, title: str) -> dict[str, Any]:
    """The row of the panel in `places` of `editor_panels` (`id`, `open` and, where they apply, `place`, `pinned`, `front`)."""
    answer = session.call("editor_panels", {})
    if not answer.accepted:
        raise SessionError(f"editor_panels was refused: {answer.error_code} {answer.error_message}")
    found = [row for row in answer.result["places"] if row["title"] == tab_label(title)]
    if len(found) != 1:
        raise SessionError(f"{len(found)} rows of `places` are called '{tab_label(title)}': {[row['title'] for row in answer.result['places']]}")
    return found[0]


def all_open(session: Any) -> bool:
    return bool(find_items(session, label=ALL_QUERY_FIELD))


def open_all(session: Any) -> None:
    """Opens "All" by the rail's button; an open one is left alone. Its search field has the keyboard."""
    if all_open(session):
        return
    press_tab(session, ALL_TAB)
    if not all_open(session):
        raise SessionError(f"\"{ALL_TAB}\" did not open after a press of its button on the rail")


def close_all(session: Any) -> None:
    if all_open(session):
        session.imgui_key("Escape")
    if all_open(session):
        raise SessionError(f"\"{ALL_TAB}\" is still open after Escape")


def search_all(session: Any, text: str) -> None:
    """Replaces the query of the open "All"."""
    click_item(session, find_item(session, label=ALL_QUERY_FIELD))
    session.imgui_key("A", ["ctrl"])
    session.imgui_type(text)


def all_rows(session: Any) -> list[str]:
    """The panels the open "All" lists, column by column."""
    return [item["label"].removesuffix(ALL_ROW_MARK) for item in find_items(session) if item["label"].endswith(ALL_ROW_MARK)]


def open_from_all(session: Any, title: str) -> None:
    """Presses the row of the panel in "All", which opens it or brings it to the front and closes the popup. Whether it shows is the caller's check."""
    open_all(session)
    search_all(session, tab_label(title))
    click_item(session, find_item(session, label=tab_label(title) + ALL_ROW_MARK))
    session.step(LAYOUT_FRAMES)
    if all_open(session):
        raise SessionError(f"\"{ALL_TAB}\" is still open after a press on the row of '{title}'")


def pin_from_all(session: Any, title: str) -> None:
    """Pins the panel by the pin of its row in "All" and closes the popup; a pinned one is left pinned, as a second press would unpin it."""
    row = panel_row(session, title)
    if row.get("pinned"):
        return
    open_all(session)
    search_all(session, tab_label(title))
    click_item(session, find_item(session, label=PIN_LABEL.format(row["id"])))
    session.step(1)
    close_all(session)


def _panel_window(session: Any, title: str) -> dict[str, Any] | None:
    panel = _panel(title)
    filters = {"label_contains": panel.window} if panel.contains else {"label": panel.window}
    windows = session.imgui_find(kind="window", **filters)["matches"]
    return windows[0] if windows else None


def press_header(session: Any, title: str, button: str) -> None:
    """Presses a button of the header of the panel (`HEADER_LEFT`, ...), which the panel that is seen alone has."""
    window = _panel_window(session, title)
    if window is None:
        raise SessionError(f"the panel '{title}' draws no window, so it has no header")

    def in_header(item: dict[str, Any]) -> bool:
        if item["window"] == window["label"]:
            return True
        over = window["x"] <= item["x"] < window["x"] + window["width"] and abs(item["y"] - window["y"]) <= EDGE_TOLERANCE
        return over and item["window"].startswith(DOCK_SPACE_CHILD)

    found = [item for item in find_items(session, label=button) if item["visible"] and in_header(item)]
    if len(found) != 1:
        raise SessionError(f"{len(found)} buttons '{button}' are in the header of '{title}'")
    click_item(session, found[0])
    session.step(LAYOUT_FRAMES)


def shown_place(session: Any, title: str) -> str | None:
    """Where the window of the panel stands against the Viewport's: left of it, under it, else a window of its own; None when it draws no window."""
    window, viewport = _panel_window(session, title), _panel_window(session, "Viewport")
    if window is None or viewport is None:
        return None
    if window["x"] + window["width"] <= viewport["x"] + EDGE_TOLERANCE:
        return PLACE_LEFT
    if window["y"] >= viewport["y"] + viewport["height"] - EDGE_TOLERANCE:
        return PLACE_BOTTOM
    return PLACE_WINDOW


def widen_left_dock(session: Any) -> None:
    """Drags the splitter between the left column and the viewport to the right, so that the Scene Editor is wider than it starts.

    A press needs the pointer over the splitter in an earlier frame and a drag moves a step per frame, so each stage is its own call. The splitter is
    found by the Scene Editor's window, which therefore has to be open: how wide the column starts depends on the window's size."""
    windows = session.imgui_find(kind="window", label=SCENE_EDITOR)["matches"]
    if not windows:
        raise SessionError(f"no '{SCENE_EDITOR}' window: the left dock cannot be widened")
    left = windows[0]["x"]
    x, y = left + windows[0]["width"] + LEFT_DOCK_SPLITTER_OFFSET, LEFT_DOCK_PRESS_Y
    session.imgui_input([{"type": "move", "x": x, "y": y}])
    session.step(2)
    session.imgui_input([{"type": "down"}])
    session.step(2)
    for width in LEFT_DOCK_DRAG_WIDTHS:
        session.imgui_input([{"type": "move", "x": left + width, "y": y}])
        session.step(1)
    session.imgui_input([{"type": "up"}])
    session.step(2)


def hierarchy_rows(session: Any) -> list[HierarchyRow]:
    """The node rows of the Scene Editor's hierarchy that were drawn, in drawn order (a collapsed node hides its children; one scrolled out is `visible: False`)."""
    rows = []
    for item in find_items(session, CHILD_WINDOWS, HIERARCHY_CHILD):
        match = ICON_ROW.match(item["label"])
        if match:
            rows.append(HierarchyRow(match["name"], item))
    if rows and rows[-1].name == ADD_NODE_BUTTON:
        rows.pop()
    return rows


def hierarchy_names(session: Any) -> list[str]:
    return [row.name for row in hierarchy_rows(session)]


def select_node(session: Any, name: str) -> None:
    """Selects the node called `name` by a click on its hierarchy row. A node under a collapsed one is found through the search field, which opens the way
    to its matches (and is cleared afterwards). SessionError when no row, or more than one, has the name, or when no inspector shows after the click."""
    rows = _visible_rows(session, name)
    filtered = not rows
    if filtered:
        _filter_hierarchy(session, name)
        rows = _visible_rows(session, name)
    try:
        if len(rows) != 1:
            raise SessionError(f"{len(rows)} hierarchy rows are called '{name}'; the rows drawn are {hierarchy_names(session)}")
        item = rows[0].item
        x, y = item["x"] + min(item["width"] / 2, ROW_CLICK_OFFSET), item["y"] + item["height"] / 2
        session.imgui_input([{"type": "move", "x": x, "y": y}])
        session.imgui_click(x=x, y=y)
    finally:
        if filtered:
            _clear_hierarchy_filter(session)
    if not find_items(session, CHILD_WINDOWS, INSPECTOR_CHILD, label_contains=NAME_FIELD):
        raise SessionError(f"the inspector shows no node after the click on '{name}': the node is not selectable, or the column is too narrow (`widen_left_dock`)")


def rows_matching(session: Any, text: str) -> list[str]:
    """The names of the rows the hierarchy's search field leaves for `text` (the way to each match is opened); the field is cleared afterwards."""
    _filter_hierarchy(session, text)
    try:
        return hierarchy_names(session)
    finally:
        _clear_hierarchy_filter(session)


def _filter_hierarchy(session: Any, text: str) -> None:
    _type_into(session, find_item(session, CHILD_WINDOWS, HIERARCHY_CHILD, label_contains=SEARCH_FIELD), text)


def _clear_hierarchy_filter(session: Any) -> None:
    click_item(session, find_item(session, CHILD_WINDOWS, HIERARCHY_CHILD, label_contains=CLEAR_SEARCH_BUTTON))


def _visible_rows(session: Any, name: str) -> list[HierarchyRow]:
    return [row for row in hierarchy_rows(session) if row.name == name and row.item["visible"]]


def inspector_labels(session: Any) -> list[str]:
    """The labels of the inspector's items that have one, in drawn order: the name and layer fields, the card headers, checkboxes and menu buttons, the `##<index>` fields and their names."""
    return [item["label"] for item in find_items(session, CHILD_WINDOWS, INSPECTOR_CHILD) if item["label"]]


def open_component(session: Any, component: str) -> None:
    """Opens the inspector section of a component type when it shows no control. A section that is open and empty looks the same as a closed one."""
    header = _component_header(session, component)
    if _section_items(session, header):
        return
    click_item(session, header)
    if not _section_items(session, _component_header(session, component)):
        raise SessionError(f"the section '{component}' shows no control after a click on its header")


def _component_header(session: Any, component: str) -> dict[str, Any]:
    items = find_items(session, CHILD_WINDOWS, INSPECTOR_CHILD)
    found = [item for item in items if item["visible"] and (match := COMPONENT_TYPE.match(item["label"])) and match["type"] == component]
    if len(found) != 1:
        shown = ", ".join(repr(item["label"]) for item in items if item["label"] and item["visible"])
        raise SessionError(f"{len(found)} visible component cards are headed '{component}' in the inspector; it shows: {shown}")
    return found[0]


def _section_items(session: Any, header: dict[str, Any]) -> list[dict[str, Any]]:
    """The items of a component's card under its header, down to the next card's header; the cards' checkboxes and menu buttons are left out."""
    items = find_items(session, CHILD_WINDOWS, INSPECTOR_CHILD)
    below = [item for item in items if COMPONENT_TYPE.match(item["label"]) and item["y"] > header["y"]]
    end = below[0]["y"] if below else float("inf")
    return [item for item in items if header["y"] < item["y"] < end and item["label"] and not item["label"].endswith((CARD_MENU_MARK, CARD_ENABLED_MARK))]


def _field(session: Any, label: str, component: str | None) -> dict[str, Any]:
    if component is None:
        return find_item(session, CHILD_WINDOWS, INSPECTOR_CHILD, label_contains=label)
    open_component(session, component)
    # A field whose name stands on the left of its value is labelled `##<name>##<index>`
    found = [item for item in _section_items(session, _component_header(session, component)) if item["label"] in (label, f"##{label}")]
    if len(found) != 1:
        raise SessionError(f"{len(found)} controls called '{label}' in '{component}'; the section shows {[item['label'] for item in _section_items(session, _component_header(session, component))]}")
    return found[0]


def _type_into(session: Any, item: dict[str, Any], text: str, *, number: bool = False) -> None:
    answer = click_item(session, item, mods=["ctrl"] if number else [])
    if not answer["wantTextInput"]:
        raise SessionError(f"the field '{item['label']}' did not take the focus for text ({'Ctrl+click' if number else 'click'}): ImGui's answer {answer}")
    session.imgui_key("A", ["ctrl"])
    session.imgui_type(text)
    session.imgui_key("Enter")


def set_text_field(session: Any, label: str, text: str, component: str | None = None) -> None:
    """Replaces the text of the inspector's text field called `label` (`NAME_FIELD`): click, select all, type, Enter."""
    _type_into(session, _field(session, label, component), text)


def set_number_field(session: Any, label: str, value: float, component: str | None = None) -> None:
    """Sets a number field by the gesture ImGui gives a drag or an input field: Ctrl+click makes it a text field, then select all, the number, Enter.

    `label` is `LAYER_FIELD` or `field_label(index)`; with `component` the field is looked for under that component's header (opened first), since every
    component has a `##0`."""
    _type_into(session, _field(session, label, component), str(value), number=True)


def rename_selected(session: Any, name: str) -> None:
    """Renames the selected node through the inspector's name field (the hierarchy row follows in the next frame)."""
    set_text_field(session, NAME_FIELD, name)


def save_button(session: Any) -> dict[str, Any]:
    return find_item(session, SCENE_EDITOR, label_contains=SAVE_BUTTON)


def scene_document(session: Any) -> dict[str, Any]:
    """The one `scene` row of `editor_state` (`id`, `path`, `file`, `dirty`); `file` is the file the Save button writes (the overlay's copy under an overlay)."""
    scenes = [document for document in session.editor_state()["documents"] if document["kind"] == SCENE_KIND]
    if len(scenes) != 1:
        raise SessionError(f"{len(scenes)} scene documents in editor_state ({[document['id'] for document in scenes]}): is a scene active in the editor?")
    return scenes[0]


def dirty(session: Any) -> bool:
    """Whether the scene has unsaved changes: the flag of the Save button and of the "(unsaved changes)" marker."""
    return bool(scene_document(session)["dirty"])


def any_dirty(session: Any) -> bool:
    """Whether any editor panel has unsaved changes (also pending node-file edits, configs and the sprite library)."""
    return bool(session.editor_state()["anyDirty"])


def save(session: Any) -> None:
    """Clicks the Save button. It is disabled while the scene is clean, so a clean scene is a SessionError; and the scene must be clean afterwards."""
    if not dirty(session):
        raise SessionError("the Scene Editor shows no unsaved changes, so its Save button is disabled")
    click_item(session, save_button(session))
    session.step(1)
    if dirty(session):
        raise SessionError("the Scene Editor still has unsaved changes after a click on Save")


def press_chord(session: Any, chord: tuple[str, Sequence[str]]) -> None:
    key, mods = chord
    session.imgui_key(key, mods)


def palette_open(session: Any) -> bool:
    return bool(session.imgui_find(label_contains=PALETTE_QUERY_FIELD, kind="item")["matches"])


def open_palette(session: Any) -> None:
    """Opens the editor's search by its chord; its query field has the focus, so `imgui_type` filters it."""
    press_chord(session, PALETTE_CHORD)
    if not palette_open(session):
        raise SessionError("the search did not open after its chord")


def palette_rows(session: Any) -> list[str]:
    """The titles of the rows the open search lists, in order."""
    rows = find_items(session, child=PALETTE_LIST_CHILD)
    return [item["label"] for item in rows if item["window"].startswith(PALETTE_POPUP) and item["label"] and item["visible"]]


def close_palette(session: Any) -> None:
    for _ in range(PALETTE_ESCAPES):
        if not palette_open(session):
            return
        session.imgui_key("Escape")
    if palette_open(session):
        raise SessionError("the search is still open after Escape")


def keep_change(session: Any, card: int = 0) -> None:
    """Keeps the changes of a card (0 is the newest): they leave the list, and no Revert takes them back."""
    _press_on_card(session, CARD_CHILD, KEEP_BUTTON, card)


def revert_change(session: Any, card: int = 0) -> None:
    """Takes the changes of a card back. A Revert that is off (its tooltip says why) does nothing, which is a SessionError here."""
    _press_on_card(session, CARD_CHILD, REVERT_BUTTON, card)


def keep_file_change(session: Any, row: int = 0) -> None:
    """Keeps a file an agent made or deleted."""
    _press_on_card(session, FILES_CARD_CHILD, KEEP_BUTTON, row)


def _listed_changes(session: Any) -> int:
    answer = session.call("editor_changes")
    if not answer.accepted:
        raise SessionError(f"editor_changes is refused ({answer.error_code}): {answer.error_message}")
    return int(answer.result["total"]) + len(answer.result["files"])


def _press_on_card(session: Any, child: str, button: str, index: int) -> None:
    """Clicks the `index`-th visible `button` of the cards' `child` windows; the list must be shorter afterwards."""
    listed = _listed_changes(session)
    found = [item for item in find_items(session, child=CARDS_CHILD, label_contains=button)
             if child in item["window"] and item["visible"] and item["label"].split(" ", 1)[-1] == button]
    if index >= len(found):
        raise SessionError(f"{len(found)} visible {button} buttons on the cards, none number {index}: {listed} changes are listed")
    click_item(session, found[index])
    session.step(1)
    if _listed_changes(session) >= listed:
        raise SessionError(f"a press of {button} left the {listed} changes listed: a Revert that is off says why in its tooltip")
