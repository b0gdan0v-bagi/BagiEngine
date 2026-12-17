#!/usr/bin/env python3
"""Edits the files of a game as documents through the control API: what docs/guide/agent-edits-files.md shows, run by ctest as BagiDemoGuideScript.edit_files_as_documents.

    python3 docs/guide/scripts/edit_files_as_documents.py [path of BagiDemo] [--cleanup]

It starts BagiDemo headless in the editor over a copy of docs/guide/examples/agent-edits-files/ (the content overlay: every save lands there, never in the
repository), makes the edits of the page and reads the files back. The folder it makes is removed by --cleanup (what ctest passes to every script) after a
pass, so a failed run leaves it to look at.

Exit code: 0 every claim held, 1 one did not (an assert), 77 the game is not built (ctest reads it as skipped).
Standard library only; Python 3.10 or later.
"""

import shutil
import sys
import tempfile
from pathlib import Path

ENGINE_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE_ROOT / "tools" / "control"))

from bagi_control_client import ControlError  # noqa: E402
from bagi_session import GameSession  # noqa: E402

DEFAULT_GAME = "build/macos-debug/bin/BagiDemo"
EXIT_SKIPPED = 77
CLEANUP_FLAG = "--cleanup"
EXAMPLE = ENGINE_ROOT / "docs" / "guide" / "examples" / "agent-edits-files"

SCREEN_FILE = "assets/ui/panel.ui.xml"
SCREEN = "uiDocument:assets/ui/panel.ui.xml"
PANEL_CHILDREN = "elements[0].children"
NODE_FILE = "config/nodes/Badge.xml"
NODE = "nodeFile:nodes/Badge"
STRINGS_FILE = "config/UIStrings.xml"
STRINGS = "config:UIStrings"
TEXT_FILE = "config/TextConfig.xml"
TEXT = "config:TextConfig"
LOGGER_FILE = "config/LoggerConfig.xml"
LOGGER = "config:LoggerConfig"
LIBRARY_FILE = "config/TextureLibrary.xml"
LIBRARY = "library:sprites"


def refused(session: GameSession, method: str, params: dict) -> ControlError:
    """The call has to fail; the error says why."""
    try:
        session.call(method, params)
    except ControlError as error:
        return error
    raise AssertionError(f"{method} {params} was accepted")


def edit_the_screen(session: GameSession, folder: Path) -> None:
    session.call("doc_open", {"path": SCREEN_FILE})

    # A new element at the end of the panel's children: `type` is the class, `value` the fields as a file holds them
    added = session.call(
        "doc_list_insert",
        {
            "document": SCREEN,
            "path": PANEL_CHILDREN,
            "type": "UIElement",
            "value": {
                "name": "Ok",
                "anchor": "Bottom",
                "y": "-60",
                "width": "120",
                "height": "36",
                "components": [{"type": "UITextComponent", "text": "OK"}],
            },
        },
    )
    print("insert:", added)
    assert (added["at"], added["size"]) == (2, 3)

    # doc_put replaces what the path names, here the element's whole list of components; doc_set would change one leaf of it
    components = {"document": SCREEN, "path": PANEL_CHILDREN + "[2].components", "value": [{"type": "UITextComponent", "text": "Done"}]}
    assert session.call("doc_put", components)["changed"]
    assert session.call("doc_put", components)["changed"] is False, "the same value is no step"
    text_path = {"document": SCREEN, "path": PANEL_CHILDREN + "[2].components[0].text"}
    assert session.call("doc_get", text_path)["value"] == "Done"
    steps = session.call("history", {"document": SCREEN})["steps"]
    print("history:", [step["label"] for step in steps])
    assert len(steps) == 2

    # undo takes back the last step only
    session.call("undo", {"document": SCREEN})
    assert session.call("doc_get", text_path)["value"] == "OK"

    # An all-or-nothing put: a value that does not read changes nothing and leaves no step
    wrong = refused(session, "doc_put", {"document": SCREEN, "path": PANEL_CHILDREN + "[2]", "value": {"name": "Ok", "nonsense": 1}})
    print("put refused:", wrong.code, wrong)
    assert wrong.code == "invalid_params"
    assert session.call("history", {"document": SCREEN})["position"] == 1

    # The variants of a screen are the one part that takes no write
    variants = refused(session, "doc_put", {"document": SCREEN, "path": "variants", "value": []})
    print("variants refused:", variants.code)
    assert variants.code == "not_editable"

    session.call("doc_save", {"document": SCREEN})
    text = (folder / SCREEN_FILE).read_text(encoding="utf-8")
    assert 'name="Ok"' in text, "the new element is in the file"
    assert "<!-- the title stays as written -->" in text, "the comments of the file stay"
    assert text.index('name="Title"') < text.index('name="Hint"') < text.index('name="Ok"')


def edit_the_content_files(session: GameSession, folder: Path) -> None:
    for path in (STRINGS_FILE, TEXT_FILE, LOGGER_FILE, LIBRARY_FILE):
        session.call("doc_open", {"path": path})

    # A string: one element at the end of each language's table
    session.call("doc_list_insert", {"document": STRINGS, "path": "languages[0].strings", "value": {"key": "panel.cancel", "text": "Cancel"}})
    session.call("doc_list_insert", {"document": STRINGS, "path": "languages[1].strings", "value": {"key": "panel.cancel", "text": "Отмена"}})

    # A font face of a family, a sink of the logger (the type picks the class), a sprite
    session.call("doc_list_insert", {"document": TEXT, "path": "families[0].faces", "value": {"weight": 600, "path": "assets/fonts/PT_Sans-Web-Bold.ttf"}})
    sink = session.call("doc_list_insert", {"document": LOGGER, "path": "sinks", "type": "FileSink", "value": {"filename": "agent.log", "minLevel": "Warning"}})
    print("sink:", sink)
    assert sink["size"] == 5
    sprite = {"name": "Spark", "texturePath": "assets/textures/demo_atlas.png", "srcRect": {"x": 0, "y": 0, "w": 32, "h": 32}}
    session.call("doc_list_insert", {"document": LIBRARY, "path": "sprites", "value": sprite})

    unsaved = {row["id"] for row in session.call("editor_state")["documents"] if row["dirty"]}
    print("unsaved:", sorted(unsaved))
    assert {STRINGS, TEXT, LOGGER, LIBRARY} <= unsaved
    for document in (STRINGS, TEXT, LOGGER, LIBRARY):
        session.call("doc_save", {"document": document})
    assert not session.call("editor_state")["anyDirty"]

    strings = (folder / STRINGS_FILE).read_text(encoding="utf-8")
    assert strings.count('key="panel.cancel"') == 2 and 'text="Отмена"' in strings
    assert 'filename="agent.log"' in (folder / LOGGER_FILE).read_text(encoding="utf-8")
    assert 'weight="600"' in (folder / TEXT_FILE).read_text(encoding="utf-8")
    assert 'name="Spark"' in (folder / LIBRARY_FILE).read_text(encoding="utf-8")


def edit_the_node_file(session: GameSession, folder: Path) -> None:
    session.call("doc_open", {"path": NODE_FILE})

    # Without `component` the node's own lists are the target: a new component of a class
    added = session.call("doc_list_insert", {"document": NODE, "path": "components", "type": "AudioSourceComponent"})
    print("component:", added)
    assert (added["at"], added["size"]) == (4, 5)
    # With `component` a field of one component is replaced whole
    session.call("doc_put", {"document": NODE, "component": "QuadRendererComponent", "path": "color", "value": {"r": 200, "g": 110, "b": 40, "a": 255}})
    assert refused(session, "doc_list_insert", {"document": NODE, "path": "components", "type": "NoSuchComponent"}).code == "unknown_type"
    session.call("doc_save", {"document": NODE})

    text = (folder / NODE_FILE).read_text(encoding="utf-8")
    assert 'type="AudioSourceComponent"' in text
    assert '<color r="200" g="110" b="40" a="255"' in text
    assert 'text="Badge"' in text, "the other components stay as written"


def main() -> int:
    arguments = [argument for argument in sys.argv[1:] if argument != CLEANUP_FLAG]
    exe = Path(arguments[0] if arguments else ENGINE_ROOT / DEFAULT_GAME)
    if not exe.is_file():
        print(f"skipped: no game at {exe.name}")
        return EXIT_SKIPPED

    folder = Path(tempfile.mkdtemp(prefix="bagi-edit-files-"))
    session = GameSession()
    try:
        for part in ("config", "assets"):
            shutil.copytree(EXAMPLE / part, folder / part)
        session.launch(exe=str(exe), editor=True, content_overlay=str(folder))
        assert session.call("status")["runMode"] == "Editor", "the game has to run as the editor"

        # A scene is not a document of these methods: the error names its own tools
        active = next(row["id"] for row in session.call("doc_list", {"kind": "scene"})["documents"] if row["open"])
        scene = refused(session, "doc_put", {"document": active, "path": "x", "value": 1})
        print("scene refused:", scene)
        assert "scene_put" in str(scene)

        edit_the_screen(session, folder)
        edit_the_content_files(session, folder)
        edit_the_node_file(session, folder)
    finally:
        session.close()
        if CLEANUP_FLAG in sys.argv[1:]:
            shutil.rmtree(folder, ignore_errors=True)
        else:
            print("kept:", folder)
    return 0


if __name__ == "__main__":
    sys.exit(main())
