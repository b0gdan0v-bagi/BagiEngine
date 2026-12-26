"""The moves of bagi_qa_editor.py against a model of what the real editor answers (the shapes were read from a run of BagiStress --editor).

`FakeEditor` stands in for a QaSession: the same `imgui_*` methods, answering like `imgui_find` and `imgui_input`, with the traps of the real editor in it: a
header takes a press only when the pointer was over it in an earlier call, a number is typed after Ctrl+click only, the inspector is clipped (no items)
until the left dock is widened, and the unsaved changes are no item: `editor_state` answers them, as the engine does.
"""

import pytest

import bagi_qa_editor as editor
from bagi_qa import ActOutcome
from bagi_session import SessionError

DISPLAY = {"width": 1920.0, "height": 1080.0, "scaleX": 1.0, "scaleY": 1.0}
MENU_BUTTON = "\ue115##mainMenu"  # the toolbar's button that opens the popup of the menus
TOOLBAR = "##EditorRoot/##MainToolbar_2C3D4E5F"
MENU_POPUP = "##Popup_4b1d0c2a"
MENU_POPUP_Y = 30.0
MENU_TITLE_STEP = 60.0
MENU_ROW_HEIGHT = 20.0
SAVE = {"x": 10.0, "y": 96.0, "width": 63.0, "height": 24.0}
ROW_HEIGHT = 30.0
FIELD_HEIGHT = 29.0
SPLITTER_X = 211.0
WIDE_DOCK = 400.0
PANEL_TITLES = {"Viewport": "Viewport", "Scene Editor": "Scene Editor", "Console": "Console (1 errors)###Console", "App Panel": "App###AppPanel", "Profiler": "Profiler", "Field Help": "Field Help###FieldHelp", "File Changes": "File changes###FileChanges", "Files": "Files###AssetBrowser"}
# a menu item's label ends with the id of its element, as the engine draws it
MENUS = {
    "View": ["Find...", "Preferences...", "Layouts", "Reset to Defaults", "Layout"],
    "Scene": ["Save Scene", "Viewport", "Scene Editor"],
    "Assets": ["Files"],
    "App": ["Play / Stop", "App Panel", "Attach to a Running App"],
    "Agents": ["New Chat...", "Todo"],
    "Build": ["Export"],
    "Tools": ["Console", "Profiler", "Field Help"],
}
RAIL = "##EditorRoot/##PanelRail_1A2B3C4D"
PALETTE_COMMANDS = ["App Panel", "Switch Play and Editor", "Console", "Save Scene"]
TRANSFORM_FIELDS = 7
CARD_ICON = "\ue194"  # any glyph of the Lucide range
CARD_MENU = "\ue0b7##card_menu"
CARD_ENABLED = "##card_enabled"
HIERARCHY = "Scene Editor/##hierarchy_8D0B9DE4"
INSPECTOR = "Scene Editor/##inspector_828F5624"
ALL_POPUP = "##Popup_5fbbb8f5"
ALL_LIST = f"{ALL_POPUP}/##panels_AD3810A5"
DOCK_SPACE = "##EditorRoot/DockSpace_EB41D5A7"
# the rows of "All" by their title: the id of the panel
ALL_PANELS = {"Scene": "SceneEditor", "Console": "Console", "Field Help": "FieldHelp", "Files": "AssetBrowser"}
# where the window of a placed panel is drawn, clear of the items the other tests click
PLACED = {"Viewport": (1200, 400, 400, 300), "Left": (900, 400, 200, 300), "Bottom": (1200, 700, 400, 200), "Window": (1300, 100, 300, 250)}
HEADER_PLACES = {"##panelLeft": "Left", "##panelBottom": "Bottom", "##panelWindow": "Window"}


def item(label, window, x, y, width, height, visible=True):
    return {"kind": "item", "label": label, "window": window, "x": x, "y": y, "width": width, "height": height, "visible": visible, "hovered": False, "id": "0x1"}


def part_before_hashes(name):
    return name.split("##")[0]


def card_header(component):
    return f"{CARD_ICON} {component}##card"


class FakeEditor:
    """A scene `Root` with the children Field and Run, a Transform with seven fields and a dirty flag, in the shape the real editor draws them."""

    def __init__(self, menus=None, save_clears=True):
        self.open_panels = {"Viewport", "Scene Editor"}
        self.menus = menus or MENUS
        self.save_clears = save_clears
        self.menu_popup = False  # whether the popup of the menu button shows the titles
        self.menu_open = None  # the title of the open menu
        self.root_open = False
        self.search = ""
        self.names = {"Field": "Field", "Run": "Run"}
        self.selected = None
        self.dirty_flag = False
        self.scene_rows = 1
        self.extra_documents = []
        self.not_editor = False
        self.sections = set()
        self.text_fields = {}  # component to the labels of its text fields, drawn under its numbers
        self.cards = [("TransformComponent", TRANSFORM_FIELDS), ("StressRunComponent", 0)]  # the components of the selected node and the fields of each
        self.values = {}
        self.dock_width = SPLITTER_X - 1
        self.dragging = False
        self.focus = None
        self.pointer = (0.0, 0.0)
        self.hover_target = None
        self.palette = False
        self.query = ""
        self.keys = []
        self.typed = []
        self.steps = 0
        self.all_open = False
        self.all_query = ""
        self.pinned = set()
        self.places = {}  # panel title to the place its window is drawn at; a panel without one is drawn at the origin, with no header

    # -- what is drawn

    def children(self):
        rows = [key for key in ("Field", "Run") if not self.search or self.search.lower() in self.names[key].lower()]
        return rows if (self.root_open or self.search) else []

    def items(self):
        found = [item(MENU_BUTTON, TOOLBAR, 20.0, 0.0, 24.0, 24.0)]
        if "File changes" in self.open_panels:
            found.append(item("ConsolePanel##select", "File changes###FileChanges/##list_0F0F0F0F", 20.0, 700.0, 200.0, MENU_ROW_HEIGHT))
        tabs = [*editor.RAIL_TABS, *sorted(self.pinned - set(editor.RAIL_TABS)), "All"]
        for index, label in enumerate(tabs):
            found.append(item(label, RAIL, 0.0, 60.0 + index * 30.0, 18.0, 24.0))
        for title, place in self.places.items():
            if title in self.open_panels:
                found += self.header_items(title, place)
        if self.palette:
            found.append(item("##query", "##Popup_c0f026a4", 730.0, 224.0, 459.0, 24.0))
            commands = [command for command in PALETTE_COMMANDS if self.query in command.lower()]
            for index, command in enumerate(commands):
                found.append(item(command, "##Popup_c0f026a4/##list_9F383DB3", 730.0, 251.0 + index * MENU_ROW_HEIGHT, 459.0, MENU_ROW_HEIGHT))
        if "Scene Editor" in self.open_panels:
            found.append(item(" Save", "Scene Editor", **SAVE))
            found.append(item("##search", HIERARCHY, 20.0, 166.0, 248.0, 24.0))
            found.append(item("####clear_search", HIERARCHY, 276.0, 166.0, 24.0, 24.0, visible=bool(self.search)))
            found.append(item("", HIERARCHY, 20.0, 196.0, 279.0, 24.0))
            found.append(item(" Root", HIERARCHY, 20.0, 226.0, 280.0, 14.0))
            found.append(item("####hide", HIERARCHY, 244.0, 226.0, 24.0, 24.0))
            for index, key in enumerate(self.children()):
                y = 256.0 + index * ROW_HEIGHT
                found.append(item(f" {self.names[key]}", HIERARCHY, 38.0, y, 262.0, 14.0))
                found.append(item("####hide", HIERARCHY, 244.0, y, 24.0, 24.0))
            found.append(item(" Add Node", HIERARCHY, 20.0, 300.0, 279.0, 24.0))
            if self.selected and self.dock_width >= WIDE_DOCK:
                found += self.inspector_items()
        # A popup is drawn over every window
        if self.menu_popup:
            found += [item(f"{menu}###{menu.lower()}", MENU_POPUP, 20.0 + index * MENU_TITLE_STEP, MENU_POPUP_Y, 40.0, 24.0) for index, menu in enumerate(self.menus)]
        if self.menu_open:
            x = 20.0 + list(self.menus).index(self.menu_open) * MENU_TITLE_STEP
            for index, name in enumerate(self.menus[self.menu_open]):
                found.append(item(f"{name}###{index}", f"{self.menu_open}###Menu_00", x, 155.0 + index * MENU_ROW_HEIGHT, 217.0, MENU_ROW_HEIGHT))
        if self.all_open:
            found.append(item("##panelQuery", ALL_POPUP, 700.0, 100.0, 300.0, 24.0))
            rows = [title for title in ALL_PANELS if self.all_query.lower() in title.lower()]
            for index, title in enumerate(rows):
                y = 130.0 + index * MENU_ROW_HEIGHT
                found.append(item(f"{title}##all", ALL_LIST, 700.0, y, 250.0, MENU_ROW_HEIGHT))
                found.append(item(f"##pin.{ALL_PANELS[title]}", ALL_LIST, 960.0, y, 20.0, MENU_ROW_HEIGHT))
        return found

    def header_items(self, title, place):
        x, y, width, _ = PLACED[place]
        window, top = (PANEL_TITLES.get(title, title), y + 5.0) if place == "Window" else (DOCK_SPACE, y)
        buttons = [label for label, to in HEADER_PLACES.items() if to != place]
        return [item(label, window, x + width - 30.0 * (index + 1), top, 24.0, 24.0) for index, label in enumerate(buttons)]

    def inspector_items(self):
        x = 318.0
        found = [item("##node_name", INSPECTOR, x + 54, 166.0, 241.0, 24.0), item("##node_layer", INSPECTOR, x + 52, 196.0, 183.0, 23.0), item("-", INSPECTOR, x + 241, 196.0, 23.0, 23.0)]
        y = 251.0
        for component, fields in self.cards:
            found.append(item(card_header(component), INSPECTOR, x + 5, y, 361.0, 24.0))
            # a pixel lower than the header: the helper must leave it out by its label, not by its place
            found.append(item(CARD_MENU, INSPECTOR, x + 342, y + 1, 23.0, 23.0))
            if component != "TransformComponent":  # a component with nothing to switch off has no checkbox
                found.append(item(CARD_ENABLED, INSPECTOR, x + 314, y + 1, 23.0, 23.0))
            y += 30.0
            if component in self.sections:
                for index in range(fields):
                    found.append(item(f"##{index}", INSPECTOR, x + 28, y, 241.0, 23.0))
                    y += FIELD_HEIGHT
                for label in self.text_fields.get(component, ()):
                    found.append(item(label, INSPECTOR, x + 28, y, 241.0, 23.0))
                    y += FIELD_HEIGHT
        found.append(item(" Add Component", INSPECTOR, x + 10, y + 6, 350.0, 24.0))
        return found

    def windows(self):
        widths = {"Scene Editor": self.dock_width}  # the left column
        found = []
        for title in sorted(self.open_panels):
            place = "Viewport" if title == "Viewport" and self.places else self.places.get(title)
            x, y, width, height = PLACED[place] if place else (0, 0, widths.get(title, 100), 100)
            found.append({"kind": "window", "label": PANEL_TITLES.get(title, title), "window": None, "x": x, "y": y, "width": width, "height": height, "visible": True, "hovered": False, "id": "0x2"})
        return found

    # -- the session's methods

    def imgui_find(self, label=None, label_contains=None, window=None, kind=None, visible_only=False, limit=None, **ignored):
        found = []
        for match in (self.windows() if kind != "item" else []) + (self.items() if kind != "window" else []):
            if label is not None and label not in (match["label"], part_before_hashes(match["label"])):
                continue
            if label_contains is not None and label_contains not in match["label"]:
                continue
            if window is not None and match["kind"] == "item" and window not in (match["window"], part_before_hashes(match["window"])):
                continue
            if visible_only and not match["visible"]:
                continue
            found.append(match)
        return {"frame": 1, "display": DISPLAY, "wantTextInput": self.focus is not None, "matches": found[: limit or 50]}

    def hit(self, x, y):
        for match in reversed(self.items()):
            if match["visible"] and match["x"] <= x < match["x"] + match["width"] and match["y"] <= y < match["y"] + match["height"]:
                return match
        return None

    def imgui_input(self, events, space=None):
        for event in events:
            kind = event["type"]
            if kind == "move":
                self.pointer = (event["x"], event["y"])
                target = self.hit(*self.pointer)
                self.hover_target = None if target is None else (target["label"], target["window"])
                if self.dragging:
                    self.dock_width = event["x"]
            elif kind == "down":
                self.dragging = abs(self.pointer[0] - (self.dock_width + 1)) <= 2
            elif kind == "up":
                self.dragging = False
            elif kind == "click":
                self.click(event)
            elif kind == "key":
                self.keys.append((event["key"], tuple(event.get("mods", ()))))
                self.key(event)
            elif kind == "text":
                self.typed.append(event["text"])
                if self.focus == "##search":
                    self.search = event["text"]
                if self.focus == "##query":
                    self.query = event["text"]
                if self.focus == "##panelQuery":
                    self.all_query = event["text"]
        return {"events": len(events), "frames": 3, "wantCaptureKeyboard": True, "wantCaptureMouse": True, "wantTextInput": self.focus is not None}

    def imgui_click(self, label=None, x=None, y=None, mods=(), count=1, **ignored):
        assert label is None, "the moves click points: a label click would not move first"
        return self.imgui_input([{"type": "click", "x": x, "y": y, "mods": list(mods)}])

    def call(self, method, params=None):
        assert method == "editor_panels"
        rows = [{"id": panel, "title": title, "open": title in self.open_panels, "pinned": title in self.pinned, "place": self.places.get(title, "Left")} for title, panel in ALL_PANELS.items()]
        return ActOutcome(True, {"places": rows})

    def imgui_key(self, key, mods=()):
        return self.imgui_input([{"type": "key", "key": key, "mods": list(mods)}])

    def imgui_type(self, text):
        return self.imgui_input([{"type": "text", "text": text}])

    def step(self, frames=1, dt=None):
        self.steps += frames

    def editor_state(self):
        if self.not_editor:
            raise SessionError("the game does not run in the editor run mode: launch it with editor=True")
        documents = [dict(document) for document in self.extra_documents]
        if self.scene_rows >= 1:
            documents.append({"id": "scene:Main", "kind": "scene", "name": "Main", "dirty": self.dirty_flag, "path": "config/SceneConfig.xml", "file": "/overlay/config/SceneConfig.xml"})
        if self.scene_rows >= 2:
            documents.append({"id": "scene:Other", "kind": "scene", "name": "Other", "dirty": False, "path": "config/Other.xml", "file": "/overlay/config/Other.xml"})
        documents.sort(key=lambda document: document["id"])
        return {"anyDirty": any(document["dirty"] for document in documents), "documents": documents}

    # -- what a click or a key does

    def click(self, event):
        x, y = event["x"], event["y"]
        was_hovering = self.hover_target
        target = self.hit(x, y)
        self.hover_target = None if target is None else (target["label"], target["window"])
        self.focus = None if target is None or target["label"] not in ("##search", "##node_name", "##node_layer", "##panelQuery") else target["label"]
        if target is None:
            self.menu_popup, self.menu_open = False, None
            return
        label, window = target["label"], target["window"]
        if window.startswith(tuple(f"{menu}###Menu_" for menu in self.menus)):
            self.menu_popup, self.menu_open = False, None
            if part_before_hashes(label) == "Reset to Defaults":
                self.open_panels = {"Viewport"}
            else:
                self.toggle_panel(part_before_hashes(label))
        elif window == RAIL and label == "All":
            self.all_open, self.all_query = True, ""
        elif window == RAIL:
            self.toggle_panel(editor.RAIL_TABS.get(label, label))
        elif label.endswith("##all"):
            self.all_open = False
            title = label.removesuffix("##all")
            title = editor.RAIL_TABS.get(title, title)
            self.open_panels.add(title)
        elif label.startswith("##pin."):
            self.pinned.add(next(title for title, panel in ALL_PANELS.items() if label == f"##pin.{panel}"))
        elif label in HEADER_PLACES:
            self.move_to(target, HEADER_PLACES[label])
        elif label == MENU_BUTTON:
            self.menu_popup = True
        elif window == MENU_POPUP:
            self.menu_open = part_before_hashes(label)
        elif label == "####clear_search":
            self.search = ""
        elif window == HIERARCHY and label.startswith(" "):
            self.selected = next(key for key in self.names if f" {self.names[key]}" == label)
        elif label.endswith("##card") and was_hovering == self.hover_target:
            self.sections ^= {label.split(" ", 1)[1].split("##")[0]}
        elif label.startswith("##") and label[2:].isdigit() and "ctrl" in event.get("mods", []):
            self.focus = label
        elif label.startswith("##") and label[2:].isdigit():
            self.focus = None
        elif any(label in fields for fields in self.text_fields.values()):
            self.focus = label
        elif label == " Save" and self.save_clears:
            self.dirty_flag = False
        self.pointer = (x, y)

    def move_to(self, button, place):
        title = next(title for title, at in self.places.items() if button in self.header_items(title, at))
        self.places[title] = place

    def toggle_panel(self, label):
        self.open_panels ^= {label}

    def key(self, event):
        if event["key"] == "P" and "ctrl" in event.get("mods", []) and not self.palette:
            self.palette, self.focus, self.query = True, "##query", ""
        if event["key"] == "Escape" and self.menu_popup:
            # One Escape closes one popup: the open menu first, then the popup of the titles
            if self.menu_open:
                if self.hover_target and self.hover_target[1] == MENU_POPUP:
                    return  # the title under the pointer opens its menu again
                self.menu_open = None
            else:
                self.menu_popup = False
            return
        if event["key"] == "Escape" and self.palette:
            if self.focus == "##query":
                self.focus = None
            else:
                self.palette = False
            return
        if event["key"] == "Enter" and self.focus is not None:
            if self.focus == "##node_name" and self.typed:
                self.names[self.selected] = self.typed[-1]
            if self.focus not in ("##search", "##panelQuery"):
                self.dirty_flag = True
                self.values[self.focus] = self.typed[-1] if self.typed else None
            self.focus = None
        if event["key"] == "Escape":
            self.menu_open = None
            self.all_open = False


@pytest.fixture
def ed():
    return FakeEditor()


def test_hierarchy_rows_follow_the_drawn_order_and_leave_the_add_button_out(ed):
    assert editor.hierarchy_names(ed) == ["Root"]
    ed.root_open = True
    assert editor.hierarchy_names(ed) == ["Root", "Field", "Run"]


def test_a_node_under_a_collapsed_one_is_found_through_the_search_and_the_filter_is_cleared(ed):
    editor.widen_left_dock(ed)
    editor.select_node(ed, "Run")
    assert ed.selected == "Run" and ed.search == ""
    assert "##node_name" in editor.inspector_labels(ed)


def test_an_unknown_node_is_an_error_that_lists_the_rows(ed):
    editor.widen_left_dock(ed)
    with pytest.raises(SessionError, match=r"0 hierarchy rows are called 'Nope'.*\['Root'\]"):
        editor.select_node(ed, "Nope")
    assert ed.search == "", "the filter is cleared after a failed search too"


def test_a_clipped_inspector_is_named_when_the_dock_was_not_widened(ed):
    with pytest.raises(SessionError, match="widen_left_dock"):
        editor.select_node(ed, "Run")


def test_widen_left_dock_finds_the_splitter_of_a_column_of_another_width(ed):
    ed.dock_width = 315.0  # the default layout of a larger window
    editor.widen_left_dock(ed)
    assert ed.dock_width == editor.LEFT_DOCK_DRAG_WIDTHS[-1]
    ed.open_panels = {"Viewport"}
    with pytest.raises(SessionError, match="no 'Scene Editor' window"):
        editor.widen_left_dock(ed)


def test_widen_left_dock_drags_the_splitter_so_the_inspector_has_items(ed):
    ed.selected = "Run"
    assert editor.inspector_labels(ed) == []
    editor.widen_left_dock(ed)
    assert "##node_layer" in editor.inspector_labels(ed)


def test_a_number_is_typed_after_ctrl_click_under_the_header_it_belongs_to(ed):
    editor.widen_left_dock(ed)
    editor.select_node(ed, "Run")
    editor.set_number_field(ed, editor.field_label(0), 37, "TransformComponent")
    assert ed.typed[-1] == "37" and ("A", ("ctrl",)) in ed.keys and ed.keys[-1][0] == "Enter"
    assert editor.inspector_labels(ed).count("##0") == 1
    assert editor.dirty(ed)


def test_a_section_that_is_open_is_not_toggled_shut_by_another_field(ed):
    editor.widen_left_dock(ed)
    editor.select_node(ed, "Run")
    editor.set_number_field(ed, editor.field_label(0), 1, "TransformComponent")
    editor.set_number_field(ed, editor.field_label(1), 2, "TransformComponent")
    assert ed.sections == {"TransformComponent"}


def test_the_menu_button_of_a_card_is_neither_its_header_nor_a_field(ed):
    editor.widen_left_dock(ed)
    editor.select_node(ed, "Run")
    editor.open_component(ed, "TransformComponent")
    assert ed.sections == {"TransformComponent"}
    with pytest.raises(SessionError, match=r"0 controls called '.*##card_menu'"):
        editor.set_number_field(ed, CARD_MENU, 1, "TransformComponent")
    with pytest.raises(SessionError, match=r"0 visible component cards are headed 'QuadRendererComponent'.*##card"):
        editor.open_component(ed, "QuadRendererComponent")


def test_the_checkbox_of_a_closed_card_does_not_pass_for_a_control_of_its_section(ed):
    # not the last card: the Add Component button below counts for that one
    ed.cards = [("QuadRendererComponent", 2), ("StressRunComponent", 0)]
    editor.widen_left_dock(ed)
    editor.select_node(ed, "Run")
    editor.open_component(ed, "QuadRendererComponent")
    assert ed.sections == {"QuadRendererComponent"}, "the header was clicked: the checkbox alone does not make the card open"
    with pytest.raises(SessionError, match=r"0 controls called '##card_enabled'"):
        editor.set_number_field(ed, CARD_ENABLED, 1, "QuadRendererComponent")


def test_a_field_that_is_not_in_the_section_lists_what_is(ed):
    editor.widen_left_dock(ed)
    editor.select_node(ed, "Run")
    with pytest.raises(SessionError, match=r"0 controls called '##9' in 'TransformComponent'.*##0"):
        editor.set_number_field(ed, editor.field_label(9), 1, "TransformComponent")


def test_a_field_named_on_the_left_is_found_by_the_label_without_the_leading_hashes(ed):
    ed.text_fields = {"TransformComponent": ["##title##7"]}
    editor.widen_left_dock(ed)
    editor.select_node(ed, "Run")
    editor.set_text_field(ed, "title##7", "Hi", "TransformComponent")
    assert ed.values["##title##7"] == "Hi"


def test_a_text_field_replaces_its_text_and_the_row_follows(ed):
    editor.widen_left_dock(ed)
    editor.select_node(ed, "Run")
    editor.rename_selected(ed, "Runner")
    ed.root_open = True
    assert editor.hierarchy_names(ed) == ["Root", "Field", "Runner"]
    assert ("A", ("ctrl",)) in ed.keys


def test_dirty_is_the_scene_document_of_editor_state_and_save_clears_it(ed):
    editor.widen_left_dock(ed)
    editor.select_node(ed, "Run")
    assert not editor.dirty(ed)
    editor.set_number_field(ed, editor.LAYER_FIELD, 3)
    assert editor.dirty(ed)
    editor.save(ed)
    assert not editor.dirty(ed)


def test_save_of_a_clean_scene_is_an_error_and_a_marker_that_stays_is_one_too():
    clean = FakeEditor()
    with pytest.raises(SessionError, match="no unsaved changes"):
        editor.save(clean)
    stuck = FakeEditor(save_clears=False)
    editor.widen_left_dock(stuck)
    editor.select_node(stuck, "Run")
    editor.set_number_field(stuck, editor.LAYER_FIELD, 3)
    with pytest.raises(SessionError, match="still has unsaved changes"):
        editor.save(stuck)


def test_a_panel_opens_through_the_view_menu_and_an_open_one_is_not_toggled_shut(ed):
    assert editor.panel_open(ed, "Scene Editor") and not editor.panel_open(ed, "App Panel")
    editor.open_panel(ed, "Scene Editor")
    assert editor.panel_open(ed, "Scene Editor")
    editor.open_panel(ed, "App Panel")
    assert editor.panel_open(ed, "App Panel") and not ed.menu_popup
    editor.close_panel(ed, "App Panel")
    editor.close_panel(ed, "App Panel")
    assert not editor.panel_open(ed, "App Panel")


def test_a_panel_whose_title_changes_is_found_by_part_of_it(ed):
    editor.open_panel(ed, "Console")
    assert editor.panel_open(ed, "Console")


def test_the_field_help_panel_opens_and_closes_through_the_view_menu(ed):
    editor.open_panel(ed, "Field Help")
    assert editor.panel_open(ed, "Field Help")
    editor.close_panel(ed, "Field Help")
    assert not editor.panel_open(ed, "Field Help")


def test_a_panel_that_does_not_appear_is_an_error():
    broken = FakeEditor()
    broken.toggle_panel = lambda label: None
    with pytest.raises(SessionError, match="did not open"):
        editor.open_panel(broken, "Profiler")


def test_the_menus_list_known_panels_and_name_what_they_do_not_know():
    known, unknown = editor.view_panels(FakeEditor())
    assert known == ["Viewport", "Scene Editor", "Files", "App Panel", "Console", "Profiler", "Field Help"]
    assert unknown == ["Attach to a Running App", "Todo", "Export"]
    known, unknown = editor.view_panels(FakeEditor(menus={**MENUS, "Tools": [*MENUS["Tools"], "Timeline"]}))
    assert unknown == ["Attach to a Running App", "Todo", "Export", "Timeline"]


def test_a_menu_whose_title_is_a_tab_of_the_rail_is_opened_from_the_popup_of_the_menu_button():
    ed = FakeEditor()
    assert editor.menu_items(ed, "Scene") == ["Save Scene", "Viewport", "Scene Editor"]
    assert not ed.menu_popup, "the menu and the popup of the titles are both closed"
    editor.open_panel(ed, "Viewport")
    assert not ed.menu_popup


def test_a_panel_the_menu_of_its_category_does_not_list_is_an_error():
    ed = FakeEditor(menus={**MENUS, "Tools": ["Console"]})
    with pytest.raises(SessionError, match=r"0 visible items are called 'Profiler' in the Tools menu; it shows: 'Console'"):
        editor.open_panel(ed, "Profiler")


def test_a_tab_of_the_rail_opens_its_panel_and_closes_it(ed):
    editor.press_tab(ed, "Console")
    assert editor.panel_open(ed, "Console")
    editor.press_tab(ed, "Console")
    assert not editor.panel_open(ed, "Console")
    with pytest.raises(SessionError, match="0 visible items match .*'Debugging'"):
        editor.press_tab(ed, "Debugging")


def test_reset_layout_gives_the_start_layout_back(ed):
    editor.press_tab(ed, "Console")
    editor.reset_layout(ed)
    assert not ed.menu_popup and ed.open_panels == {"Viewport"}


def test_an_item_that_is_not_there_names_the_labels_the_window_shows(ed):
    with pytest.raises(SessionError, match=r"0 visible items match .*'Scene Editor'.*Save"):
        editor.find_item(ed, "Scene Editor", label="Open")


def test_rows_matching_gives_the_rows_the_search_leaves_and_clears_it(ed):
    editor.widen_left_dock(ed)
    assert editor.rows_matching(ed, "run") == ["Root", "Run"] or editor.rows_matching(ed, "run") == ["Run"]
    assert ed.search == "" and editor.hierarchy_names(ed) == ["Root"]


def test_the_palette_opens_by_its_chord_filters_and_takes_two_escapes_to_close(ed):
    ed.open_panels.add("File changes")  # its list child is not the palette's
    editor.open_palette(ed)
    ed.imgui_type("play")
    assert editor.palette_rows(ed) == ["Switch Play and Editor"]
    ed.imgui_type("zzzz")
    assert editor.palette_rows(ed) == []
    editor.close_palette(ed)
    assert not editor.palette_open(ed) and ed.keys.count(("Escape", ())) == 2


def test_a_palette_that_does_not_open_is_an_error(ed):
    ed.palette = False
    ed.key = lambda event: None
    with pytest.raises(SessionError, match="did not open"):
        editor.open_palette(ed)


def test_any_dirty_counts_a_dirty_node_file_row_that_dirty_leaves_out(ed):
    ed.extra_documents = [{"id": "nodeFile:ui/Hud.xml", "kind": "nodeFile", "name": "Hud", "dirty": True, "path": "ui/Hud.xml", "file": "/overlay/ui/Hud.xml"}]
    assert not editor.dirty(ed)
    assert editor.any_dirty(ed)


def test_scene_document_names_the_file_the_save_writes(ed):
    assert editor.scene_document(ed)["file"] == "/overlay/config/SceneConfig.xml"


def test_no_scene_row_or_two_are_errors_that_name_the_ids(ed):
    ed.scene_rows = 0
    with pytest.raises(SessionError, match=r"0 scene documents"):
        editor.dirty(ed)
    ed.scene_rows = 2
    with pytest.raises(SessionError, match=r"2 scene documents.*scene:Main.*scene:Other"):
        editor.scene_document(ed)


def test_a_game_that_is_not_the_editor_passes_its_error_through(ed):
    ed.not_editor = True
    with pytest.raises(SessionError, match="editor run mode"):
        editor.dirty(ed)


def test_all_opens_by_the_rails_button_searches_and_closes_by_escape(ed):
    editor.open_all(ed)
    editor.open_all(ed)
    assert editor.all_rows(ed) == list(ALL_PANELS)
    editor.search_all(ed, "field")
    assert editor.all_rows(ed) == ["Field Help"] and ("A", ("ctrl",)) in ed.keys
    editor.close_all(ed)
    assert not editor.all_open(ed)


def test_a_panel_is_opened_from_all_by_the_name_of_its_tab(ed):
    editor.open_from_all(ed, "Files")
    assert editor.panel_open(ed, "Files") and not editor.all_open(ed)


def test_a_pin_from_all_gives_a_tab_and_a_pinned_panel_is_left_pinned(ed):
    assert not editor.has_tab(ed, "Field Help")
    editor.pin_from_all(ed, "Field Help")
    assert editor.has_tab(ed, "Field Help") and editor.panel_row(ed, "Field Help")["pinned"] and not editor.all_open(ed)
    ed.imgui_input = None  # nothing is pressed for a panel that is pinned
    editor.pin_from_all(ed, "Field Help")


def test_a_header_button_of_a_docked_panel_is_found_by_where_it_stands(ed):
    ed.open_panels |= {"Field Help", "Console"}
    ed.places = {"Field Help": "Left", "Console": "Bottom"}
    editor.press_header(ed, "Field Help", editor.HEADER_WINDOW)
    assert ed.places == {"Field Help": "Window", "Console": "Bottom"}
    editor.press_header(ed, "Field Help", editor.HEADER_BOTTOM)  # the title bar of a window of its own
    assert ed.places["Field Help"] == "Bottom"


def test_a_header_without_the_button_is_an_error(ed):
    ed.open_panels.add("Field Help")
    ed.places = {"Field Help": "Left"}
    with pytest.raises(SessionError, match="0 buttons '##panelLeft'"):
        editor.press_header(ed, "Field Help", editor.HEADER_LEFT)
    with pytest.raises(SessionError, match="draws no window"):
        editor.press_header(ed, "Profiler", editor.HEADER_LEFT)


@pytest.mark.parametrize("place", [editor.PLACE_LEFT, editor.PLACE_BOTTOM, editor.PLACE_WINDOW])
def test_the_place_a_panel_shows_at_is_read_against_the_viewport(ed, place):
    ed.open_panels.add("Field Help")
    ed.places = {"Field Help": place}
    assert editor.shown_place(ed, "Field Help") == place
    ed.open_panels.discard("Field Help")
    assert editor.shown_place(ed, "Field Help") is None
