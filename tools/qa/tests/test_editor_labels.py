"""The menu and palette moves of bagi_qa_editor.py when the editor's labels and child windows are not unique: a menu item carries an `###<id>`, and a
panel has a child window of the same name as the palette's list."""

import bagi_qa_editor as editor

MENU_NAMES = {"Scene": ["Viewport"], "Assets": [], "App": ["App Panel"], "Agents": [], "Build": [], "Tools": [], "View": ["Command Palette...", "Layouts"]}
MENU_SPACING = 100.0  # the x of the menu with the index n is n * MENU_SPACING, among the titles and in its own popup
TITLE_Y = 20.0  # below the menu button, whose y is 0
APP_TITLED_WINDOW = "App###AppPanel/fake/board"  # the App panel's window is titled like its menu
PALETTE_LIST = "##Popup_c0f026a4/##list_9F383DB3"
PANEL_LIST = "File changes###FileChanges/##list_1A2B3C4D"


def item(label, window, x=0.0, y=0.0):
    return {"kind": "item", "label": label, "window": window, "x": x, "y": y, "width": 10.0, "height": 10.0, "visible": True}


class FakeSession:
    """The menu button, whose popup lists the titles, and a menu, open after a click on its title until Escape, over the rows of another panel and of the palette and an item
    of a panel whose window is called like the App menu."""

    def __init__(self, palette_commands=()):
        self.popup_open = False
        self.menu_open = None
        self.palette_commands = palette_commands

    def imgui_find(self, window=None, kind=None, limit=None, label=None, label_contains=None):
        items = [item("\ue115##mainMenu", "##EditorRoot/##MainToolbar_1")]
        if self.popup_open:
            items += [item(f"{menu}###{menu.lower()}", "##Popup_4b1d0c2a", index * MENU_SPACING, TITLE_Y) for index, menu in enumerate(MENU_NAMES)]
        if self.menu_open:
            x = list(MENU_NAMES).index(self.menu_open) * MENU_SPACING
            items += [item(f"{name}###id{index}", f"{self.menu_open}###Menu_00", x) for index, name in enumerate(MENU_NAMES[self.menu_open])]
        items.append(item("Filter", APP_TITLED_WINDOW))
        items.append(item("ApplicationConfig##select", PANEL_LIST))
        items += [item(command, PALETTE_LIST) for command in self.palette_commands]
        found = [match for match in items if (window is None or match["window"].split("##")[0] == window) and (label is None or label in (match["label"], match["label"].split("##")[0]))
                 and (label_contains is None or label_contains in match["label"])]
        return {"matches": found}

    def imgui_input(self, events):
        pass

    def imgui_click(self, x, y, **click):
        if y < TITLE_Y:
            self.popup_open = True
        else:
            self.menu_open = list(MENU_NAMES)[int(x // MENU_SPACING)]

    def imgui_key(self, key, mods=()):
        if key == "Escape":
            if self.menu_open:
                self.menu_open = None
            else:
                self.popup_open = False


def test_menu_items_are_known_by_their_names_without_the_ids():
    session = FakeSession()

    assert editor.view_panels(session) == (["Viewport", "App Panel"], [])
    assert not session.popup_open and not session.menu_open


def test_the_items_of_a_menu_leave_out_a_panel_window_of_the_same_title():
    assert editor.menu_items(FakeSession(), "App") == ["App Panel"]


def test_palette_rows_are_the_popups_only():
    assert editor.palette_rows(FakeSession(["Save Scene", "Console"])) == ["Save Scene", "Console"]


def test_a_palette_without_rows_lists_none_although_a_panel_has_a_list():
    assert editor.palette_rows(FakeSession()) == []
