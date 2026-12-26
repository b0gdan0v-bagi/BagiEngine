"""The input a project reads that a touch screen cannot give. Standard library only; reads a copy of a project's content, writes
nothing. Nothing here is of one phone system, and an exporter written in C++ follows the same rule: tests/touch_cases.json holds it.
The rule and what it cannot see: tools/export/android/CLAUDE.md, "The warning about touch".
"""

from __future__ import annotations

import re
from pathlib import Path

import scenes

INPUT_MAP = Path("config") / "InputActions.xml"
CONTENT_FOLDERS = ("config", "assets")
SCRIPT_SUFFIXES = (".luau", ".lua")
# The mouse button a finger is (src/Modules/BECore/Input/CLAUDE.md, "Pointers and touch")
FINGER_BUTTON = "left"
TRUE_VALUES = ("true", "1")
# What takes a press: the UI components that make their element a target or read the pointer (MakesInteractive, TakesPointer) and
# the scene components that hold a press. A bare PointerTargetComponent takes none
PRESS_COMPONENTS = frozenset({
    "UIInputClicker", "UIToggleComponent", "UISliderComponent", "UITextFieldComponent", "UIWindowButtonComponent",
    "UITableColumnComponent", "UIChartComponent", "ClickableComponent", "Clickable3DComponent", "ItemGesturesComponent",
    "RmlUiDocumentComponent",
})
# The element types that take a press with no component and no attribute
PRESS_ELEMENTS = frozenset({"UIDropdown", "UITreeView"})

# Comments and strings are matched too, so that a call inside one is none
_LUAU = re.compile(
    r"""--\[(?P<comment>=*)\[.*?\](?P=comment)\]
       | --[^\n]*
       | \binput\s*:\s*(?P<method>axis|down)\s*\(?\s*(?P<quote>["'])(?P<name>[^"'\\\n]+)(?P=quote)
       | "(?:\\.|[^"\\\n])*"
       | '(?:\\.|[^'\\\n])*'
       | `(?:\\.|[^`\\])*`
       | \[(?P<string>=*)\[.*?\](?P=string)\]
    """, re.DOTALL | re.VERBOSE)


def _files(content: Path, suffixes: tuple[str, ...]) -> list[Path]:
    return [file for folder in CONTENT_FOLDERS for file in sorted((content / folder).rglob("*"))
            if file.suffix.lower() in suffixes and file.is_file()]


def _polled(content: Path) -> set[tuple[str, str]]:
    """(method, name) of every `input:down` and `input:axis` of the scripts whose name is written in the call."""
    return {(match["method"], match["name"]) for file in _files(content, SCRIPT_SUFFIXES)
            for match in _LUAU.finditer(file.read_text(encoding="utf-8", errors="replace")) if match["method"]}


def _input_map(path: Path) -> tuple[set[str], set[str], set[str]]:
    """The actions of an InputActions.xml, its axes, and the actions a finger presses; empty sets without the file."""
    actions: set[str] = set()
    axes: set[str] = set()
    finger: set[str] = set()
    for _, attributes in scenes.elements(path.read_bytes() if path.is_file() else b""):
        if action := attributes.get("action"):
            actions.add(action)
            if attributes.get("mouse") == FINGER_BUTTON:
                finger.add(action)
        if axis := attributes.get("axis"):
            axes.add(axis)
    return actions, axes, finger


def _takes_a_press(content: Path) -> bool:
    """Whether a scene, a node file or a screen holds something a finger can press."""
    for file in _files(content, (".xml",)):
        for tag, attributes in scenes.elements(file.read_bytes()):
            kind = attributes.get("type")
            if (attributes.get("interactive") in TRUE_VALUES or (tag == "component" and kind in PRESS_COMPONENTS)
                    or (tag == "element" and kind in PRESS_ELEMENTS)):
                return True
    return False


def without_touch(content: Path, engine_dir: Path) -> list[str]:
    """The names of the actions and axes of the project copy `content` that a phone cannot give, sorted; empty when there is nothing
    to warn of."""
    own = content / INPUT_MAP
    actions, axes, finger = _input_map(own if own.is_file() else engine_dir / INPUT_MAP)
    # A button sends the event of an action and holds nothing, so no button stands in for what a script polls
    names = {name for method, name in _polled(content) if method == "axis" or name not in finger}
    # The engine's map is not a sign that the project reads any of it
    if own.is_file() and not _takes_a_press(content):
        names |= (actions - finger) | axes
    return sorted(names)
