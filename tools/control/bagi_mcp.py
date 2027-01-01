#!/usr/bin/env python3
"""MCP server (stdio) that lets a model start, play, look at and debug a BagiEngine app over the control API.

    pip install -r tools/control/requirements.txt
    claude mcp add bagi -- .venv/bin/python tools/control/bagi_mcp.py       # Windows: .venv\\Scripts\\python

The tools map onto the control API of the engine (src/Modules/RemoteControl/CLAUDE.md); the work is done by
bagi_session.py. The engine has no MCP dependency: this is a separate process that talks WebSocket to the app.
"""

import atexit
import functools
import json
from typing import Annotated, Any, Callable

from mcp.server.mcpserver import Image, MCPServer
from mcp.server.mcpserver.exceptions import ToolError
from pydantic import PlainValidator, WithJsonSchema

import bagi_guide
import bagi_hints
import bagi_mcp_scenarios
import bagi_project
import bagi_scripts
from bagi_control_client import ControlError
from bagi_image import ImageError, run_image_diff
from bagi_session import AppSession, SessionError, event_occurs, pointer_equals
from bagi_session import version_moved as version_moved_condition

INSTRUCTIONS = """\
Plays, tests and edits apps of BagiEngine (a C++ engine: scenes of nodes with components) through their control API.

Call guide() first: what the engine is, which tools to use in which order, and what this machine has built. guide("project"), guide("content"),
guide("bindings"), guide("scripts") and guide("testing") go deeper.

launch_app starts a built app (editor=True to change content), connect reaches one that runs with --control, quit ends it. project_new makes an app
of data alone. Scenes are never written as XML by hand.
"""

session = AppSession(client_name="mcp")
server = MCPServer("bagi", instructions=INSTRUCTIONS)


def _node_reference(value: object) -> str | int:
    # A bool or a whole float is refused: taken as an id it would write to a node nobody named
    if isinstance(value, str) or type(value) is int:
        return value
    raise ValueError("a node is a path (a string) or an id (an integer)")


def _optional_node_reference(value: object) -> str | int | None:
    return None if value is None else _node_reference(value)


# The annotated type stays `str`: for any other the package reads a text as JSON first, and the path "null" or "[1]" would not arrive as a path
_PATH_OR_ID = [{"type": "string"}, {"type": "integer"}]
NodeRef = Annotated[str, PlainValidator(_node_reference), WithJsonSchema({"anyOf": _PATH_OR_ID})]
OptionalNodeRef = Annotated[str, PlainValidator(_optional_node_reference), WithJsonSchema({"anyOf": [*_PATH_OR_ID, {"type": "null"}]})]


def reports_errors(tool: Callable[..., Any]) -> Callable[..., Any]:
    """Makes a refusal of the app or of the session reach the model as the text of the error ("illegal_action: ..."), with what to do on a second line.

    The server shows the model the message of a ToolError only; any other exception becomes "Error executing tool", which
    would hide the error code the model needs to correct itself.
    """

    @functools.wraps(tool)
    def wrapper(*args: Any, **kwargs: Any) -> Any:
        try:
            return tool(*args, **kwargs)
        except (ControlError, SessionError, ImageError, bagi_guide.GuideError, bagi_project.ProjectError) as error:
            raise ToolError(bagi_hints.explain(error)) from error

    return wrapper


@server.tool()
@reports_errors
def guide(topic: str = "start") -> str:
    """How to use these tools; read it first. No topic: what the engine is, the workflow, the list of topics and what this machine has built.

    topic: "content", "bindings", "testing" and the others the start topic lists.
    """
    return bagi_guide.read(topic, bagi_guide.LOCAL)


@server.tool()
@reports_errors
def launch_app(
    exe: str = "",
    headless: bool = True,
    manual_clock: bool = True,
    preset: str = "",
    app: str = "",
    record: str = "",
    window: str = "",
    density: float | None = None,
    editor: bool = False,
    content_overlay: str = "",
    project: str = "",
) -> dict[str, Any]:
    """Starts an app executable with the control API and connects to it (an app started earlier by this server is stopped).
    Its whole run, in either mode, has values of `bagi.store` of its own: the person's saved values are neither read nor changed.

    exe: path of the built app, relative to where this server runs (the repository root) or absolute.
    preset, app: instead of exe, the CMake preset that built it and the name of the program (build/<preset>/bin/<app>). Give exe or both of these.
    headless: no window, drawn in memory by the software renderer; screenshots work only like this. False opens a real window.
    manual_clock: game time moves only on step (deterministic). False runs it on the real clock.
    record: the path of a scenario file to record the session to, as record_start does (error codes and version steps).
    window: "WxH" in window units (64 to 4096 each), the start size of the headless window instead of the one in the app's config, e.g. "390x844".
    density: the start pixel density (0.5 to 4, default 1): the pictures are round(size * density) pixels. Both need headless; set_window changes them later.
    editor: start in the editor run mode (--editor), headless too: a screenshot is the whole editor window; status.runMode says which mode runs (Play in a build without the editor).
    An editor starts with its scenes edited (status.playState "Edit"): no app is active, and get_state, perform_action, reset and an app's editor commands are
    refused with no_active_app until play.
    content_overlay: a folder (made when missing, outside every git repository) that every write through the config save, the node-file save and the mounted paths goes into instead of the content
    files, in either mode; the Generate panel's presets and sets are not redirected. editor_state names the copy in `file` (needs editor).
    project: the folder of a data-only app (project_new makes one) for the program BagiPlayer to run, relative to where this server runs or absolute.
    Like content_overlay it is not written into a recording's header, so such a file replays only when the player of it is given the project again.
    Answers the port, the clock status and the apps the executable has.
    """
    return session.launch(exe, headless=headless, manual_clock=manual_clock, preset=preset, app=app, record=record or None, window=window or None, density=density, editor=editor, content_overlay=content_overlay or None, project=project or None)


@server.tool()
@reports_errors
def project_new(folder: str, name: str, scenes: list[str] | None = None, template: str | None = None) -> dict[str, Any]:
    """Makes the folder of a data-only app, which launch_app(app="BagiPlayer", project=folder) runs; guide("project") has the steps.

    folder: a folder that does not exist or is empty, relative to where this server runs or absolute.
    name: the name of the app.
    scenes: the names of its scenes (letters, digits and _), ["Main"] without it. The first is the scene the app starts with and the editor edits.
    Each scene gets a node `Screen` with an empty UI canvas and a node `Bindings` that runs the bindings document `AppBindings`, which has no rule yet.
    template: start from a ready project instead (scenes is then left out):
      "empty": what project_new makes without it.
      "lanterns": Lantern Row, a puzzle of five lanterns, a UI canvas driven by one script.
      "rain-barrel": Rain Barrel, move a barrel under falling drops; scene nodes moved by one script.
      "echo-bells": Echo Bells, repeat a growing sequence of lit bells; a script that keeps time.
    Answers the absolute folder, the scenes and the files written.
    """
    return bagi_project.create_project(folder, name, scenes, template)


@server.tool()
@reports_errors
def connect(port: int = 8765, host: str = "127.0.0.1", record: str = "") -> dict[str, Any]:
    """Connects to an app that is already running with --control (a person's window, for example).

    record: the path of a scenario file to record to; the app may be past its start, and the file replays from a fresh start (the answer says so).
    """
    return session.connect(host=host, port=port, record=record or None)


@server.tool()
@reports_errors
def status() -> dict[str, Any]:
    """The frame number, the game time, whether the manual clock is on and `log`: how many warnings and errors the app has logged since its start."""
    return session.call("status")


@server.tool()
@reports_errors
def get_state() -> dict[str, Any]:
    """The state of the active app: {app, version, state}. `version` grows with every change of the state.

    The shape of `state` is the app's own: every app documents it in its control adapter (BagiStress: scene, count, language).
    """
    return session.call("get_state")


@server.tool()
@reports_errors
def list_actions() -> dict[str, Any]:
    """The actions the app takes right now: {app, version, actions}. Pass one of them to perform_action unchanged.

    Each app lists its own action types (BagiStress: {"type": "set_count", "count": N}, {"type": "set_scene", "scene": "ui"}).
    """
    return session.call("list_actions")


@server.tool()
@reports_errors
def perform_action(action: dict[str, Any]) -> dict[str, Any]:
    """Plays one action from list_actions, e.g. BagiStress's {"type": "set_count", "count": 1000}. Answers the outcome of the action.

    A refused action is an error and changes nothing: illegal_action (not legal now), game_over, invalid_params (malformed);
    an app may add its own codes.
    """
    return session.call("perform_action", action)


@server.tool()
@reports_errors
def set_state(state: dict[str, Any]) -> dict[str, Any]:
    """Loads a state into the app, in the form its own `get_state` gives; an app that cannot load one answers unsupported."""
    return session.call("set_state", state)


@server.tool()
@reports_errors
def reset(options: dict[str, Any] | None = None) -> dict[str, Any]:
    """Starts the app over. An app may take options (a seed for a repeatable start, BagiStress: {"scene", "count"}); they are the app's own."""
    return session.call("reset", options)


@server.tool()
@reports_errors
def step(frames: int = 1, dt: float | None = None) -> dict[str, Any]:
    """Runs frames (1 to 36000) of dt seconds (0 to 0.25, default 1/60) on the manual clock and answers the clock after them and paused.

    The scene follows the state only through frames, so step after perform_action, reset or set_state before a screenshot.
    On the real clock it waits for that many frames instead and ignores dt.
    """
    return session.step(frames, dt)


@server.tool()
@reports_errors
def play(paused: bool | None = None) -> dict[str, Any]:
    """Starts the app of an editor (launch_app with editor=True) from the scenes being edited and answers {paused, playState: "Play", testValues}.

    Until stop the scene cannot be saved. It acts at once: the next call sees the running app; step to let it move. paused=True holds the app, paused=False
    releases it (manual_clock on the manual clock), also one that plays already. An app in the Play run mode answers not_editor: it always plays.
    `unsaved` names documents with unsaved edits, which the game reads as saved (doc_save).
    """
    return session.call("play", given(paused=paused))


@server.tool()
@reports_errors
def stop() -> dict[str, Any]:
    """Stops the app of an editor and brings the scenes back as they were at play, dropping what the app and the edits made meanwhile did to them. Answers
    {playState}: "Edit", or "Play" for an editor that never was in Edit. An app in the Play run mode answers not_editor.
    """
    return session.call("stop")


@server.tool()
@reports_errors
def set_window(
    width: int,
    height: int,
    density: float | None = None,
    user_scale: float | None = None,
    safe_area: dict[str, float] | list[float] | None = None,
) -> dict[str, Any]:
    """Changes the window of an app launched headless (a phone, a Retina display, a notch) and answers its `window` object after one frame.

    width, height: window units, 64 to 4096 integers. density: the pixel density, 0.5 to 4; the picture and `ui_tree` `outputRect` are round(size * density)
    pixels, at most 8192 a side. user_scale: the UI scale of the player, 0.5 to 3 (out of range is an error, never clamped). safe_area: {top, right, bottom, left} in
    window units, or a list of four numbers in that order; all four are required, [0, 0, 0, 0] clears it; the insets are not negative and leave the window a
    non-empty area. A value left out keeps its current value. Everything is checked first: an error changes nothing.
    ui_tree and screenshot right after the answer are of the new size (the frame has laid the scene out). A real window (launch_app headless=False, connect)
    answers not_headless; a value outside the limits is invalid_params and the message names it. The answer, like `status`, has width, height, density,
    displayScale, safeArea, outputWidth, outputHeight, userScale and headless.
    """
    return session.set_window(width, height, density, user_scale, safe_area)


@server.tool()
@reports_errors
def editor_state() -> dict[str, Any]:
    """The unsaved changes of the editor panels (an app launched with editor=True): {anyDirty, documents} sorted by `id`.

    A document is {id, kind, name, dirty, path, file}: kind is scene, nodeFile, config, library, uiDocument, material or appDocument; `dirty` is what the panel's Save button (or
    the doc_save method, for a document no panel holds) would write; `path` is the virtual path (config/SceneConfig.xml) and `file` the real file a save
    writes (the copy in the content_overlay of launch_app, when one was given). An app in the Play run mode is an error that says to launch with
    editor=True.
    """
    return session.editor_state()


@server.tool()
@reports_errors
def log_mark() -> dict[str, Any]:
    """A mark of the app's log now: {mark, warnings, errors} (the totals since the start).

    Call it before a run and pass `mark` to log_since afterwards: that answers exactly what the run logged. Use it to check that nothing went wrong.
    """
    return session.log_mark()


@server.tool()
@reports_errors
def log_since(mark: int, level: str = "warning") -> dict[str, Any]:
    """The warnings and errors the app logged since a mark of log_mark (0 is the start of the app): {lines, warnings, errors, dropped, next, truncated?}.

    lines: {sequence, level, time, message, category?}, oldest first, at most the newest 200 (`truncated`). level: "warning" (warnings and errors, the default) or
    "error" (errors only); `warnings` and `errors` count every kept line since the mark whatever the level. `dropped` lines are lost already (a very noisy
    app), so the counts are then lower bounds. `next` is the mark to use for the next check. A clean run is `errors: 0, dropped: 0`.
    """
    return session.log_since(mark, level)


@server.tool()
@reports_errors
def log_subscribe(enabled: bool, level: str = "warning") -> dict[str, Any]:
    """Turns on or off the push of the event `log` (one per new warning or error line, at most 16 per frame) for the app; it is off by default.

    level: "warning" (default) or "error". The pushes come in with later calls; they are for a client that reads events, a model usually asks log_since instead.
    """
    return session.log_subscribe(enabled, level)


@server.tool()
@reports_errors
def batch(calls: list[dict[str, Any]], continue_on_error: bool = False) -> dict[str, Any]:
    """Runs many calls in order in one request: use it for a run of actions, steps and reads instead of one call each.

    calls: 1 to 1000 objects {"method": "perform_action", "params": {...}} (params may be left out; any method of list_methods works, except `batch` and
    `quit`, which that call's entry refuses). Answers {results, stopped?}: one entry per call run, {"ok": true, "result": ...} or {"ok": false, "error": {code,
    message}}. An error ends the batch (`stopped` is the index of that call; the calls after it did not run) unless continue_on_error. A step inside
    waits for its frames and the calls behind it run after them. The answer holds every answer, so a batch of screenshots is large.
    """
    return session.batch(calls, continue_on_error)


@server.tool()
@reports_errors
def run_until(
    pointer: str | None = None,
    equals: Any = None,
    version_moved: bool = False,
    event: str | None = None,
    event_equal: dict[str, Any] | None = None,
    max_frames: int = 600,
    dt: float | None = None,
) -> dict[str, Any]:
    """Runs frames until a condition holds, instead of polling get_state with step: {met, frames, reason?, app?, version?, frame, totalTime, ...}.

    Give exactly one condition. pointer (with equals): the JSON pointer (RFC 6901, "/state/score") into what get_state answers ({app, version, state}) equals
    `equals` (JSON equality; `equals` left out means null); a missing path is not met. version_moved: the state version differs from the one at the start of
    the call. event: the name of a push that arrives after the call began ("state_changed"), event_equal the members its data has to carry.
    The condition is checked before the first frame (`frames: 0`) and after every frame. max_frames (1 to 36000, default 600) and dt (seconds per frame on the
    manual clock, default 1/60) are as in step. Reaching the limit is not an error: `met: false`, `frames` = max_frames; look at `met`.
    """
    chosen = [name for name, given in (("pointer", pointer is not None), ("version_moved", version_moved), ("event", event is not None)) if given]
    if len(chosen) != 1:
        raise SessionError(f"give exactly one condition of pointer (with equals), version_moved and event, not {', '.join(chosen) if chosen else 'none'}")
    if event_equal is not None and event is None:
        raise SessionError("event_equal belongs to an event: give event too")
    if pointer is not None:
        condition = pointer_equals(pointer, equals)
    elif event is not None:
        condition = event_occurs(event, event_equal)
    else:
        condition = version_moved_condition()
    return session.run_until(condition, max_frames, dt)


@server.tool()
@reports_errors
def screenshot(max_size: int | None = None) -> list[str | Image]:
    """A PNG of the app after one more frame (needs an app launched headless on the software renderer), then a note when the picture lacks something (3D).

    max_size: the longer side is shrunk to at most this many pixels (16 to 4096, default 1024).
    """
    png, about = session.screenshot(max_size)
    image = Image(data=png, format="png")
    return [image, about["note"]] if "note" in about else [image]


@server.tool()
@reports_errors
def image_diff(a: str, b: str, out: str = "", threshold: int = 0, region: list[int] | None = None) -> list[str | Image]:
    """Compares picture b with picture a (the reference) and answers the numbers as JSON and a map of the difference as an image: a is dimmed to grey, red is changed.

    a, b: a PNG file (a path, `~` allowed, relative to where this server runs) or the word `screen`, the picture of the connected app now at full size
    (step first so it shows the last action). Two files need no app. Use it for a before and an after of a change, a render against its mockup (the
    mockup as b), or the same scene on two backends.
    threshold: a pixel is changed when any channel differs by more than this (0 to 255, default 0: any difference). Use a few units to ignore anti-aliasing.
    region: [x0, y0, x1, y1] in pixels of a, corners inclusive, to compare only that box; a box found in an earlier answer (`boundingBox`, `regions`) can be given back as it is.
    out: a file to write the full-size map to (the folder must exist, outside every git repository); the answer then has `out`. The image in the answer is the map
    shrunk to at most 1024 pixels.
    A b of another size is scaled to the size of a (`scaled`; `aspectDiffers` when its shape differs, so it was stretched); a 3 channel picture beside a 4 channel one is compared on RGB.
    Answers `equal`, `changed` and `compared` pixels, `share` (0 to 1), `boundingBox` of all changes (null when none), the biggest `regions` ({box, changed, shareOfPicture}),
    and what was done to the pictures. An unreadable file or a bad region is an error that says so.
    """
    stats, preview = run_image_diff(session, a, b, out, threshold, region)
    return [json.dumps(stats), Image(data=preview, format="png")]


@server.tool()
@reports_errors
def ui_tree() -> dict[str, Any]:
    """The in-app UI of the active scene: {scene, canvases}. Step a frame first, the rects are those of the last drawn frame.

    A canvas has node, space, visible, modal, inputEnabled, takesInput, laidOut, scale, bounds and its elements (a tree) and the `issues` that the
    layout validator found (TouchTargetTooSmall, OutsideCanvas, TextDoesNotFit...). An element has type, name, visible, interactive, rect (UI units of
    the canvas) and outputRect (the pixels of a screenshot), text for an element with a text component (a label or a button), and children. A button (an element with a clicker) also has action, disabled (its own or its
    group's: whether a click does anything), value (sent with the action; "" for a plain button) and selected (the segment of a choice group that the
    bound variable names). A choice group (type UISegmented) has bind (the variable), selectedValue and disabled; its segments are its children. A toggle
    (a toggle row, with its caption as text) has bind, onValue, offValue, checked, action and disabled; a progress bar (UIProgressBar) bind, minValue, maxValue and
    fraction (0..1); a slider bind, minValue, maxValue, step, sliderValue (a number; a slider has no value), fraction (0..1), action and disabled. The selection, checked,
    sliderValue and fraction are those of the moment of the call, the rects those of the last drawn frame. A canvas has `regions` too: [{name, rect}] sorted by
    name. An element deeper than 100 levels has `truncated` and no children.
    A text field has text (its value), bind, action, disabled, focused, caret (in code points) and anchor (with a selection), and composition,
    placeholder and maxLength when set.
    A scroll view (type UIScrollView) has scroll: {axis, offset, maxOffset, contentExtent, viewExtent, moving, snap}; an element cut away whole by it
    has clipped: true. ui_click refuses such an element: turn wheel_at over the view, step and ask again.
    A list (type UIListView) is a scroll view and has list: {bind, count, first, shown, columns}. Only the items near the view exist: its children are
    those, each with index (which item it shows); wheel_at over the list, step and ui_tree shows others.
    A tree view (type UITreeView) is a list of its visible rows and also has treeView: {multiSelect, renaming?}; each row has node (its key), depth,
    selected and, with children, expanded. ui_click with node reaches any node.
    A table (type UITable) has table: {columns: [{name, width, resizable, sortKey?, sort?: asc|desc}]}; its children are the header row and a list of
    the rows. A header cell and a row cell have column (the column's name). ui_click with index presses inside that row, without it a header cell;
    drag_at from just inside the right edge of a header cell resizes its column.
    A chart (an element with a UIChartComponent) has chart: {series: [{data, label, count, last?: {x, y}}], x: {min, max}, y: {min, max}, moved, heatmap?,
    pointer?}: the points of each series, its newest one and the ranges of the axes, as the data is at the call; moved is true while the ranges are what a
    zoom or a drag left. heatmap: {data, columns, rows, min?, max?}: the grid drawn (0 columns while there is none) and the values of the ends of its
    colours. pointer, while the pointer is over the plot: {x, y, points: [{data, x, y}], cell?: {column, row, value}}: what the readout shows, in data
    units; column and row count from 0 (a script counts from 1). click_at shows it at a point, wheel_at zooms and drag_at pans a chart with zoom;
    step, then ask.
    Tab pages (type UIPages) have bind and selectedValue; the pages are its children, visible says which one shows. An element with a badge has badge:
    {bind, count, kind}. One with a rolling counter has counter: {bind, rolling, target}, and its text is the number shown now.
    windows at the top is the window stack of the app: {stack: [ids, the top last], queue: [{window, value}]}, as it is now. A layer of windows
    (type UIWindowLayer) lists them in draw order, visible says which are open, and WindowDim is its dim under the top one. An element whose click opens or
    closes a window has window: {open, close}, "" for the one it leaves alone; ui_click presses it by its name.
    Not shown: the documents of RmlUi screens.
    """
    return session.call("ui_tree")


@server.tool()
@reports_errors
def ui_click(
    name: str,
    canvas: str | None = None,
    at: float | None = None,
    index: int | None = None,
    node: str | None = None,
    expand: bool | None = None,
    select: str | None = None,
    rename: bool | None = None,
) -> dict[str, Any]:
    """Presses the left mouse button on the middle of the visible button, toggle or slider called `name`, like a user, and answers where it clicked.

    canvas: the scene node of the canvas, when several canvases have an element of that name.
    index: the item of a list (see ui_tree) to look for `name` in; the name may be the item's own. An item the list does not show is not_clickable (turn
    wheel_at over the list, step, ask again), an index past the count not_found. Without it the first clickable element of the name is pressed.
    at: a number from 0 to 1, where along the element's width to press (default 0.5, the middle; anything else is invalid_params and nothing is pressed). This is
    how to set a slider: 0 asks for its minimum, 1 for its maximum, in between a value on its step grid; the answer's `value` is the text that came out.
    node: the key of a node of the tree view called `name`: expands its ancestors, scrolls its row into view and presses the row right of its indent. With one
    of expand (true or false: sets the expansion), select ("add", "remove", "toggle" or "range", as a modified click) and rename (true: then step() and
    ui_type() with no name) it does that and presses nothing. The answer adds node, index (the row) and expanded; action and value are the choice's. Not with
    index; a node the tree does not have is not_found, a hidden or disabled tree not_clickable.
    An element that cannot be pressed is an error:
    not_found (no such element), not_clickable (hidden, not a button, covered by another element, or its canvas takes no input; the message says
    which), no_scene, no_active_app (the scenes are edited: play() first). `consumed` in the answer says whether a handler took the press and `takenBy` which one: "element" (the element's own canvas),
    "target" (something drawn above it: a scene target such as a ClickableComponent, or another canvas; `action` and `value` are then empty because the element
    emitted nothing, the target did) or "none" (the app got the click, as a user's would).
    `action` and `value` in the answer are what the element emitted (a toggle: the value it asks for; a slider: the value under the press). Clicking a
    segment of a choice group, a toggle or a slider changes nothing by itself: the app sets the variable, so `step` and read `ui_tree` again to see the new
    state. A progress bar cannot be clicked. The action runs at once but the picture follows only after a step.
    """
    params: dict[str, Any] = {"name": name}
    if canvas is not None:
        params["canvas"] = canvas
    if at is not None:
        params["at"] = at
    if index is not None:
        params["index"] = index
    if node is not None:
        params["node"] = node
    if expand is not None:
        params["expand"] = expand
    if select is not None:
        params["select"] = select
    if rename is not None:
        params["rename"] = rename
    return session.call("ui_click", params)


@server.tool()
@reports_errors
def ui_back() -> dict[str, Any]:
    """Presses Back as a phone does, and answers {taken}: the top window that the screen shows closes, else the app's own Back handlers are asked.

    taken false: there was nothing to close, and the app does not quit as a phone's would. Step a frame after it, then read ui_tree.
    Errors: no_active_app (the scenes are edited: play() first).
    """
    return session.call("ui_back")


@server.tool()
@reports_errors
def ui_type(name: str | None = None, text: str | None = None, keys: list[str] | None = None, clear: bool = False, canvas: str | None = None, index: int | None = None) -> dict[str, Any]:
    """Types into a text field like a person, and answers {canvas, element, focused, text}: the field after the last key.

    name: the field to click first (the caret then goes to its end); without it the field that has the focus is typed into.
    clear: empties the field first. text: typed at the caret. keys: pressed after the text, in order: Backspace, Delete, Left, Right, Home, End, Enter
    (submits: the field's action is emitted), Escape, SelectAll, Shift+Left, Shift+Right, Shift+Home, Shift+End. What follows the loss of the focus is
    ignored. The field's filter and length limit apply, so read `text` in the answer. canvas: the scene node of the canvas, when the name is not unique.
    index: with name, the item of a list to look for the field in (as for ui_click).
    Errors: no_scene, not_found, not_clickable (hidden, covered, disabled...; the message says which), not_text_field, no_focus, invalid_params.
    """
    params: dict[str, Any] = {}
    if name is not None:
        params["name"] = name
    if canvas is not None:
        params["canvas"] = canvas
    if index is not None:
        params["index"] = index
    if clear:
        params["clear"] = True
    if text is not None:
        params["text"] = text
    if keys is not None:
        params["keys"] = keys
    return session.call("ui_type", params)


@server.tool()
@reports_errors
def scene_tree(node: OptionalNodeRef = None, limit: int | None = None) -> dict[str, Any]:
    """The nodes of the active scene, depth first: {scene, nodes: [{path, id, layer, name, components: [type names]}], truncated, view?}.

    view is {width, height}: the default view of the scene in scene units, absent for a scene with none (then a unit is an output pixel).
    A path is the names from below the scene root joined by '/' ("Board/Cell[2]"): a segment that ends in [n] is the n-th (from 0) child of that name, without
    it the first; inside a name write \\/, \\[ and \\\\ for the character. A path names a place, not an object: after a node was added, removed or renamed it
    may name another node, so list the tree again.
    An id is a number that names one node: it stays through adds, removes, moves and renames. The id of a removed node is node_not_found and goes to no
    other node. Ids are not saved and belong to this run of the app, so a recording that must replay uses paths.
    Pass a listed path (a string) or id (a number) as the `node` of the scene tools; a string is always a path.
    node: list only that node and what is below it. limit: the most nodes to list (1 to 5000, default 500); truncated says some are left out.
    Errors: no_scene, node_not_found, invalid_params (a bad path, id or limit).
    """
    params: dict[str, Any] = {}
    if node is not None:
        params["node"] = node
    if limit is not None:
        params["limit"] = limit
    return session.call("scene_tree", params)


@server.tool()
@reports_errors
def scene_find(
    name: str | None = None, component: str | None = None, field: str | None = None, value: bool | int | float | str | None = None, limit: int | None = None
) -> dict[str, Any]:
    """Finds the nodes of the active scene that meet every criterion given, instead of reading the whole scene_tree. Answers what scene_tree does:
    {scene, nodes: [{path, id, layer, name, components}], truncated}; nothing found is an empty `nodes`.

    name: a text the node's name contains (case-sensitive). component: a type name the node holds, as scene_get takes it. field and value (both, and component):
    a property path of that component, as scene_get's `path`, whose value equals `value`: a number equals a number of any width, a string a string, a bool a
    bool; no other kind matches, and a component without that path does not match. limit: the most nodes (1 to 5000, default 500).
    Generated nodes are searched too. Errors: no_scene, invalid_params (no criterion, field without value or component, a value that is no scalar, a bad
    limit), invalid_path (a malformed field).
    """
    return session.call("scene_find", given(name=name, component=component, field=field, value=value, limit=limit))


@server.tool()
@reports_errors
def scene_get(node: NodeRef, component: str, index: int | None = None, path: str | None = None) -> dict[str, Any]:
    """Reads a component of a node of the active scene: {node, id, component, path, value} with `path`, else {node, id, component, fields} with every saved field.

    A RigidBodyComponent with a simulated body also answers `live` {angularVelocity, awake, linearVelocity}: what it has reached, while `fields` keeps what was written.

    node: a node path (a string: '/' between names, [n] for a later namesake) or a node id (a number), as scene_tree lists them; the answer has both, and
    `node` is the node's path now when you gave the id. component: a type name of the node's components
    ("TransformComponent"); index: which of several of that type, from 0. path: one field ("x", "color.r").
    Errors: no_scene, node_not_found, component_not_found, invalid_params, and for path invalid_path, not_found, not_a_value.
    """
    params: dict[str, Any] = {"node": node, "component": component}
    if index is not None:
        params["index"] = index
    if path is not None:
        params["path"] = path
    return session.call("scene_get", params)


@server.tool()
@reports_errors
def scene_set(node: NodeRef, component: str, path: str, value: bool | int | float | str, index: int | None = None) -> dict[str, Any]:
    """Writes one field of a component of a node, as an edit in the editor's inspector does, and answers {node, id, component, path, value}: what the field
    holds now.

    node, component, index and path as in scene_get. The editor shows the user the node you changed, and the scene is unsaved until it is saved there. No node,
    component or list element is added or removed, and a node's name and layer cannot be written.
    A vector of three (a script's vector field too) takes "x,y,z"; a rotation takes degrees: a number about Z or "x,y,z". A field that names a node (a
    NodeRef, a script's node field) takes the node's path or id, "" clears it.
    A name field (a sprite id, an action, a texture path) takes a new text only while the program runs the editor (status.runMode "Editor"); in the
    Play mode only a text the app already knows, or "". A refused text is the error interning.
    Errors: no_scene, node_not_found, component_not_found, invalid_params, invalid_path, not_found, not_a_value, type_mismatch,
    out_of_range, read_only, hidden, interning, generated_node (a reference to a node made at run time). A refused write changes nothing.
    """
    params: dict[str, Any] = {"node": node, "component": component, "path": path, "value": value}
    if index is not None:
        params["index"] = index
    return session.call("scene_set", params)


def given(**members: Any) -> dict[str, Any]:
    """The params of a call without the members left at None, so an optional the model did not give is absent from the request.

    A member whose null means something (`parent` of scene_move_node, `node` of scene_put: the scene root) is put in the dict by hand.
    """
    return {name: value for name, value in members.items() if value is not None}


@server.tool()
@reports_errors
def scene_set_node(node: NodeRef, layer: int) -> dict[str, Any]:
    """Sets the draw layer of a node (an int32) through SceneNode::SetLayer, as one step of the scene edit history. Answers {id, layer, node}.

    node as in scene_get. A node's name is scene_rename_node's. Errors: no_scene, node_not_found, invalid_params.
    """
    return session.call("scene_set_node", {"node": node, "layer": layer})


@server.tool()
@reports_errors
def scene_add_node(
    name: str, parent: OptionalNodeRef = None, index: int | None = None, layer: int | None = None, components: list[dict[str, Any]] | None = None
) -> dict[str, Any]:
    """Adds a node named `name` below `parent` (a path or id; none: the scene root) at `index` (among all its children; none: the last). Answers {id, node}.

    layer is its draw layer; components are entries as scene_snapshot writes them ({type, ...fields}; a field left out has its default), all or nothing.
    One step of the scene edit history; undo takes it back with the same ids. A name the pool lacks goes in only while the program runs the editor.
    Errors: no_scene, node_not_found, generated_node, interning, invalid_params, bad_snapshot, unknown_type, component_exists, read_only, hidden.
    """
    return session.call("scene_add_node", given(name=name, parent=parent, index=index, layer=layer, components=components))


@server.tool()
@reports_errors
def scene_remove_node(node: NodeRef) -> dict[str, Any]:
    """Removes a node and what is below it. Answers {id, node}: the node as the request named it.

    One step of the scene edit history. Errors: no_scene, node_not_found, generated_node, invalid_params.
    """
    return session.call("scene_remove_node", {"node": node})


@server.tool()
@reports_errors
def scene_move_node(node: NodeRef, parent: OptionalNodeRef, index: int | None = None) -> dict[str, Any]:
    """Moves a node below `parent` at `index` (counted after the node left its old place; none: the last). Answers {id, node}: the node's path now.

    `parent` is required: pass null for the scene root; the member is never left out, so a forgotten parent is not a move to the top level. Into the node itself or
    below it is invalid_params. Errors: no_scene, node_not_found, generated_node, invalid_params.
    """
    params = given(node=node, index=index)
    params["parent"] = parent
    return session.call("scene_move_node", params)


@server.tool()
@reports_errors
def scene_rename_node(node: NodeRef, name: str) -> dict[str, Any]:
    """Renames a node; `name` is not empty, not all spaces, with no control character, and namesakes are allowed. Answers {id, node}: the path after the change.

    Paths that went through the old name may name another node now: list the tree again. Errors: no_scene, node_not_found, generated_node, interning, invalid_params.
    """
    return session.call("scene_rename_node", {"node": node, "name": name})


@server.tool()
@reports_errors
def scene_duplicate_node(
    node: NodeRef,
    name: str | None = None,
    count: int | None = None,
    step: dict[str, float] | None = None,
    columns: int | None = None,
    rowStep: dict[str, float] | None = None,
) -> dict[str, Any]:
    """Copies a node with its components and everything below it, right after it, and answers {id, node} of the COPY.

    The copy is called "<name> (copy)", "<name> (copy 2)" and so on, and the answer's node is its path; `name` gives every copy that name instead (the
    rules of scene_rename_node).
    count: that many copies (1 to 256), in order after the node; the answer adds copies: [{id, node}]. step {x, y, z?} is added to the place of the
    TransformComponent for each next copy. columns with step and rowStep fill a grid, the node itself in its first cell.
    One step of the scene edit history: undo removes the copies, redo brings them back with the same ids. The root cannot be copied.
    Errors: no_scene, node_not_found (also the root), generated_node, interning, invalid_params (also a step for a node with no TransformComponent).
    """
    return session.call("scene_duplicate_node", given(node=node, name=name, count=count, step=step, columns=columns, rowStep=rowStep))


@server.tool()
@reports_errors
def scene_add_component(node: NodeRef, component: str) -> dict[str, Any]:
    """Adds a component of a factory type (list_types with creatable) with its default fields; scene_set then writes them. Answers {component, id, index, node}.

    A node that holds the type already is component_exists, unless the type allows several (ScriptComponent): the new one comes after those, `index` being
    its place among them. Errors: no_scene, node_not_found, generated_node, unknown_type, component_exists, invalid_params.
    """
    return session.call("scene_add_component", {"node": node, "type": component})


@server.tool()
@reports_errors
def scene_remove_component(node: NodeRef, component: str, index: int | None = None) -> dict[str, Any]:
    """Removes a component from a node: the one `index` names among those of its type (from 0; none: the first). Answers {component, id, node}.

    Only a type that allows several (ScriptComponent) takes another index than 0 (invalid_params). Errors: no_scene, node_not_found, component_not_found,
    generated_node, invalid_params.
    """
    return session.call("scene_remove_component", given(node=node, component=component, index=index))


@server.tool()
@reports_errors
def scene_move_component(node: NodeRef, component: str, to: int, index: int | None = None) -> dict[str, Any]:
    """Moves a component to the place `to` (from 0) among those of its type on a node; the scripts of a node run in this order. Answers {component, id, index, node}.

    `index` names the one that moves (from 0; none: the first). Only a type that allows several (ScriptComponent) has a place but 0. One step of the scene
    edit history; the place it holds already is no step. Errors: no_scene, node_not_found, component_not_found, generated_node, invalid_params.
    """
    return session.call("scene_move_component", given(node=node, component=component, to=to, index=index))


@server.tool()
@reports_errors
def scene_list_insert(
    node: NodeRef, component: str, path: str, index: int | None = None, at: int | None = None, type: str | None = None
) -> dict[str, Any]:
    """Inserts a default element into a list of a component: `path` ends at the list (`elements`, `elements[0].children`, `variants`). Answers {at, component, id, node, path, size}.

    at: the position from 0 (none: the end). type: a class of the list's factory, for a list of objects of several classes (a canvas: a UI element, or a UI
    component for `components`), none for every other list. scene_set fills the new element. Errors: no_scene, node_not_found, component_not_found,
    generated_node, not_a_list, invalid_path, out_of_range, unknown_type, type_mismatch, component_exists, invalid_params.
    """
    return session.call("scene_list_insert", given(node=node, component=component, index=index, path=path, at=at, type=type))


@server.tool()
@reports_errors
def scene_list_remove(node: NodeRef, component: str, path: str, at: int, index: int | None = None) -> dict[str, Any]:
    """Removes the element at position `at` (required) of a list of a component. Answers {at, component, id, node, path, size}.

    node, component, index and path as in scene_list_insert. An undo brings the element back. Errors: no_scene, node_not_found, component_not_found,
    generated_node, not_a_list, invalid_path, out_of_range, invalid_params.
    """
    return session.call("scene_list_remove", given(node=node, component=component, index=index, path=path, at=at))


@server.tool()
@reports_errors
def scene_snapshot(node: OptionalNodeRef = None, depth: int | None = None) -> dict[str, Any]:
    """A node and what is below it as exact JSON, what a save would keep, with runtime ids: {id, node, scene, snapshot, truncated}.

    node: none is the scene root. depth: node levels below the node (0: that node alone; none: all). What it answers scene_put takes back. Errors: no_scene,
    node_not_found, snapshot_too_large (pass depth or a deeper node), invalid_params.
    """
    return session.call("scene_snapshot", given(node=node, depth=depth))


@server.tool()
@reports_errors
def scene_put(node: OptionalNodeRef, snapshot: dict[str, Any]) -> dict[str, Any]:
    """Makes a node and what is below it match a snapshot entry (read with scene_snapshot, edit, put back), all or nothing, as one history step.

    A member that a node entry leaves out stays as it is; a component or UI element entry is a whole object, so a field left out of it gets its default.
    guide("content") shows the shape. A rotation also takes degrees: a number about Z or "x,y,z".
    `node` is required: pass null for the scene root. Answers {added, changed, id, node, scene}; changed false is no step. Errors: no_scene, node_not_found,
    generated_node, interning, read_only, hidden, unknown_type, component_exists, bad_snapshot, invalid_params.
    """
    params = given(snapshot=snapshot)
    params["node"] = node
    return session.call("scene_put", params)


@server.tool()
@reports_errors
def scene_import_layout(file: str, parent: OptionalNodeRef = None, name: str | None = None) -> dict[str, Any]:
    """Makes the nodes of a layout .glb (a level laid out in Blender) in the active scene, or updates them by name when imported again.

    file: a virtual path under assets/ ending .glb, never a path of this machine. parent: a path or id (none: the scene root). name: the node below `parent` that
    holds the layout (none: the file's name). Answers {added, changed, id, kept, node, skipped: [{name, reason}], updated}: read `skipped`; `kept` are nodes no
    node of the file is, left alone. No node or component is removed. One step of the scene edit history; an unchanged file records none (changed false).
    content_validate is yours to call. Errors: no_scene, node_not_found, generated_node, interning, bad_layout, invalid_params.
    """
    return session.call("scene_import_layout", given(file=file, parent=parent, name=name))


@server.tool()
@reports_errors
def undo(steps: int | None = None, document: str | None = None) -> dict[str, Any]:
    """Takes back `steps` (default 1) steps of the scene's edit history, or of the document with that id (doc_list). Nothing to apply is applied: 0, no error.

    `dropped: true` says a step whose commands no longer fit the scene (a node it names is gone) was skipped and the rest was taken back. Refused with edit_open while an edit group is open (end it first). Errors: no_scene, edit_open, invalid_params, and for a document not_editor,
    unknown_document, unsupported_kind, not_editable.
    """
    return session.call("undo", given(steps=steps, document=document))


@server.tool()
@reports_errors
def redo(steps: int | None = None, document: str | None = None) -> dict[str, Any]:
    """The reverse of undo, with the same params, answer and errors (`dropped` as there)."""
    return session.call("redo", given(steps=steps, document=document))


@server.tool()
@reports_errors
def history(limit: int | None = None, document: str | None = None) -> dict[str, Any]:
    """The newest `limit` (default 50) steps of the scene's edit history, oldest first, with the open edit group ({group}), or of a document's history.

    A step of field edits adds `node` (its path, left out when the node is gone), `component` and `edits` ([{path, before, after, truncated?}], the first 8, values cut at 64 bytes; `editsOmitted` counts the rest); other steps have a `label` only. Reads and changes nothing. Errors: no_scene, invalid_params, and for a document not_editor, unknown_document, unsupported_kind, not_editable.
    """
    return session.call("history", given(limit=limit, document=document))


@server.tool()
@reports_errors
def edit_begin(label: str) -> dict[str, Any]:
    """Opens an edit group: the scene writes that follow are one history step named `label` (1 to 128 bytes) until edit_commit; edit_rollback takes them back.

    One group at a time. While it is open scene_save, doc_save of a scene, node file or screen, asset_delete, files_apply and the scene's undo and redo are refused with edit_open.
    Errors: edit_open, no_scene, invalid_params.
    """
    return session.call("edit_begin", {"label": label})


@server.tool()
@reports_errors
def edit_commit() -> dict[str, Any]:
    """Ends the open edit group as one history step (recorded false when nothing changed). Errors: no_edit, edit_open (another client's group), no_scene."""
    return session.call("edit_commit", {})


@server.tool()
@reports_errors
def edit_rollback(force: bool = False) -> dict[str, Any]:
    """Takes back the writes of the open edit group and drops it; a scene_snapshot after equals the one before. `force` takes over another client's group.

    Errors: no_edit, edit_open (another client's group without force), no_scene, invalid_params.
    """
    return session.call("edit_rollback", {"force": True} if force else {})


@server.tool()
@reports_errors
def scene_pick(x: float, y: float) -> dict[str, Any]:
    """The node of the topmost thing at a point of the screen: x and y are fractions 0..1 from the left and top. Answers {hit, id, node}.

    Play run mode only (not_screen_view in the editor); step first so the scene has drawn. Errors: no_scene, not_screen_view, invalid_params.
    """
    return session.call("scene_pick", {"x": x, "y": y})


@server.tool()
@reports_errors
def scene_save() -> dict[str, Any]:
    """Writes the active scene to its SceneConfig file (the overlay's when the app runs with content_overlay): {file, notes, persistent, problems, scene}.

    problems is {errors, warnings}: the counts of content_validate for the saved scene; errors do not stop the save. Writes no node file and no screen (doc_save does). Refused with edit_open while an edit group is open. Errors: no_scene, edit_open, save_failed.
    """
    return session.call("scene_save", {})


@server.tool()
@reports_errors
def content_validate(document: str | None = None, cook: bool | None = None, project: bool | None = None) -> dict[str, Any]:
    """Checks content as a whole and writes nothing: the active scene, or the open document with that id (doc_list), unsaved edits included.

    Answers {checked, document, errors, findings: [{component, document, field, id, kind, message, node, severity}], ok, truncated, warnings}; ok is
    errors == 0. cook adds what the cook finds (use it before a save). project (not with document): every loaded scene and, in the editor, every node file,
    screen and material, in one call; `document` is then "project", `checked` counts what was looked at and each finding's `document` is the scene
    ("scene:<name>") or document id it stands in (empty in a single check). It reads and writes nothing and leaves no document open that was not;
    the sprite library and the configs are not checked. Errors: no_scene, invalid_params, and for a document not_editor,
    unknown_document, not_editable, unsupported_kind.
    """
    return session.call("content_validate", given(document=document, cook=cook, project=project))


@server.tool()
@reports_errors
def sheet_read(sheet: str | None = None) -> dict[str, Any]:
    """Reads the calculation sheets (config files with the root <Sheet>). No sheet: {sheets: [{brokenLimits, errors, name, ok, rows}]}.

    sheet: {name, ok, rows} with each row's value, unit, formula and limits (ok, margin, factor), or {errors} and no values. Errors: unknown_sheet.
    """
    return session.call("sheet_read", given(sheet=sheet))


@server.tool()
@reports_errors
def sheet_export(sheet: str | None = None, template: str | None = None, text: str | None = None, out: str | None = None) -> dict[str, Any]:
    """Writes a calculation sheet as a LaTeX document (sheet), or fills a report template (template) with sheet values. Answers {text, path?}.

    Exactly one of sheet or template. A template is a Markdown (extension md) or LaTeX (tex) file under assets/reports/, with {{Sheet.name}} or
    {{Sheet.name:form}} (unit, equation, max, min, max.margin, max.factor, min.margin, min.factor); text, when given, is saved as the template first.
    out: a file under assets/reports/ that takes the result.
    Errors: unknown_sheet, report_failed (lists the problems; nothing written to out), write_failed, invalid_params.
    """
    return session.call("sheet_export", given(sheet=sheet, template=template, text=text, out=out))


@server.tool()
@reports_errors
def doc_list(kind: str | None = None, scope: str | None = None, creatable: bool | None = None) -> dict[str, Any]:
    """Lists the content documents the editor can edit: {documents: [{dirty, file, id, kind, name, open, path, scope}]} sorted by id.

    kind keeps one kind (scene, nodeFile, config, library, uiDocument, material, appDocument). scope keeps `app` (the app's content, the default here), `editor` (the
    editor's own panel configs) or `all`. creatable=true lists instead the kinds of content file, {kinds: [{create?, path, of?, reason?}]}: a kind with `create` is
    made by doc_open, the others say why not. Editor run mode only. Errors: not_editor, invalid_params.
    """
    return session.call("doc_list", {"scope": "app" if scope is None else scope, **given(kind=kind, creatable=creatable)})


@server.tool()
@reports_errors
def doc_open(path: str, create: str | None = None, of: str | None = None) -> dict[str, Any]:
    """Opens a content file by its virtual path (the `path` of a doc_list row, `config/nodes/<name>.xml`) and answers its row; `id` is the `document` of the other doc_* tools.

    Without `create` a file that does not exist is not made. `create` makes one, in the content overlay when there is one, and opens it: "screen", "material",
    "node", "bindings", "sheet" (a calculation sheet) or "config", as doc_list(creatable=true) pairs each with its path. `of` is a material's shader. It refuses a path or a config name that
    is taken, and writes nothing then. Opening an open document keeps its edits. Errors: not_editor, unknown_document, not_editable, unsupported_kind,
    invalid_params, save_failed.
    """
    return session.call("doc_open", {"path": path, **given(create=create, of=of)})


@server.tool()
@reports_errors
def doc_get(document: str, path: str, node: OptionalNodeRef = None, component: str | None = None, index: int | None = None) -> dict[str, Any]:
    """Reads one value of a document: {document, path, value}.

    The address is `path` (field names joined by dots, [i] for a list element). The scene and a node file also take `node`, `component` and `index` as scene_get
    does (the scene needs `node`); a config, the sprite library (`sprites[0].name`) and a screen take `path` alone. A listed document that is not open is
    opened by the read, a scene that is not shown is not. Errors: not_editor, unknown_document,
    not_editable, invalid_params, not_found, not_a_value, node_not_found, component_not_found, invalid_path.
    """
    return session.call("doc_get", given(document=document, path=path, node=node, component=component, index=index))


@server.tool()
@reports_errors
def doc_set(
    document: str, path: str, value: bool | int | float | str, node: OptionalNodeRef = None, component: str | None = None, index: int | None = None
) -> dict[str, Any]:
    """Writes one value of a document as one step of its history (undo with the document id takes it back) and answers {dirty, document, path, value}: what it holds now.

    The address as in doc_get. The edit stays in memory until doc_save. Errors: those of doc_get and of scene_set (type_mismatch, out_of_range, read_only,
    hidden, interning), and edit_open for a scene document while another client's edit group is open.
    """
    return session.call("doc_set", given(document=document, path=path, value=value, node=node, component=component, index=index))


@server.tool()
@reports_errors
def doc_put(
    document: str, path: str, value: Any, node: OptionalNodeRef = None, component: str | None = None, index: int | None = None
) -> dict[str, Any]:
    """Replaces what `path` names (a leaf, an object, a list, an element) by JSON, as one history step, all or nothing; answers {changed, dirty, document, path}.

    The address as in doc_get. `value` is read as scene_put reads a snapshot, so it must hold exactly the types the field has (doc_get or doc_snapshot shows them).
    changed false: the value was held already, no step. Configs, the sprite library, screens and materials (`parameters.<name>`, null takes an item out) take
    `path` alone; a node file takes `node`, `component` and a whole top-level field of the component. The scene has scene_put. Errors: those of doc_set and
    invalid_params (a value the field does not read), not_editable.
    """
    return session.call("doc_put", given(document=document, path=path, value=value, node=node, component=component, index=index))


@server.tool()
@reports_errors
def doc_list_insert(
    document: str,
    path: str,
    at: int | None = None,
    type: str | None = None,
    value: dict[str, Any] | None = None,
    node: OptionalNodeRef = None,
    component: str | None = None,
    index: int | None = None,
) -> dict[str, Any]:
    """Adds an element to a list of a document as one history step: `path` ends at the list (`sprites`, `sinks`, `elements[0].children`). Answers {at, dirty, document, path, size}.

    at: the position from 0 (none: the end). type: a class of the list's factory (a logger `sinks` row, a screen's UIElement; with a value that names none of its own, or the same), none for other lists. value: the
    new element as a file holds it, e.g. a sprite {name, texturePath, srcRect}; none: a default element, which a sprite cannot be (its name is required). A node file with `component` edits a list
    of it; without one `path` is `components` or `children` of the node. A material has no list. Errors: those of doc_put and not_a_list, out_of_range, unknown_type.
    """
    return session.call("doc_list_insert", given(document=document, path=path, at=at, type=type, value=value, node=node, component=component, index=index))


@server.tool()
@reports_errors
def doc_list_remove(
    document: str, path: str, at: int, node: OptionalNodeRef = None, component: str | None = None, index: int | None = None
) -> dict[str, Any]:
    """Removes the element at position `at` (required) of a list of a document, as one history step; undo with the document id brings it back. Answers {at, dirty, document, path, size}.

    The address as in doc_list_insert. Errors: those of doc_list_insert but unknown_type.
    """
    return session.call("doc_list_remove", given(document=document, path=path, at=at, node=node, component=component, index=index))


@server.tool()
@reports_errors
def doc_snapshot(
    document: str, path: str | None = None, node: OptionalNodeRef = None, component: str | None = None, index: int | None = None
) -> dict[str, Any]:
    """A document as JSON: {document, value}: the whole document, or what the address names (path, node, component, index as in doc_get).

    Errors: those of doc_get.
    """
    return session.call("doc_snapshot", given(document=document, path=path, node=node, component=component, index=index))


@server.tool()
@reports_errors
def doc_save(document: str) -> dict[str, Any]:
    """Writes the edits of a document to its file (the overlay's under content_overlay) and answers {document, file, notes, persistent}; with nothing unsaved it writes nothing.

    A scene, node file or screen is refused with edit_open while an edit group is open: commit or roll back first. Errors: not_editor, unknown_document, not_editable,
    save_failed, edit_open.
    """
    return session.call("doc_save", {"document": document})


@server.tool()
@reports_errors
def get_property(root: str, path: str) -> dict[str, Any]:
    """Reads a property of an object under a root (`app` is the active app) by path: {root, path, value}.

    `path` is field names joined by dots, [i] for a list element. Errors: unknown_root, no_object, invalid_path, not_found, not_a_value, invalid_params.
    """
    return session.call("get_property", {"root": root, "path": path})


@server.tool()
@reports_errors
def set_property(root: str, path: str, value: bool | int | float | str) -> dict[str, Any]:
    """Writes a property of an object under a root and answers {root, path, value}: what it holds now. For the app's state, not for content: content is edited with the scene and doc_* tools.

    Errors: as get_property and type_mismatch, out_of_range, read_only, hidden, interning (a new name is refused unless the root allows it).
    """
    return session.call("set_property", {"root": root, "path": path, "value": value})


@server.tool()
@reports_errors
def call_method(root: str, method: str, arguments: dict[str, Any] | None = None) -> dict[str, Any]:
    """Calls a reflected method of the object under a root: {root, method, result?}. arguments is an object by parameter name (none: no arguments); a node is its scene_tree id, a component {node, component}.

    Errors: unknown_root, no_object, unknown_function, not_callable, const_object, bad_arguments, interning, invalid_params.
    """
    return session.call("call_method", given(root=root, method=method, arguments=arguments))


@server.tool()
@reports_errors
def list_types(
    base: str | None = None,
    recursive: bool | None = None,
    creatable: bool | None = None,
    query: str | None = None,
    limit: int | None = None,
    fields: list[str] | None = None,
) -> dict[str, Any]:
    """Lists the reflected types in tiers: the type names a scene_add_component `component`, a scene_list_insert `type` or a snapshot `type` takes.

    With no base and no query: {groups: [{base, count}], hint, total}, the factory bases and how many types each holds. With base or query: {total,
    truncated?, types: [{name}], hint?}, sorted by name (with query: name matches, then field, then help matches, each by name). base: only the types derived from that one (recursive, default true, false for the direct
    ones). creatable: only those a factory can make. query: a word in a type name, in the name of one of its own fields or in a field's help; a row then
    says match (name, field or help) and field. limit: rows, 1 to 200, default 50. fields: extra row members, any of parent, purpose, icon, abstract,
    creatable, fields, methods. Errors: unknown_type, invalid_params (an unknown argument too).
    """
    return session.call("list_types", given(base=base, recursive=recursive, creatable=creatable, query=query, limit=limit, fields=fields))


@server.tool()
@reports_errors
def describe_type(name: str, fields: list[str] | None = None) -> dict[str, Any]:
    """Describes one reflected type: {name, parent?, bases, purpose, icon, abstract, creatable, factoryBase?, derivedCount, allFields}.

    An allFields entry is {name, type, owner, attributes}: range, read only, hidden. fields adds members: methods, allEvents, derived (the direct derived
    types), help (the help text of the fields that have one) and example (of a component, UI element or UI component class: a new object with its default
    values as scene_put and scene_add_node take it). Errors: unknown_type, invalid_params (an unknown argument too).
    """
    return session.call("describe_type", given(name=name, fields=fields))


@server.tool()
@reports_errors
def schema() -> dict[str, Any]:
    """The whole reflection as data: every type, event and root. Big; list_types and describe_type answer one part."""
    return session.call("schema", {})


@server.tool()
@reports_errors
def script_list() -> dict[str, Any]:
    """The Luau script files under assets/: {scripts: [virtual path]}, sorted."""
    return session.call("script_list", {})


@server.tool()
@reports_errors
def script_read(path: str) -> dict[str, Any]:
    """The text of a script file: {path, text}.

    path: its virtual path, assets/...luau, as script_list gives it; nothing else is read. Errors: invalid_params (not such a path), unknown_script (no such file).
    """
    return session.call("script_read", {"path": path})


@server.tool()
@reports_errors
def script_guide(type: str = "") -> str:
    """The guide of the Luau script API of this app; read it before you write a script.

    With no type: the index of the roots, global events and components this app has, with their fields, and the paths to the elements of a UI
    canvas. How a script runs, with a worked example, is guide("scripts").
    type: one type of that list (or one its annotations name), for the types of its fields and its methods, its ancestors' too.
    """
    return bagi_scripts.script_guide(session.call, type)


@server.tool()
@reports_errors
def script_write(path: str, text: str, old: str | None = None) -> dict[str, Any]:
    """Writes a Luau script file, new or over the old one, and answers {path, file, created, swapped, error?}. Read guide("scripts") and script_guide first.

    path: assets/...luau (folders are made). text: the whole file, at most 64 KiB; script_read first when the file exists. old: change one piece instead:
    text replaces the single place of the existing file that holds old, and the rest stays. The file is on disk at once:
    it is no edit of the scene, so no undo takes it back. created: there was no such file. swapped: a running or loaded script took
    the new code. error: why the text does not compile or cannot replace the running code ("path:line: message"); the file is written all the same, so
    fix it and write again. A script runs only when a ScriptComponent's field `script` names it (scene_add_component, scene_set) and the scene plays.
    Errors: invalid_params (the path, the size, or an old that is not in the file exactly once; nothing is written), write_failed.
    """
    return session.call("script_write", given(path=path, text=text, old=old))


@server.tool()
@reports_errors
def script_reload(path: str | None = None) -> dict[str, Any]:
    """Reads the changed script files again and replaces the running code: {scripts: [{path, swapped, error?}]}.

    Listed: the scripts a ScriptComponent has started or failed to start, and a file that a ScriptComponent names but that has not run yet (the scene is
    not played): its row has swapped false and, when the file does not read or compile, the error. script_write has reloaded what it wrote. path: that one script only.
    swapped: the call replaced the code. Errors: invalid_params, unknown_script (no ScriptComponent of a loaded scene names that path).
    """
    return session.call("script_reload", given(path=path))


@server.tool()
@reports_errors
def script_log(mark: int | None = None) -> dict[str, Any]:
    """What scripts printed and their errors (with file and line): {lines: [{sequence, level, message}], next, dropped, truncated?}.

    The lines of print, which the program's log of warnings and errors leaves out, are here. mark: the `next` of an earlier answer, for the lines since then; without it the newest
    200 at most, with truncated: true when older ones were left out. dropped: how many lines since the mark are no longer kept. Errors: invalid_params.
    """
    return session.call("script_log", given(mark=mark))


@server.tool()
@reports_errors
def script_profile(enable: bool | None = None, reset: bool | None = None, limit: int | None = None) -> dict[str, Any]:
    """Where the time of scripts goes, to find what is hot: {enabled, functions: [{path, name, line, selfMs, samples}], hooks: [{path, hook, calls,
    totalMs, maxMs}]}, both hottest first.

    Profiling is off at start: call with enable=True, let the app play (step), then call again. A function's time is its own, without what it called;
    a hook's (start, update, fixedUpdate, stop, save, restore, or an event's type name for its handlers) holds everything its call did. The times are
    inflated by the profiling, so compare them with each other. reset: drops the record after answering. limit: the rows of each list. Errors: invalid_params.
    """
    return session.call("script_profile", given(enable=enable, reset=reset, limit=limit))


@server.tool()
@reports_errors
def script_state(
    node: NodeRef, member: str | None = None, value: Any = None, remove: bool | None = None, index: int | None = None, script: str | None = None
) -> dict[str, Any]:
    """Reads or sets what the running script of a node keeps in `self`, while the app plays: how to check a mechanic and to set up a rare case.

    node: a path or id of a node with a ScriptComponent. A node with several takes `index` (from 0, their order on the node) or `script` (the file, the first
    of two), not both; with neither it is invalid_params, the message listing the files in order.
    No `member`: {id, node, script, error?, state, truncated?}, state being the values of `self` and the class defaults it has not written, functions left
    out; a node is {"node": path}, a component {"object": type}, a vector {x, y, z}, a list an array; depth, entries and text are bounded. member: a path as
    bagi.get takes it ("score", "dir.x", "turns[1]", counted from 1) reads {..., member, value}. With value it is written into `self` of this instance only
    and the next frame runs with it; {x, y, z} over a vector stays a vector; a member that holds a node, component or function is refused; `created` says
    that nothing was there before. remove=True takes the member out (a null value is
    not sent). A `local` of the script is out of reach. Errors: no_active_app while the scenes are edited, node_not_found, component_not_found,
    script_not_started (step a frame first), invalid_path, too_long, not_found, not_a_value, read_only, type_mismatch, out_of_range, invalid_params.
    """
    return session.call("script_state", given(node=node, member=member, value=value, remove=remove, index=index, script=script))


@server.tool()
@reports_errors
def click_at(
    x: float, y: float, space: str = "output", button: str = "left", which: int | None = None
) -> dict[str, Any]:
    """Moves the pointer to a point, presses the button and releases it, like a user, with no element name: the way to click a scene object (a tile, a board cell)
    that `ui_click` cannot name. Answers {x, y, outputX, outputY, consumed}.

    x, y: the point. space "output" (default): the pixels of a `screenshot`; "scene": scene units of the active scene (mapped by the fit of its last drawn frame,
    so `step` first; no_scene when there is none). button: "left" (default), "right" or "middle". which: the pointer id (default 0, the mouse); another id is
    another pointer, for an app that tells fingers apart.
    `consumed` says whether a scene target (ClickableComponent, an app's pointer target) or a canvas took the press, which a click on empty space does
    not; the app's own raw mouse handlers see an unconsumed click. A number that is not finite or is beyond 1e6, an unknown space or button, or a bad
    `which` is invalid_params and nothing is pressed; while the scenes are edited it is no_active_app. The action runs at once but the picture follows only after a step.
    """
    params: dict[str, Any] = {"x": x, "y": y}
    if space != "output":
        params["space"] = space
    if button != "left":
        params["button"] = button
    if which is not None:
        params["which"] = which
    return session.call("click_at", params)


@server.tool()
@reports_errors
def key_down(key: str) -> dict[str, Any]:
    """Holds a key as the keyboard does: its bindings of InputActions act and the app hears the key. Answers, in the shape of input_state, what the key is bound
    to and what is held now.

    key: an SDL scancode name, the one InputActions.xml takes ("Space", "Left", "A"): a place on the keyboard whatever its layout. No text is typed (that is
    ui_type) and ImGui is not involved (imgui_key). The key stays down, through a pause too, until key_up or a stop. A name that is no key is invalid_params;
    while the scenes are edited it is no_active_app.
    """
    return session.call("key_down", {"key": key})


@server.tool()
@reports_errors
def key_up(key: str) -> dict[str, Any]:
    """Releases a key that key_down holds and answers as key_down does. key: the name given to key_down."""
    return session.call("key_up", {"key": key})


@server.tool()
@reports_errors
def input_action(name: str, state: str | None = None, value: float | None = None) -> dict[str, Any]:
    """Presses, holds or releases an action, or sets an axis, by its name, with no key. Answers, in the shape of input_state, that name and what is held now.

    name: an action or axis of InputActions.xml (input_state lists them), or an action a button sends, which can only be pressed. state, for an action: "press"
    (default: its ActionEvent once, nothing held), "down" or "up". value, for an axis: -1 to 1, held until another; 0 releases. An unknown name, or a member
    the name does not take, is invalid_params; a press while the scenes are edited is no_active_app.
    """
    return session.call("input_action", given(name=name, state=state, value=value))


@server.tool()
@reports_errors
def input_play(steps: list[dict[str, Any]], dt: float | None = None) -> dict[str, Any]:
    """Plays keys, actions and frames in one call, in order: the way to play a game through without a call per press and step.

    steps: 1 to 256 objects. Each holds one key ({"key": "Space"}, as key_down) or one action or axis ({"name": "Jump"}, {"name": "MoveX", "value": -1}, as
    input_action) or nothing, for hold frames (default 1), releases it, runs wait frames (default 1, 0 allowed), and does that times times (default 1); at most
    1800 frames in all, (hold + wait) * times summed. dt as in step. Every step is checked before anything is pressed. Answers after the last frame {done,
    played, frames, paused, the clock}; a script error or the end of the Play stops it with done false, stoppedAt (the index of the step) and scriptErrors.
    scriptWarnings come in the answer too and stop nothing. Nothing it pressed stays held.
    It clicks nothing: use ui_click or click_at between calls. To hold a key across it, call key_down before and key_up after; a step that plays that key
    releases it. Errors: invalid_params, and no_active_app while the scenes are edited.
    """
    return session.call("input_play", given(steps=steps, dt=dt))


@server.tool()
@reports_errors
def mouse_move(dx: float | None = None, dy: float | None = None, capture: bool | None = None) -> dict[str, Any]:
    """Moves the mouse for the mouse axes of InputActions.xml (mouse look) and captures or releases the cursor. Answers in the shape of input_state.

    dx, dy: window units, +x right and +y down; the movement of the next game frame, added to what else waits for it, so step before reading what it turned.
    capture: true asks to hide and lock the cursor, false gives it back. cursorCaptured of the answer says whether it is in effect: on the manual clock (the
    default of launch_app) or in a pause it stays false while cursorRequested is true, and dx and dy reach the axes all the same. In the editor a left click
    on the Viewport image in Play grants it, by a person or by imgui_click where this server has that tool. One of the three has to be given; a movement or
    capture true while the scenes are edited is no_active_app.
    """
    return session.call("mouse_move", given(dx=dx, dy=dy, capture=capture))


@server.tool()
@reports_errors
def input_state() -> dict[str, Any]:
    """The mapped actions and axes and what is held now: {actions: [{down, name}], axes: [{name, value}], cursorRequested, cursorCaptured}."""
    return session.call("input_state")


@server.tool()
@reports_errors
def scene_click(node: NodeRef, button: str = "left", which: int | None = None) -> dict[str, Any]:
    """Clicks a 3D node of the active scene by name, like a user, at a point of the screen where it shows. Answers {consumed, id, node, outputX, outputY, takenBy}.
    A 2D object or a point of the screen is `click_at`; a canvas element is `ui_click`.

    node: a node path or id as in scene_get. The click may land on a mesh or model of the node or below it, not on one of a node below with a 3D target of its own.
    button and which as in click_at. takenBy: "node" (the 3D pointer target of what is there took the press), "other" (a canvas, a 2D target or another
    handler above it) or "none" (nobody: the app got the raw mouse events). Errors: invalid_params, no_scene, node_not_found, not_clickable (the message says
    why: no mesh or model, hidden, no camera, never drawn so `step` first, off screen, covered by which node); nothing is pressed then.
    """
    params: dict[str, Any] = {"node": node}
    if button != "left":
        params["button"] = button
    if which is not None:
        params["which"] = which
    return session.call("scene_click", params)


@server.tool()
@reports_errors
def imgui_find(
    label: str | None = None,
    label_contains: str | None = None,
    id: str | None = None,
    window: str | None = None,
    kind: str | None = None,
    visible_only: bool = False,
    limit: int | None = None,
) -> dict[str, Any]:
    """Finds the windows and items of the editor's ImGui by label or id: {frame, display, wantCaptureMouse, wantCaptureKeyboard, wantTextInput, hoveredWindow?,
    focusedWindow?, matches: [{kind, id, label, window?, x, y, width, height, visible, hovered}], truncated?}. The rects are output pixels, the pixels of `screenshot`.

    Needs the editor: launch_app(editor=True), else the error no_imgui. With no filter only the windows are listed. label: the whole label or its part before `##`;
    label_contains: a part of it; id: ImGui's hex id (0x1A2B3C4D); window: only what belongs to that window; kind: "window" or "item"; visible_only: leave out what is
    clipped or scrolled out. An item exists only in a frame that drew it: a menu item is there only while its menu is open (click the menu, then find the item).
    """
    return session.imgui_find(label, label_contains=label_contains, id=id, window=window, kind=kind, visible_only=visible_only, limit=limit)


@server.tool()
@reports_errors
def imgui_click(
    label: str | None = None,
    x: float | None = None,
    y: float | None = None,
    window: str | None = None,
    button: str = "left",
    count: int = 1,
    mods: list[str] | None = None,
) -> dict[str, Any]:
    """Clicks an item of the editor's ImGui like a user: the centre of the one visible item called `label` (in `window`, to tell same names apart), or the output
    pixel x, y. count 2 is a double click, button "left", "right" or "middle", mods "ctrl" (Cmd on macOS), "shift", "alt", "super".

    Needs the editor (launch_app(editor=True), else no_imgui). Answers {events, frames, wantCaptureMouse, wantCaptureKeyboard, wantTextInput}: a click ImGui did
    not want (wantCaptureMouse false) went on to the app. No visible match or several is an error that lists them. A menu item exists only while its menu is open:
    click the menu, then the item. The call runs its own frames, no step is needed. A recording keeps it, and it replays in the editor only.
    """
    return session.imgui_click(label, x=x, y=y, window=window, button=button, count=count, mods=mods or ())


@server.tool()
@reports_errors
def imgui_type(text: str) -> dict[str, Any]:
    """Types text into the focused text field of the editor's ImGui (click the field first; wantTextInput in the answer says whether a field had the focus).

    Needs the editor (launch_app(editor=True), else no_imgui). A recording keeps it, and it replays in the editor only.
    """
    return session.imgui_type(text)


@server.tool()
@reports_errors
def imgui_key(key: str, mods: list[str] | None = None) -> dict[str, Any]:
    """Presses and releases a key in the editor's ImGui: key is ImGui's name (Enter, Escape, A, F6, LeftArrow, Backspace...), mods "ctrl" (Cmd on macOS), "shift",
    "alt", "super": imgui_key("P", ["ctrl", "shift"]) is the chord Ctrl+Shift+P. An unknown key is invalid_params.

    Needs the editor (launch_app(editor=True), else no_imgui). A recording keeps it, and it replays in the editor only.
    """
    return session.imgui_key(key, mods or ())


@server.tool()
@reports_errors
def frame_stats(frames: int = 1) -> dict[str, Any]:
    """What the last frames cost, oldest first: {frames: [...], allocTracking, arenas, gpuTime, pools}.

    frames: how many (1 to 240). Each has frame, frameMs (end to end), cpuMs, stagesMs (Update, SceneUpdate, Render, SceneDraw, Present, Wait,
    Submit; the scene stages are inside the other two, Wait is the display wait the Vulkan backend times, inside cpuMs, Submit is the batch
    submissions, inside whichever stage flushed), gpuMs (the GPU time of the newest finished frame, some frames old; 0: a frame the driver gave no
    value for yet; null with gpuTime.measured false, for a renderer that cannot time the GPU, whose gpuTime.note says what to compare instead), drawCalls, triangles, textureSwitches (the engine's draws; ImGui's are the counters
    "ImGui draw calls" / "ImGui triangles"), culledInstances, culledShadowInstances (3D mesh instances culling left out of the picture and of the
    shadow map), groupedInstances (those of instance sets drawn into the picture; a set's culled groups count in the two above too), localLights,
    droppedLights, lightLimitedInstances (3D point and spot lights the picture got, those in view over its cap, and the instances more lights reach
    than one takes), batchBreaks (batch submissions by reason), geometryUploadBytes, textureUploadBytes, allocCount, allocBytes (without the graphics
    driver's, which are driverAllocCount and driverAllocBytes), liveBytes (0 unless the app was built with ENGINE_PROFILER_ALLOC,
    allocTracking says), arenaUsedBytes, arenaPeakBytes, arenaOverflows (the memory arenas, summed), poolLiveBlocks, poolPageBytes (the block
    pools, summed; a pool shared by threads lags by a few calls) and counters (named values set during the frame). arenas and pools list each arena (name, capacity, used, peak, overflows, chunks) and each block
    pool (name, blockSize, live, peak, pages, allocations). Times are only meaningful in an optimized build (macos-profile).
    """
    return session.call("frame_stats", {"frames": frames})


@server.tool()
@reports_errors
def profiler_dump(path: str = "trace.json") -> dict[str, Any]:
    """Writes the Chrome trace recorded so far to path (relative to the app's working folder, no ".."), for ui.perfetto.dev.

    Needs an app built with ENGINE_PROFILER (preset macos-profile) and started with --trace=<file> or --profiler=chrome
    (launch_app does not pass them); otherwise the error not_recording.
    """
    return session.call("profiler_dump", {"path": path})


@server.tool()
@reports_errors
def zone_allocs(top: int = 20, reset: bool = False) -> dict[str, Any]:
    """The heap allocations per profiler zone, the most bytes first, and the totals of the process: {enabled, zones, names, namesDropped, sizes, totals}.

    A zone counts its own allocations and those of the zones inside it. names: [{zone, name, allocs, bytes}], the allocations of each
    innermost zone by EASTL's allocation name ("EASTL vector", or the literal given to set_name; "pugixml", "ImGui", "SDL", "stb" or
    "dr_libs" for a block of that library; "" for a plain operator new; zone "(no zone)" outside every zone), so it says which container
    allocates. enabled is false (and everything zero, names empty) unless the
    app was built with ENGINE_PROFILER_ALLOC. sizes: [{zone, allocs, buckets: [{upTo, allocs}]}], the size histogram of each innermost zone in
    power-of-two buckets (only the non-empty ones; upTo is the largest size of the bucket in bytes, 0 for the open last bucket), which says
    whether a zone allocates many small blocks or a few large ones. namesDropped: the allocations since the last reset that a full zone, name or
    pair table could not take; above 0 means names (and, when the zone table is full, sizes) is cut. top: how many zones, names and size
    histograms (1 to 1000). reset: zero the zone, name and size statistics and the tree of memory_stats after answering, to measure the
    next frames.
    """
    return session.call("zone_allocs", {"top": top, "reset": reset})


@server.tool()
@reports_errors
def memory_stats(sort: str = "bytes", frames: int = 60, reset: bool = False) -> dict[str, Any]:
    """Where the app's memory is: {allocTracking, arenas, frameArenaUsed, framesSinceReset, pools, totals, tree, treeDropped}.

    arenas: [{name, capacity, used, peak, overflows, chunks}], the arena allocators alive (capacity, used and peak in bytes; overflows are
    requests that needed a new chunk). pools: [{name, blockSize, live, peak, pages, allocations}], the block pools (live and peak in blocks,
    allocations a running total). frameArenaUsed: the bytes used of the main thread's frame arena at the end of each of the last frames,
    oldest first. totals: the heap since the start, {count, bytes, frees, liveBytes, peakLiveBytes, largest, noAllocViolations}. tree: the
    allocations since the last reset as a call tree of profiler zones, [{name, file, line, depth, calls, allocs, bytes, selfAllocs,
    selfBytes}] in preorder (a row's children follow it, one depth deeper); allocs and bytes include the rows below, selfAllocs and
    selfBytes only what was made while that zone was the innermost one; the row "(no zone)" with an empty file is what was allocated outside
    every zone. framesSinceReset: the frames since the last reset (since the start before one), to get rates per frame. treeDropped: zone
    entries the tree had no room for (their allocations count in the parent). allocTracking false (a build without ENGINE_PROFILER_ALLOC):
    totals are zero and the tree is empty, while arenas, pools and frameArenaUsed are real in every build. sort: sibling rows of the tree by
    "bytes" or "count", the most first. frames: how many frames of frameArenaUsed (1 to 240). reset: zero the zone statistics (this tree and
    those of zone_allocs) after answering.
    """
    return session.call("memory_stats", {"sort": sort, "frames": frames, "reset": reset})


@server.tool()
@reports_errors
def pool_strings(frames: int = 60, limit: int = 20, query: str | None = None, source: str | None = None, record: bool | None = None, reset: bool = False) -> dict[str, Any]:
    """The pool of interned strings (PoolString, which never frees): {checks, growth, recording, search, summary}.

    summary: counts and bytes by source, the blocks and the table. growth: the strings and bytes added in each of the last frames (1 to
    240); runtime additions in a steady frame are a leak. search: the strings that hold query (ASCII case ignored; every string without
    it) and come from source ("static", "runtime" or "adopted"): matched counts them all, rows lists the first limit (0 to 1000) by
    text. checks: pairs of hash collisions and of texts held twice. recording: the new runtime strings by profiler zone, filled while
    recording is on; record switches it before the answer (a build with the editor only, else not_available), reset drops the records
    after the answer. Zones are named only in a build with ENGINE_PROFILER_ALLOC.
    """
    optional = {"query": query, "source": source, "record": record}
    given = {name: value for name, value in optional.items() if value is not None}
    return session.call("pool_strings", {"frames": frames, "limit": limit, "reset": reset, **given})


@server.tool()
@reports_errors
def app_log(lines: int = 40) -> str:
    """The last lines of the output of the app that launch_app started: use it when the app fails or an action is refused for no visible reason."""
    return session.app_log(lines)


@server.tool()
@reports_errors
def record_start(path: str, expect: str = "minimal") -> dict[str, Any]:
    """Starts recording the calls of this session into a scenario file (JSON lines), written by record_stop or quit.

    Call it right after launch_app: the file replays from a fresh start of the app, so calls made before it are not in it (the answer says
    when there were any). path: where to write it (the folder must exist). expect: "minimal" writes the error code of a refused call and the
    step of the state version, which is what the app's API promises; "full" adds every answer (a screenshot as its size), which breaks on any
    change of the app's data. python3 tools/control/bagi_play.py <exe> <file> plays the file back as a test.
    """
    return session.start_recording(path, expect)


@server.tool()
@reports_errors
def record_stop() -> dict[str, Any]:
    """Ends the recording and writes the scenario file: answers its path and the number of calls in it."""
    return session.stop_recording()


@server.tool()
@reports_errors
def state_dump(path: str) -> dict[str, Any]:
    """Saves the moment of the running app to a file, so that state_load returns to it: {app, path, unsaved: [{what, why}]}.

    The file holds the scenes with the nodes made while playing, the clock, the UI variables and the windows; `unsaved` says what it does not
    hold, which does not come back. path: a file on the app's machine ending in .state.xml; an existing one is replaced.
    """
    return session.call("state_dump", {"path": path})


@server.tool()
@reports_errors
def state_load(path: str) -> dict[str, Any]:
    """Loads a file of state_dump over the running app, which goes on from that moment: {app, unsaved: [{what, why}]}.

    Only the build and the app that wrote it read it. A refused file leaves the app as it was. path: as given to state_dump.
    """
    return session.call("state_load", {"path": path})


@server.tool(name="quit")
@reports_errors
def quit_app() -> dict[str, Any]:
    """Quits the app and waits for it to exit. Answers the exit code of an app that launch_app started."""
    return session.quit()


def _call_app(method: str, params: dict[str, Any]) -> Any:
    return session.call(method, params)


for _tool in (*bagi_mcp_scenarios.make_scenario_tools(_call_app).values(), bagi_mcp_scenarios.make_job_status(_call_app)):
    server.tool()(reports_errors(_tool))


def main() -> None:
    atexit.register(session.close)  # a launched app must not outlive the server
    server.run()


if __name__ == "__main__":
    main()
