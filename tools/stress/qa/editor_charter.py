#!/usr/bin/env python3
"""The editor charters of BagiStress: a person's use of the Scene Editor and the panels, played over the control API in a headless editor (no window).

    python3 tools/stress/qa/editor_charter.py --exe build/macos-debug/bin/BagiStress --out DIR [--charter edit|panels|all]

Run from the root of the repository, with `--out` outside every git work tree. The charters (the moves are `tools/qa/bagi_qa_editor.py`, the checks the
session's and `tools/qa/bagi_qa_scene_file.py`'s):

- **edit**: start with `--stress-scene=entities --stress-count=1` (the editor stays editing: no game runs, so the scene holds what its file holds), open the Scene Editor and widen the left dock, select the node `Run`, change a number (`TransformComponent` x), the
  layer and the name through the inspector, see the unsaved-changes marker, Save, see it go, and compare the saved `SceneConfig.xml` with the one before
  (the edits are there, nothing else of the scene changed: the findings `editor.*`). Then **reload**: the game is started again on the same overlay,
  so it reads the saved copy, and the hierarchy must show the renamed node. Sessions `<out>/edit` and `<out>/reload`.
- **panels**: open every panel this module knows from the menu of its category, a rebindable chord closes and opens the App panel, the command palette opens, filters and closes, the
  `ui` scene is shown in the editor by a `play`, a `reset` and a `stop`, each pinned panel of the rail is opened and closed by its tab (a panel a press does
  not show is the finding `editor.rail_panel_missing`, one the next press leaves `editor.rail_panel_left`), then "Reset to Defaults", which gives the start
  layout back (a panel it leaves open is the finding `editor.reset_panel_left`). Last, a panel is opened from "All" (`editor.all_panel_missing`) and
  pinned there (`editor.pin_missing`), then sent to each place by the buttons of its header (a panel that `places` of `editor_panels` or the screen does
  not show where it was sent is `editor.panel_place_wrong`), and a reset drops the pin and the place (`editor.reset_place_left`); a picture of each.
  Nothing is saved, so a write of the content file is the finding `editor.content_file_written`.
  The `ui` scene's `ui_tree` is not checked: the canvas of the `Screen` space takes the shape of the viewport panel while the stress grid
  fills a view of its own size, so the labels of the second column are `OutsideCanvas`: a property of the scene, not of the editor.
  Session `<out>/panels`.

The editor runs with `--content-overlay=<out>/<session>/content-overlay` (`QaSession` does it), so Save writes the overlay's copy, which
`editor_state` names (`file`), and the tracked `tools/stress/config/SceneConfig.xml` is never written. The executable still has to be this checkout's
(the content roots are compiled into it): the session's guard is the second line and a write of the checkout is the finding
`editor.content_file_written`. The script ends by comparing the checkout's file with its bytes at the start; a difference is exit 1.

Exit code: 0 no bug (known deviations do not count), 1 a bug (the session folders hold `bugs/`, `report.md`, `shots/`), 2 a bad option or an `--out` inside a
git work tree, 77 no executable or a build without the editor (`status.runMode` Play).
"""

import argparse
import contextlib
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Sequence

TOOLS_DIR = Path(__file__).resolve().parents[2]
ENGINE_ROOT = TOOLS_DIR.parent  # the folder that holds .claude/rules/qa-project.md: `EDITOR_CONTENT_FILES` is relative to it
sys.path.insert(0, str(TOOLS_DIR / "qa"))
sys.path.insert(0, str(TOOLS_DIR / "control"))
sys.path.insert(0, str(TOOLS_DIR / "shots"))

import bagi_play  # noqa: E402
import bagi_qa_checks as checks  # noqa: E402
import bagi_qa_editor as editor  # noqa: E402
import bagi_qa_repro as repro  # noqa: E402
import bagi_qa_scene_file as scene_file  # noqa: E402
import png_ops  # noqa: E402
from bagi_qa import NoEditorError, QaSession  # noqa: E402
from bagi_session import SessionError  # noqa: E402

EXIT_OK = bagi_play.EXIT_PASSED
EXIT_BUG = bagi_play.EXIT_FAILED
EXIT_USAGE = bagi_play.EXIT_USAGE
EXIT_SKIPPED = bagi_play.EXIT_SKIPPED

INVARIANTS = Path(__file__).resolve().with_name("invariants.py")
CHARTER_EDIT = "edit"
CHARTER_PANELS = "panels"
CHARTER_ALL = "all"
EDIT_TEXT = "The editor: edit, save and reload a scene"
PANELS_TEXT = "The editor: panels and chords, no save"
SESSION_EDIT = "edit"
SESSION_RELOAD = "reload"
SESSION_PANELS = "panels"

EDIT_FLAGS = ["--stress-scene=entities", "--stress-count=1"]
RESET_UI = {"scene": "ui", "count": 5}
SCENE_FILE_NAME = "StressEntities"  # the scene of `entities` in SceneConfig.xml
EDITED_NODE = "Run"
EDITED_COMPONENT = "TransformComponent"
EDITED_NUMBER = 37
EDITED_LAYER = 3
RENAMED_NODE = "RunEdited"
GENERATED_NODE = "Entity"  # what StressEntitiesComponent makes under `Field`
EDITS = [  # the rename first: the later edits name the node by its new name, which is where the saved file has it
    {"kind": "node-name", "path": EDITED_NODE, "new_name": RENAMED_NODE},
    {"kind": "component-attribute", "path": RENAMED_NODE, "component": EDITED_COMPONENT, "name": "x", "value": str(EDITED_NUMBER)},
    {"kind": "attribute", "path": RENAMED_NODE, "name": "layer", "value": str(EDITED_LAYER)},
]
EDITOR_SHOT_SIZE = 1280  # the editor's text is unreadable at the session's default 640
PALETTE_FILTER = "app panel"
PALETTE_FILTER_ROW = "App Panel"
PALETTE_NO_MATCH = "zzzz"
SETTLE_FRAMES = 3

NAME_MOVE_FAILED = "editor.move_failed"
NAME_MARKER_MISSING = "editor.dirty_marker_missing"
NAME_SAVED_FILE_MISSING = "editor.saved_file_missing"
NAME_DIRTY_AFTER_SAVE = "editor.dirty_after_save"
NAME_RELOAD_NODE_MISSING = "editor.reload_node_missing"
NAME_PANEL_MISSING = "editor.panel_missing"
NAME_CHORD_NO_EFFECT = "editor.chord_no_effect"
NAME_PALETTE_FILTER = "editor.palette_filter_wrong"
NAME_RAIL_PANEL = "editor.rail_panel_missing"
NAME_RAIL_PANEL_LEFT = "editor.rail_panel_left"
NAME_RESET_PANEL = "editor.reset_panel_left"
NAME_ALL_PANEL = "editor.all_panel_missing"
NAME_PIN = "editor.pin_missing"
NAME_PANEL_PLACE = "editor.panel_place_wrong"
NAME_RESET_PLACE = "editor.reset_place_left"
RESET_TABS = ("Scene", "Console")  # opened last, one of each place, so the reset after it has panels to close
MOVED_PANEL = "Field Help"  # its asset pins it not and puts it on the left, so each move and the pin change something
HEADER_MOVES = ((editor.PLACE_BOTTOM, editor.HEADER_BOTTOM), (editor.PLACE_WINDOW, editor.HEADER_WINDOW), (editor.PLACE_LEFT, editor.HEADER_LEFT))
RESET_MEMBERS = ("open", "place", "pinned")  # of a row of `places`: what a reset gives back


@dataclass
class Played:
    """One session of a charter, finished: its folder is where the report, the shots and the bug drafts are."""

    name: str
    session: QaSession
    drafts: list[Path]


def launch(session: QaSession, exe: Path, flags: Sequence[str], content_overlay: Path | None = None) -> None:
    """Starts the editor; once more on another port when `free_port()` lost the race. NoEditorError for a build without the editor."""
    for attempt in range(2):
        try:
            session.launch(exe=str(exe), extra=flags, editor=True, content_overlay=content_overlay)
            return
        except NoEditorError:
            raise
        except SessionError as error:
            if attempt == 0 and repro.PORT_TAKEN_MARKER in str(error):
                continue
            raise


def finish(name: str, session: QaSession) -> Played:
    finished = session.finish()
    return Played(name, session, finished.drafts)


def abandon(session: QaSession) -> None:
    """Ends a session whose charter died on an unexpected exception: the game is stopped and the guard run, then the exception goes on."""
    with contextlib.suppress(SessionError):
        session.finish()


def move_failed(session: QaSession, error: SessionError) -> None:
    """A move that could not be made is the editor not showing what a person sees, or a game that is gone: a finding, and the charter ends."""
    session.flag(NAME_MOVE_FAILED, str(error), {"error": str(error)})


def play_edit(exe: Path, out: Path, content_file: Path, invariants: checks.Invariants) -> tuple[Played, bytes | None]:
    """Edit and Save; the overlay's saved file is compared with the checkout's one and its bytes are given back (None when the charter did not get there)."""
    session = QaSession(out / SESSION_EDIT, EDIT_TEXT, INVARIANTS)
    launch(session, exe, EDIT_FLAGS)
    saved: bytes | None = None
    try:
        before = content_file.read_bytes()
        editor.open_panel(session, editor.SCENE_EDITOR)
        editor.widen_left_dock(session)
        editor.select_node(session, EDITED_NODE)
        session.shot("selected", EDITOR_SHOT_SIZE)
        editor.open_component(session, EDITED_COMPONENT)
        editor.set_number_field(session, editor.field_label(0), EDITED_NUMBER, EDITED_COMPONENT)
        editor.set_number_field(session, editor.LAYER_FIELD, EDITED_LAYER)
        editor.rename_selected(session, RENAMED_NODE)
        if not editor.dirty(session):
            session.flag(NAME_MARKER_MISSING, "the Scene Editor shows no (unsaved changes) after three edits")
        session.shot("edited", EDITOR_SHOT_SIZE)
        session.note(f"edited {EDITED_NODE}: {EDITED_COMPONENT} x = {EDITED_NUMBER}, layer = {EDITED_LAYER}, name = {RENAMED_NODE}")
        if editor.dirty(session):
            editor.save(session)
            if editor.any_dirty(session):
                session.flag(NAME_DIRTY_AFTER_SAVE, "a panel of the editor still has unsaved changes after Save")
            saved_file = Path(editor.scene_document(session)["file"])
            if saved_file.is_file():
                saved = saved_file.read_bytes()
                session.note(f"saved through the Save button into {saved_file} and compared with the checkout's file")
                for violation in compare(before, saved, invariants):
                    session.flag(violation.name, violation.message)
            else:
                session.flag(NAME_SAVED_FILE_MISSING, f"after Save the file {saved_file} that editor_state names does not exist")
            session.shot("saved", EDITOR_SHOT_SIZE)
    except SessionError as error:
        move_failed(session, error)
    except scene_file.SceneFileError as error:
        session.flag(NAME_MOVE_FAILED, f"the charter's own edits do not fit the file before: {error}")
    except BaseException:
        abandon(session)
        raise
    return finish(SESSION_EDIT, session), saved


def compare(before: bytes, saved: bytes, invariants: checks.Invariants) -> list[checks.Violation]:
    generated = invariants.editor_generated.get(SCENE_FILE_NAME, ())
    return scene_file.compare_scene_files(before, saved, SCENE_FILE_NAME, EDITS, ignore_children_of=generated, added_defaults=invariants.editor_added_defaults)


def play_reload(exe: Path, out: Path, overlay: Path) -> Played:
    """A fresh start on the overlay the edit session saved into: nothing reloads a live scene, so this is what 'reload' is. The hierarchy shows the renamed node."""
    session = QaSession(out / SESSION_RELOAD, EDIT_TEXT + " (the start after the save)", INVARIANTS)
    launch(session, exe, EDIT_FLAGS, content_overlay=overlay)
    try:
        editor.open_panel(session, editor.SCENE_EDITOR)
        editor.widen_left_dock(session)
        found = editor.rows_matching(session, RENAMED_NODE)
        if RENAMED_NODE not in found:
            session.flag(NAME_RELOAD_NODE_MISSING, f"the hierarchy of the second start has no node '{RENAMED_NODE}'; the search left {found}")
        else:
            editor.select_node(session, RENAMED_NODE)
        generated = editor.rows_matching(session, GENERATED_NODE).count(GENERATED_NODE)
        session.note(f"the second start shows {generated} '{GENERATED_NODE}' rows under Field (an editor that edits makes none: these are the ones the saved file holds)")
        session.shot("reloaded", EDITOR_SHOT_SIZE)
    except SessionError as error:
        move_failed(session, error)
    except BaseException:
        abandon(session)
        raise
    return finish(SESSION_RELOAD, session)


def play_panels(exe: Path, out: Path) -> Played:
    """Every known panel from the menu of its category, a chord, the palette and its filter, the rail: a picture of each, and the content file never written."""
    session = QaSession(out / SESSION_PANELS, PANELS_TEXT, INVARIANTS, ui_every=0)
    launch(session, exe, EDIT_FLAGS)
    try:
        known, unknown = editor.view_panels(session)
        if unknown:
            session.note(f"the menus list items this charter does not know: {unknown}")
        for title in known:
            editor.open_panel(session, title)
            session.shot(f"panel-{title}", EDITOR_SHOT_SIZE)
        session.note(f"opened {len(known)} panels from their category menus: {known}")
        chord(session)
        palette(session)
        ui_scene(session)
        rail(session)
        all_and_places(session)
    except SessionError as error:
        move_failed(session, error)
    except BaseException:
        abandon(session)
        raise
    return finish(SESSION_PANELS, session)


def ui_scene(session: QaSession) -> None:
    """Only the running game shows another scene, so this one is played for its picture and stopped."""
    session.call("play")
    session.reset(**RESET_UI)
    session.step(SETTLE_FRAMES)
    session.shot("ui-scene", EDITOR_SHOT_SIZE)
    session.call("stop")
    session.note("the ui scene shown in the editor; its ui_tree is not checked (the canvas takes the shape of the viewport panel, see qa-project.md)")


def chord(session: QaSession) -> None:
    """The App panel's chord shuts it and opens it again. It is opened first: a later panel of the left column took its place."""
    editor.open_panel(session, "App Panel")
    for expected in (False, True):
        editor.press_chord(session, editor.APP_PANEL_CHORD)
        session.step(editor.PANEL_CLOSE_FRAMES)
        if editor.panel_open(session, "App Panel") != expected:
            session.flag(NAME_CHORD_NO_EFFECT, f"after Ctrl+Shift+G the App panel is {'open' if not expected else 'closed'}, expected {'open' if expected else 'closed'}")
    session.shot("chord-game-panel", EDITOR_SHOT_SIZE)


def rail(session: QaSession) -> None:
    """Each pinned panel opens by its tab and closes by the next press; the reset then leaves the Viewport alone."""
    for label, title in editor.RAIL_TABS.items():
        editor.close_panel(session, title)  # one behind another tab draws no window and stays open: its first press brings it forward
        editor.press_tab(session, label)
        if not editor.panel_open(session, title):
            session.flag(NAME_RAIL_PANEL, f"a press of the tab {label} does not show the panel {title}")
        session.shot(f"rail-{label}", EDITOR_SHOT_SIZE)
        editor.press_tab(session, label)
        if editor.panel_open(session, title):
            session.flag(NAME_RAIL_PANEL_LEFT, f"a second press of the tab {label} leaves the panel {title} open")
    for label in RESET_TABS:
        editor.press_tab(session, label)
    editor.reset_layout(session)
    session.step(editor.PANEL_CLOSE_FRAMES)
    left = [title for title in editor.RAIL_TABS.values() if editor.panel_open(session, title)]
    if left:
        session.flag(NAME_RESET_PANEL, f"after Reset to Defaults the panels {left} are still open")
    session.shot("rail-reset", EDITOR_SHOT_SIZE)
    session.note(f"opened and closed the panels of the tabs {list(editor.RAIL_TABS)} and reset the layout")


def all_and_places(session: QaSession) -> None:
    """From the start layout: a panel opened and pinned from "All", sent to each place by its header, and a reset that forgets both."""
    editor.reset_layout(session)
    start = editor.panel_row(session, MOVED_PANEL)
    editor.open_all(session)
    session.shot("all", EDITOR_SHOT_SIZE)
    editor.close_all(session)
    editor.open_from_all(session, MOVED_PANEL)
    if not editor.panel_open(session, MOVED_PANEL):
        session.flag(NAME_ALL_PANEL, f"a press on its row in \"All\" does not show the panel {MOVED_PANEL}")
    editor.pin_from_all(session, MOVED_PANEL)
    if not (editor.panel_row(session, MOVED_PANEL).get("pinned") and editor.has_tab(session, MOVED_PANEL)):
        session.flag(NAME_PIN, f"after its pin in \"All\" the panel {MOVED_PANEL} is not pinned or has no tab on the rail")
    for place, button in HEADER_MOVES:
        editor.press_header(session, MOVED_PANEL, button)
        told, shown = editor.panel_row(session, MOVED_PANEL).get("place"), editor.shown_place(session, MOVED_PANEL)
        if (told, shown) != (place, place):
            session.flag(NAME_PANEL_PLACE, f"{MOVED_PANEL} was sent to {place}: `places` says {told} and the screen shows {shown}")
        session.shot(f"moved-{place}", EDITOR_SHOT_SIZE)
    editor.reset_layout(session)
    session.step(editor.PANEL_CLOSE_FRAMES)
    after = editor.panel_row(session, MOVED_PANEL)
    left = {member: after.get(member) for member in RESET_MEMBERS if after.get(member) != start.get(member)}
    if left or editor.has_tab(session, MOVED_PANEL):
        session.flag(NAME_RESET_PLACE, f"after Reset to Defaults {MOVED_PANEL} keeps {left or 'its tab on the rail'}")
    session.note(f"opened and pinned {MOVED_PANEL} from All, moved it by its header to {[place for place, _ in HEADER_MOVES]} and reset the layout")


def palette(session: QaSession) -> None:
    editor.open_palette(session)
    session.imgui_type(PALETTE_FILTER)
    rows = editor.palette_rows(session)
    if PALETTE_FILTER_ROW not in rows:
        session.flag(NAME_PALETTE_FILTER, f"the palette filtered by '{PALETTE_FILTER}' lists {rows}, not '{PALETTE_FILTER_ROW}'")
    session.shot("palette", EDITOR_SHOT_SIZE)
    session.imgui_key("A", ["ctrl"])
    session.imgui_type(PALETTE_NO_MATCH)
    rows = editor.palette_rows(session)
    if rows:
        session.flag(NAME_PALETTE_FILTER, f"the palette filtered by '{PALETTE_NO_MATCH}' still lists {rows}")
    editor.close_palette(session)


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", type=Path, required=True, help="the BagiStress executable of this checkout (the content roots are compiled into it)")
    parser.add_argument("--out", type=Path, required=True, help="the folder of the sessions, outside every git work tree")
    parser.add_argument("--charter", choices=(CHARTER_EDIT, CHARTER_PANELS, CHARTER_ALL), default=CHARTER_ALL, help="default: %(default)s")
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    out = args.out.expanduser().resolve()
    if png_ops.inside_git_work_tree(out):
        print(f"ERROR {out} is inside a git work tree: the sessions write pictures and recordings that are never committed")
        return EXIT_USAGE
    if not args.exe.is_file():
        print(f"SKIPPED: {args.exe} does not exist")
        return EXIT_SKIPPED
    exe = args.exe.resolve()
    try:
        invariants = checks.load_invariants(INVARIANTS)
        content_file = ENGINE_ROOT / invariants.editor_content_files[0]
        content_at_start = content_file.read_bytes()
        out.mkdir(parents=True, exist_ok=True)
    except (checks.InvariantsError, IndexError, OSError) as error:
        print(f"ERROR {error}")
        return EXIT_USAGE
    played: list[Played] = []
    try:
        if args.charter in (CHARTER_EDIT, CHARTER_ALL):
            first, saved = play_edit(exe, out, content_file, invariants)
            played.append(first)
            if saved is not None and first.session.content_overlay is not None:
                played.append(play_reload(exe, out, first.session.content_overlay))
        if args.charter in (CHARTER_PANELS, CHARTER_ALL):
            played.append(play_panels(exe, out))
    except NoEditorError as error:
        print(f"SKIPPED: {error}")
        return EXIT_SKIPPED
    except SessionError as error:
        print(f"ERROR {error}")
        return EXIT_USAGE
    code = report(played, out)
    if content_file.read_bytes() != content_at_start:
        print(f"FOUND the checkout's {content_file} differs from its bytes at the start: the editor wrote it although it ran with an overlay")
        return EXIT_BUG
    return code


def report(played: Sequence[Played], out: Path) -> int:
    bugs = 0
    for item in played:
        session = item.session
        print(f"CHARTER {item.name}: {session.calls} calls, {len(session.bugs)} bug(s), {len(session.known)} known")
        for finding in session.bugs:
            print(f"FOUND {finding.name}  after call {finding.call_index}\n  {finding.message}")
        for finding in session.known:
            print(f"KNOWN {finding.name}\n  {finding.message}")
        for note in session.notes:
            print(f"NOTE {note}")
        for path in item.drafts:
            print(f"DRAFT {path}")
        bugs += len(session.bugs)
    print(f"OUT {out}")
    return EXIT_BUG if bugs else EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
