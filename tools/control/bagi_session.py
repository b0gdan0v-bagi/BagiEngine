"""The app session behind the MCP tools: starts or reaches one app and turns its control API into plain Python calls.

No MCP code in here (bagi_mcp.py maps these methods onto tools), so it runs and is tested without the `mcp` package.
Standard library only.

    session = AppSession()
    session.launch(preset="macos-debug", app="BagiStress")  # or launch("<path of a built app>")
    session.call("perform_action", {"type": "set_count", "count": 1000})  # the app's own action
    png, size = session.screenshot()
    session.quit()

An error that the app answers is raised as ControlError (its text is "code: message"); everything the session itself
refuses (no app, a lost connection, a missing executable) is a SessionError.

A session can record its calls as a scenario file (scenario.py; `launch(record=path)`, or `start_recording` / `stop_recording`):
the hook is AppSession.call, so the file holds what was called and how the app answered.
"""

import base64
import collections
import contextlib
import copy
import math
import os
import re
import sys
import tempfile
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Callable, Iterator, Sequence

import scenario
from bagi_control_client import DEFAULT_HOST, DEFAULT_PORT, BagiControlClient, ConnectionClosed, ControlError
from bagi_project import PROJECT_MANIFEST
from app_process import DEFAULT_SHUTDOWN_TIMEOUT, DEFAULT_STARTUP_TIMEOUT, AppLaunchError, AppProcess, build_app_command, free_port, launch_app, preset_executable

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "shots"))

import png_ops  # noqa: E402

CALL_TIMEOUT_SECONDS = 60.0
STEP_SECONDS_PER_FRAME = 0.05  # a generous bound for a frame: a step of N frames may take N times this before the call gives up
LOG_LINES = 40
# Every action of an app pushes a state_changed, and nobody may read them: the newest ones are kept, the oldest are dropped
EVENT_BUFFER_SIZE = 256
EVENT_POLL_SECONDS = 0.05  # the least a take_event waits for a push that is on its way, also with a timeout of 0
QUIT_METHOD = "quit"
STEP_METHOD = "step"
BATCH_METHOD = "batch"
RUN_UNTIL_METHOD = "run_until"
INPUT_PLAY_METHOD = "input_play"
WALK_TO_METHOD = "walk_to"
WALK_TO_DEFAULT_SECONDS = 30  # the app's default for the `timeout` of walk_to, which is game seconds
WALK_TO_MAX_SECONDS = 60
WALK_FRAMES_PER_SECOND = 60  # walk_to runs frames of 1/60
DEFAULT_RUN_UNTIL_FRAMES = 600  # the app's default for maxFrames, which the timeout of a run_until counts when none is given
LOG_LEVEL_WARNING = "warning"
SET_WINDOW_METHOD = "set_window"
IMGUI_INPUT_METHOD = "imgui_input"
IMGUI_FIND_METHOD = "imgui_find"
IMGUI_WAIT_FRAMES = 600  # kMaxImGuiWaitFrames: the frames the app's own wait may run before it answers imgui_timeout
WINDOW_FLAG = "--window="
DENSITY_FLAG = "--density="
EDITOR_FLAG = "--editor"
EDITOR_DIR_VARIABLE = "BAGI_EDITOR_DIR"  # the folder of the editor's per-user files (preferences, layouts, sign-ins)
EDITOR_DIR_PREFIX = "bagi-editor-dir-"
# A launched app is a test run from start to end, the Play run mode too: what the person saved by playing stays as it was
TEST_VALUES_FLAG = "--test-values"
PROJECT_FLAG = "--project="
CONTENT_OVERLAY_FLAG = "--content-overlay="
EDITOR_STATE_METHOD = "editor_state"
NOT_EDITOR_CODE = "not_editor"
NO_APP_CODES = ("unknown_method", "no_active_app")  # a list_apps refused with these says there is no app to name, not that the call went wrong
WINDOW_SIZE_PATTERN = re.compile(r"\d+x\d+")  # "WxH", the form of the engine's --window flag
SAFE_AREA_SIDES = ("top", "right", "bottom", "left")


@dataclass
class _Recording:
    path: Path
    mode: str
    header: scenario.Header
    versions: scenario.VersionTracker
    steps: list[scenario.Step]


@contextlib.contextmanager
def editor_directory(folder: str | Path | None = None) -> Iterator[Path]:
    """`BAGI_EDITOR_DIR` is `folder` while the block runs and what it was before afterwards: an app started inside inherits it.

    A given `folder` is made when missing and kept; with none it is a temporary one, removed at the end of the block.
    """
    temporary = tempfile.TemporaryDirectory(prefix=EDITOR_DIR_PREFIX, ignore_cleanup_errors=True) if folder is None else contextlib.nullcontext(folder)
    with temporary as name:
        path = Path(name)
        path.mkdir(parents=True, exist_ok=True)
        previous = os.environ.get(EDITOR_DIR_VARIABLE)
        os.environ[EDITOR_DIR_VARIABLE] = str(path)
        try:
            yield path
        finally:
            if previous is None:
                os.environ.pop(EDITOR_DIR_VARIABLE, None)
            else:
                os.environ[EDITOR_DIR_VARIABLE] = previous


def selected_app(apps: Any) -> str | None:
    """The app a `list_apps` answer is on: the active one, else the only one it lists. An editor whose scenes are edited runs no app, so the answer has no
    `active` there; with several apps the answer does not say which one is selected."""
    if not isinstance(apps, dict):
        return None
    if apps.get("active"):
        return apps["active"]
    listed = apps.get("apps")
    return listed[0].get("name") if isinstance(listed, list) and len(listed) == 1 and isinstance(listed[0], dict) else None


def pointer_equals(pointer: str, equals: Any) -> dict[str, Any]:
    """A `run_until` condition: the JSON pointer into what get_state answers (`{app, version, state}`, e.g. "/state/score") equals `equals`."""
    return {"pointer": pointer, "equals": equals}


def version_moved() -> dict[str, Any]:
    """A `run_until` condition: the state version of the active app differs from the one when the call began."""
    return {"versionMoved": True}


def event_occurs(name: str, equal: dict[str, Any] | None = None) -> dict[str, Any]:
    """A `run_until` condition: a push called `name` whose data has the members of `equal` arrives after the call began."""
    event: dict[str, Any] = {"name": name}
    if equal:
        event["equal"] = equal
    return {"event": event}


class SessionError(Exception):
    """The session cannot do what was asked; the message says what to do instead."""


class AppSession:
    """At most one app at a time, either started by launch() or reached by connect().

    `client_name` is what the app's activity journal calls the connections of this session; none by default. It is no call of the session, so a recording never holds it.
    `client_factory` makes the client of `connect`, with the keywords of BagiControlClient: another transport to an app that runs already.
    """

    def __init__(self, client_name: str | None = None, client_factory: Callable[..., BagiControlClient] = BagiControlClient) -> None:
        self._client_name = client_name
        self._client_factory = client_factory
        self._client: BagiControlClient | None = None
        self._app: AppProcess | None = None
        self._finished: AppProcess | None = None  # the app this session stopped last: its log is still there to read
        self._editor_dir: tempfile.TemporaryDirectory | None = None  # of the running app, when the session made one
        self._flags: list[str] | None = None  # the start flags of a launched app; None for one only connected to
        self._calls_made = 0  # calls since the launch or connect, to tell a recording that started late
        self._events: collections.deque[dict[str, Any]] = collections.deque(maxlen=EVENT_BUFFER_SIZE)
        self._recording: _Recording | None = None

    @property
    def is_connected(self) -> bool:
        return self._client is not None

    @property
    def is_recording(self) -> bool:
        return self._recording is not None

    @property
    def finished_app(self) -> AppProcess | None:
        """The app this session stopped last, None before that: its `exit_code` and the log at `log_path`, which lasts as long as the object."""
        return self._finished

    def launch(
        self,
        exe: str | None = None,
        headless: bool = True,
        manual_clock: bool = True,
        startup_timeout: float = DEFAULT_STARTUP_TIMEOUT,
        preset: str | None = None,
        app: str | None = None,
        extra: Sequence[str] = (),
        record: str | None = None,
        record_expect: str = scenario.RECORD_MINIMAL,
        window: str | None = None,
        density: float | None = None,
        editor: bool = False,
        content_overlay: str | None = None,
        project: str | None = None,
    ) -> dict[str, Any]:
        """Starts an app with the control API on a free port and connects to it. An app that this session started earlier is stopped. A port
        that another process took before the app bound it is replaced once (`launch_app`).

        The app is given either as `exe` (a path) or as `preset` + `app` (build/<preset>/bin/<app>, see preset_executable); exactly one of the two.
        `window` ("WxH" in window units) and `density` are the start size and pixel density of a headless window (`--window=`, `--density=`), which
        set_window changes later. `editor` starts the app in the Editor run mode (`--editor`; a build without the editor runs Play: `status.runMode` says which).
        An editor starts with its scenes edited (`status.playState` `Edit`): no app is active until `call("play")`, and the answer's `app` names the one it is on.
        `content_overlay` is a folder (made when missing) that every write through the config save, the node-file save and the mounted paths goes into instead of the content files, in either run mode (`--content-overlay=`; the Generate panel's presets and sets are not redirected); it has to lie outside every git work tree, so that a QA session never leaves a change
        in a repository, and it is not part of a recording's header (a path of this machine). `project` is a project folder for the app to run
        (`--project=`), not part of the header for the same reason. `extra` are more start flags for the app. `record` is the path of a scenario file to record the session to (start_recording).
        The app keeps to the test values of `bagi.store` (`--test-values`) in either run mode: the person's are neither read nor changed.

        An editor in a real window (`editor` without `headless`) would keep its files in the person's editor folder, so unless `BAGI_EDITOR_DIR` is
        set already, it gets a folder of the session's own, removed when the app stops. A build without the editor keeps its layout in
        `config/imgui.ini` under the root, which the variable does not move: that file is still read and written.
        """
        by_path = bool(exe)
        by_preset = bool(preset) or bool(app)
        if by_path == by_preset or (by_preset and not (preset and app)):
            raise SessionError("name the app either by `exe` (the path of the built executable) or by `preset` and `app` together (build/<preset>/bin/<app>), not both and not neither")
        window_flags = self._window_flags(window, density, headless) + [EDITOR_FLAG] * editor
        overlay_flags = [] if content_overlay is None else [CONTENT_OVERLAY_FLAG + str(self._check_overlay_target(Path(content_overlay)))]
        project_flags = [] if project is None else [PROJECT_FLAG + str(self._check_project(Path(project)))]
        self.close()
        if record is not None:
            self._check_record_target(Path(record), record_expect)
        exe_path = Path(exe).expanduser().resolve() if exe else preset_executable(preset, app).resolve()
        if not exe_path.is_file():
            hint = f"; build the preset '{preset}' first" if preset else ""
            raise SessionError(f"there is no app executable at {exe_path}{hint}")

        editor_dir: tempfile.TemporaryDirectory | None = None
        env: dict[str, str] | None = None
        if (editor or EDITOR_FLAG in extra) and not headless and not os.environ.get(EDITOR_DIR_VARIABLE):
            editor_dir = tempfile.TemporaryDirectory(prefix=EDITOR_DIR_PREFIX, ignore_cleanup_errors=True)
            env = {**os.environ, EDITOR_DIR_VARIABLE: editor_dir.name}
        ports: list[int] = []

        def command() -> list[str]:
            ports.append(free_port())
            return build_app_command(exe_path, ports[-1], headless, manual_clock, (TEST_VALUES_FLAG, *window_flags, *overlay_flags, *project_flags, *extra))

        try:
            process, client = launch_app(command, lambda app: app.connect(ports[-1], startup_timeout, self._client_name), cwd=exe_path.parent, env=env)
        except AppLaunchError as error:
            if editor_dir is not None:
                editor_dir.cleanup()
            raise SessionError(str(error)) from error
        client.timeout = CALL_TIMEOUT_SECONDS
        self._app, self._client, self._editor_dir = process, client, editor_dir
        self._begin_session(["--headless"] * headless + ["--manual-clock"] * manual_clock + window_flags + list(extra))
        description = self._describe(ports[-1])
        if record is not None:
            self._start_recording_or_close(record, record_expect, description)
        return description

    def connect(
        self, host: str = DEFAULT_HOST, port: int = DEFAULT_PORT, record: str | None = None, record_expect: str = scenario.RECORD_MINIMAL
    ) -> dict[str, Any]:
        """Connects to an app that is already running with --control. An app that this session started earlier is stopped.

        `record` is the path of a scenario file to record to; the file replays from a fresh start of the app, which this app may be past (start_recording).
        """
        self.close()
        if record is not None:
            self._check_record_target(Path(record), record_expect)
        client = self._client_factory(host=host, port=port, timeout=CALL_TIMEOUT_SECONDS, name=self._client_name)
        try:
            client.connect()
        except ControlError as error:  # only the hello is answered with one
            raise SessionError(f"the app at {host}:{port} refused the client name '{self._client_name}' ({error})") from error
        except (ConnectionClosed, OSError) as error:
            if client.hello_lost:
                raise SessionError(f"the app at {host}:{port} closed the connection while it was told the client name ({error})") from error
            raise SessionError(f"nothing accepts a control connection at {host}:{port} ({error}); start the app with --control or use launch_app") from error
        self._client = client
        self._begin_session(None)
        description = self._describe(port)
        if record is not None:
            self._start_recording_or_close(record, record_expect, description)
        return description

    def call(self, method: str, params: dict[str, Any] | None = None, timeout: float | None = None) -> Any:
        """One control call. `timeout` (seconds) replaces the default for a call that is known to take long; a call that waits for frames
        (`step`, `run_until`, `walk_to`, a `batch` holding them) gets one for the frames it may wait.

        While recording, a call the app answered (or refused with a ControlError) becomes a line of the scenario; a SessionError is not recorded.
        """
        sent = copy.deepcopy(params) if self._recording is not None else None  # the caller may reuse its dict
        if timeout is None:
            timeout = self._wait_timeout(method, params)
        try:
            result = self._call_raw(method, params, timeout)
        except ControlError as error:
            self._calls_made += 1
            self._record(method, sent, scenario.Outcome(error_code=error.code, error_message=error.message))
            raise
        self._calls_made += 1
        recording = self._recording
        if recording is not None:
            self._record(method, sent, scenario.Outcome(result=result, version_step=recording.versions.step_of(result)))
        return result

    def _call_raw(self, method: str, params: dict[str, Any] | None = None, timeout: float | None = None) -> Any:
        client = self._client
        if client is None:
            raise SessionError("no app is connected: call launch_app or connect first")
        previous_timeout = client.timeout
        if timeout is not None:
            client.timeout = timeout
        try:
            return client.call(method, params)
        except (ConnectionClosed, ConnectionResetError, ConnectionAbortedError, BrokenPipeError) as error:
            # An app that is gone reads as a close frame or the end of the stream, and as a reset (Windows: WinError 10053 / 10054) when requests were in flight
            self._drop_client()
            raise SessionError(f"the app closed the connection ({error}); {self._exit_note()}") from error
        except TimeoutError as error:
            # The answer may still come and would be taken for the answer of the next call, so this connection is done
            self._drop_client()
            raise SessionError("the app did not answer in time; the connection was dropped (use connect to reach the app again)") from error
        except OSError as error:
            self._drop_client()
            raise SessionError(f"lost the connection to the app ({error})") from error
        finally:
            client.timeout = previous_timeout
            self._events.extend(client.events)
            client.events.clear()

    def step(self, frames: int = 1, dt: float | None = None) -> Any:
        """Runs `frames` frames of `dt` seconds on the manual clock (on the real clock it waits for that many frames)."""
        params: dict[str, Any] = {"frames": frames}
        if dt is not None:
            params["dt"] = dt
        return self.call(STEP_METHOD, params)

    def set_window(
        self,
        width: int,
        height: int,
        density: float | None = None,
        user_scale: float | None = None,
        safe_area: dict[str, float] | Sequence[float] | None = None,
    ) -> dict[str, Any]:
        """Changes the window of a headless app and answers its `window` object (as `status` has it), one frame later.

        `width` and `height` are window units; the picture is `round(size * density)` pixels. A value left out stays as it is. `safe_area` is a dict
        `{top, right, bottom, left}` or a tuple in that order, all four given (`{0,0,0,0}` clears it). A real window answers `not_headless`; a value
        outside the engine's limits is `invalid_params` and nothing changes (.claude/rules/control-window-api.md).
        """
        params: dict[str, Any] = {"width": width, "height": height}
        if density is not None:
            params["density"] = density
        if user_scale is not None:
            params["userScale"] = user_scale
        if safe_area is not None:
            params["safeArea"] = self._safe_area_object(safe_area)
        return self.call(SET_WINDOW_METHOD, params)

    def editor_state(self) -> dict[str, Any]:
        """The unsaved changes of the editor panels: `{anyDirty, documents: [{id, kind, name, dirty, path, file}]}` sorted by `id`.

        `file` is the real file a save writes: with `launch(content_overlay=...)` the copy in the overlay, never the checkout's file. An app that does not
        run in the editor is a SessionError: launch it with `editor=True` (a build without the editor runs Play).
        """
        try:
            return self.call(EDITOR_STATE_METHOD)
        except ControlError as error:
            if error.code == NOT_EDITOR_CODE:
                raise SessionError("the app does not run in the editor run mode: launch it with editor=True (a build without the editor cannot)") from error
            raise

    def imgui_find(
        self,
        label: str | None = None,
        *,
        label_contains: str | None = None,
        id: str | None = None,
        window: str | None = None,
        kind: str | None = None,
        visible_only: bool = False,
        limit: int | None = None,
    ) -> dict[str, Any]:
        """Windows and items the editor's ImGui drew, `{frame, display, wantCapture*, matches: [{kind, id, label, window?, x, y, width, height, visible, hovered}], ...}`.

        The rects are output pixels (the pixels of `screenshot` and `click_at`). With no filter only the windows are listed; an item exists only in a frame that
        drew it, so a menu's items are found while the menu is open (.claude/rules/control-imgui-api.md). `no_imgui` when no editor runs.
        """
        params: dict[str, Any] = {}
        for name, value in (("label", label), ("labelContains", label_contains), ("id", id), ("window", window), ("kind", kind), ("limit", limit)):
            if value is not None:
                params[name] = value
        if visible_only:
            params["visibleOnly"] = True
        return self.call(IMGUI_FIND_METHOD, params)

    def imgui_input(self, events: Sequence[dict[str, Any]], space: str | None = None) -> dict[str, Any]:
        """Sends `events` (`{type: move|click|down|up|wheel|key|text, ...}`) to the editor's ImGui and answers `{events, frames, wantCapture*, wantTextInput}`
        once ImGui has taken them and a frame has reacted; `space` is "output" (default, screenshot pixels) or "imgui" (ImGui's window units)."""
        params: dict[str, Any] = {"events": list(events)}
        if space is not None:
            params["space"] = space
        return self.call(IMGUI_INPUT_METHOD, params)

    def imgui_click(
        self,
        label: str | None = None,
        *,
        x: float | None = None,
        y: float | None = None,
        window: str | None = None,
        button: str = "left",
        count: int = 1,
        mods: Sequence[str] = (),
    ) -> dict[str, Any]:
        """Clicks the centre of the one visible item called `label` (in `window`, when given), or the point `x`, `y` in output pixels; `count` 2 is a double click.

        Zero matches or several are a SessionError listing what was found (name the `window`, or use `x` and `y`); nothing is clicked then. Answers what
        `imgui_input` answers.
        """
        if label is not None and (x is not None or y is not None):
            raise SessionError("imgui_click takes a label or a point (x and y), not both")
        event: dict[str, Any] = {"type": "click"}
        if label is not None:
            found = self.imgui_find(label, window=window, kind="item", visible_only=True)
            matches = found["matches"]
            where = f" in window '{window}'" if window is not None else ""
            if not matches:
                raise SessionError(f"no visible ImGui item '{label}'{where}: an item exists only in a frame that drew it (a menu item while its menu is open)")
            if len(matches) > 1 or found.get("truncated"):
                listed = "; ".join(f"'{match['label']}' in '{match.get('window', '')}' at ({match['x']:.0f}, {match['y']:.0f})" for match in matches)
                raise SessionError(f"{len(matches)} visible ImGui items called '{label}'{where}: {listed}; name the window or click a point")
            match = matches[0]
            event["x"] = match["x"] + match["width"] / 2
            event["y"] = match["y"] + match["height"] / 2
        elif x is not None and y is not None:
            event["x"] = x
            event["y"] = y
        elif x is not None or y is not None:
            raise SessionError("imgui_click needs both x and y")
        else:
            raise SessionError("imgui_click needs a label or a point (x and y)")
        if button != "left":
            event["button"] = button
        if count != 1:
            event["count"] = count
        if mods:
            event["mods"] = list(mods)
        return self.imgui_input([event])

    def imgui_type(self, text: str) -> dict[str, Any]:
        """Types `text` into the focused ImGui text field (UTF-8; ImGui's `wantTextInput` in the answer says whether one had the focus)."""
        return self.imgui_input([{"type": "text", "text": text}])

    def imgui_key(self, key: str, mods: Sequence[str] = ()) -> dict[str, Any]:
        """Presses and releases an ImGui key (`Enter`, `Escape`, `A`, `F6`, `LeftArrow`...); `mods` are "ctrl" (Cmd on macOS), "shift", "alt", "super"."""
        event: dict[str, Any] = {"type": "key", "key": key}
        if mods:
            event["mods"] = list(mods)
        return self.imgui_input([event])

    def imgui_wheel(self, x: float, y: float, dy: float, dx: float = 0.0) -> dict[str, Any]:
        """Moves the ImGui pointer to the output pixel `x`, `y` and turns the wheel there (`dy` positive scrolls up, as SDL)."""
        wheel: dict[str, Any] = {"type": "wheel", "dy": dy}
        if dx:
            wheel["dx"] = dx
        return self.imgui_input([{"type": "move", "x": x, "y": y}, wheel])

    def log_counts(self) -> dict[str, int]:
        """The warnings and errors the app has logged since its start: `{warnings, errors}` (`log` of `status`)."""
        return self.call("status")["log"]

    def log_mark(self) -> dict[str, Any]:
        """A mark of the app's log now, `{mark, warnings, errors}`: pass `mark` to log_since later to see only what was logged after it."""
        return self.call("log_mark")

    def log_since(self, mark: int, level: str = LOG_LEVEL_WARNING) -> dict[str, Any]:
        """The warnings and errors logged since `mark`: `{lines, warnings, errors, dropped, next, truncated?}`.

        `level` is "warning" (warnings and errors) or "error" (errors only). `dropped` lines fell out of the app's bounded history, so the counts are then lower bounds.
        """
        return self.call("log_since", {"mark": mark, "level": level})

    def log_subscribe(self, enabled: bool, level: str = LOG_LEVEL_WARNING) -> dict[str, Any]:
        """Turns the push of the event `log` on or off for the whole app (every client gets it); read it with take_event."""
        return self.call("log_subscribe", {"enabled": enabled, "level": level})

    def batch(self, calls: Sequence[tuple[str, dict[str, Any] | None] | dict[str, Any]], continue_on_error: bool = False) -> dict[str, Any]:
        """Runs `calls` in order in one request and answers `{results, stopped?}` as the app gives it.

        A call is a `(method, params)` pair or a `{"method", "params"}` dict. Each entry of `results` is `{"ok": true, "result"}` or
        `{"ok": false, "error": {code, message}}`; an error ends the batch (`stopped` is its index) unless `continue_on_error`. A refusal of the whole
        request (a bad shape) is a ControlError. A recording holds the batch as the one line it is.
        """
        entries: list[dict[str, Any]] = []
        for item in calls:
            method, params = (item.get("method"), item.get("params")) if isinstance(item, dict) else item
            entry: dict[str, Any] = {"method": method}
            if params:
                entry["params"] = params
            entries.append(entry)
        request: dict[str, Any] = {"calls": entries}
        if continue_on_error:
            request["continueOnError"] = True
        return self.call(BATCH_METHOD, request)

    def run_until(self, condition: dict[str, Any], max_frames: int = DEFAULT_RUN_UNTIL_FRAMES, dt: float | None = None) -> dict[str, Any]:
        """Runs frames until `condition` holds: `{met, frames, reason?, app?, version?, <clock>}`; reaching `max_frames` is `met: false`, not an error.

        `condition` comes from pointer_equals, version_moved or event_occurs. It is checked before the first frame and after every frame.
        """
        params: dict[str, Any] = {"condition": condition, "maxFrames": max_frames}
        if dt is not None:
            params["dt"] = dt
        return self.call(RUN_UNTIL_METHOD, params)

    def screenshot(self, max_size: int | None = None) -> tuple[bytes, dict[str, Any]]:
        """The PNG of the next frame and the rest of the answer: `width`, `height` and, when the picture lacks something, `note`.

        `max_size` shrinks the longer side of a bigger picture (the app's default is 1024).
        """
        result = self.call("screenshot", None if max_size is None else {"maxSize": max_size})
        return base64.b64decode(result["png_base64"]), {key: result[key] for key in ("width", "height", "note") if key in result}

    def app_log(self, lines: int = LOG_LINES) -> str:
        """The end of the output of the app this session started; an app it only connected to has none."""
        if self._app is None:
            raise SessionError("this session did not start the app, so it has no log; launch_app starts one")
        return self._app.log_tail(lines)

    def take_event(self, match: Callable[[dict[str, Any]], bool], timeout: float = 0.0) -> dict[str, Any] | None:
        """Takes the first push for which `match(event)` is true, from those kept or from the connection within `timeout` seconds; None if none came.

        The push is removed from the kept ones. Pushes that do not match are kept (up to EVENT_BUFFER_SIZE, the oldest go first).
        """
        client = self._client
        if client is None:
            raise SessionError("no app is connected: call launch_app or connect first")
        deadline = time.monotonic() + timeout
        polled = False
        while True:
            for event in self._events:
                if match(event):
                    self._events.remove(event)
                    return event
            remaining = deadline - time.monotonic()
            if polled and remaining <= 0:
                return None
            polled = True
            try:
                message = client.receive_message(max(remaining, EVENT_POLL_SECONDS))
            except TimeoutError:
                continue
            except (ConnectionClosed, OSError) as error:
                self._drop_client()
                raise SessionError(f"the app closed the connection ({error}); {self._exit_note()}") from error
            if "event" in message:
                self._events.append(message)

    def log_problems(self) -> list[str]:
        """The Warning, Error and Fatal lines the app this session started (the last one, also after quit) has logged so far.

        The app's stdout is block-buffered into the log file, so a Warning may show only after the app has exited; Error and Fatal go to stderr, unbuffered.
        """
        app = self._app or self._finished
        if app is None:
            raise SessionError("this session did not start the app, so it has no log; launch_app starts one")
        return app.log_problems()

    def start_recording(self, path: str, expect: str = scenario.RECORD_MINIMAL) -> dict[str, Any]:
        """Records the calls from now on into the scenario file `path` (written by stop_recording, quit and close).

        `expect` is "minimal" (error codes and version steps) or "full" (the answers too), see scenario.py. The file replays from a fresh
        start of the app: calls made before the recording are not in it, which the answer says when there were any.
        """
        target = Path(path)
        self._check_record_target(target, expect)
        if self._client is None:
            raise SessionError("no app is connected: call launch_app or connect first")
        if self._recording is not None:
            raise SessionError(f"already recording to {self._recording.path}; call record_stop first")
        app = selected_app(self._list_apps())
        if not app:
            raise SessionError("the app reports no active app, so the scenario header cannot name it")
        flags = self._flags if self._flags is not None else (["--manual-clock"] if self._call_raw("status").get("manualClock") else [])
        header = scenario.Header(scenario.SCENARIO_VERSION, app, list(flags))
        self._recording = _Recording(target.expanduser().resolve(), expect, header, scenario.VersionTracker(), [])
        answer: dict[str, Any] = {"path": str(self._recording.path), "expect": expect, "app": app, "flags": header.flags}
        if self._app is None:
            answer["note"] = "this app was not started by the session, so it may be past its start: the file replays from a fresh start of the app"
        elif self._calls_made > 0:
            answer["note"] = f"{self._calls_made} call(s) were made before the recording began; they are not in the file, which replays from a fresh start"
        return answer

    def stop_recording(self) -> dict[str, Any]:
        """Writes the scenario file and ends the recording: gives its `path` and the number of `calls` in it."""
        if self._recording is None:
            raise SessionError("not recording: call record_start first")
        return self._finish_recording()

    def quit(self, shutdown_timeout: float | None = None) -> dict[str, Any]:
        """Asks the app to quit, waits for the process (a launched one) and forgets it. A recording is written and reported as `recording`.

        `shutdown_timeout` (None: DEFAULT_SHUTDOWN_TIMEOUT) is how long the process gets before it is killed; `killedAfter` then says so.
        """
        result: dict[str, Any] = {}
        if self._client is not None:
            try:
                result = self.call(QUIT_METHOD) or {}
            except (ControlError, SessionError):
                pass  # it is going away either way
        launched = self._app
        exit_code = self._stop_app(DEFAULT_SHUTDOWN_TIMEOUT if shutdown_timeout is None else shutdown_timeout)
        self._drop_client()
        if exit_code is not None:
            result["exitCode"] = exit_code
        if launched is not None and launched.killed_after is not None:
            result["killedAfter"] = launched.killed_after
        if self._recording is not None:
            result["recording"] = self._finish_recording()
        return result

    def close(self) -> None:
        """Lets go of the app: a launched one is killed at once, one that was only connected to keeps running. A recording is written.

        A recording that cannot be written is dropped without an error: `launch` and `connect` call this first, and the old file must not stop a
        new app (`stop_recording` and `quit` report a write that fails).
        """
        self._drop_client()
        self._stop_app(0)
        if self._recording is not None:
            try:
                self._finish_recording()
            except SessionError:
                pass

    def _begin_session(self, flags: list[str] | None) -> None:
        self._flags = flags
        self._finished = None
        self._calls_made = 0
        self._events.clear()

    def _describe(self, port: int) -> dict[str, Any]:
        listed = self._list_apps()
        status = self._call_raw("status")
        return {"port": port, "status": status, "app": selected_app(listed), "activeApp": listed.get("active"), "apps": listed.get("apps", [])}

    def _list_apps(self) -> dict[str, Any]:
        """The `list_apps` answer; empty when the server has no app to name (`NO_APP_CODES`). Any other error is raised."""
        try:
            answer = self._call_raw("list_apps")
        except ControlError as error:
            if error.code not in NO_APP_CODES:
                raise
            return {}
        return answer if isinstance(answer, dict) else {}  # the other end of a tab link is a page, which may answer any shape

    @classmethod
    def _wait_timeout(cls, method: str, params: dict[str, Any] | None) -> float | None:
        """The timeout of a call that waits for frames, None for one that does not."""
        frames = cls._frames_waited(method, params)
        return None if frames is None else CALL_TIMEOUT_SECONDS + frames * STEP_SECONDS_PER_FRAME

    @classmethod
    def _frames_waited(cls, method: str, params: dict[str, Any] | None) -> int | None:
        """The most frames a call may wait for (a batch: the sum over its calls), None when it never waits."""
        if not isinstance(params, dict):
            params = {}
        if method == STEP_METHOD:
            return max(cls._count(params.get("frames"), 1), 0)
        if method == RUN_UNTIL_METHOD:
            return max(cls._count(params.get("maxFrames"), DEFAULT_RUN_UNTIL_FRAMES), 0)
        if method == WALK_TO_METHOD:
            seconds = params.get("timeout")
            if not isinstance(seconds, (int, float)) or isinstance(seconds, bool) or not 0 < seconds <= WALK_TO_MAX_SECONDS:
                seconds = WALK_TO_DEFAULT_SECONDS
            return math.ceil(seconds * WALK_FRAMES_PER_SECOND)
        if method == INPUT_PLAY_METHOD:
            steps = params.get("steps")
            return sum(cls._step_frames(step) for step in steps if isinstance(step, dict)) if isinstance(steps, list) else 0
        if method in (IMGUI_INPUT_METHOD, IMGUI_FIND_METHOD):
            return IMGUI_WAIT_FRAMES
        if method == BATCH_METHOD:
            calls = params.get("calls")
            if not isinstance(calls, list):
                return None
            waited = [cls._frames_waited(call.get("method"), call.get("params")) for call in calls if isinstance(call, dict)]
            frames = [count for count in waited if count is not None]
            return sum(frames) if frames else None
        return None

    @staticmethod
    def _window_flags(window: str | None, density: float | None, headless: bool) -> list[str]:
        """The start flags of a simulated window; both need a headless app, as the engine says at its start-up."""
        flags: list[str] = []
        if window is not None:
            if not WINDOW_SIZE_PATTERN.fullmatch(window):
                raise SessionError(f"window has to be 'WxH' in window units, e.g. '480x480', not '{window}'")
            flags.append(WINDOW_FLAG + window)
        if density is not None:
            flags.append(f"{DENSITY_FLAG}{density}")
        if flags and not headless:
            raise SessionError("window and density simulate a headless window; a real window's size and density belong to the system (leave headless on)")
        return flags

    @staticmethod
    def _safe_area_object(safe_area: dict[str, float] | Sequence[float]) -> dict[str, float]:
        if isinstance(safe_area, dict):
            return dict(safe_area)
        if len(safe_area) != len(SAFE_AREA_SIDES):
            raise SessionError(f"safe_area is a dict or {len(SAFE_AREA_SIDES)} numbers in the order {', '.join(SAFE_AREA_SIDES)}, not {len(safe_area)}")
        return dict(zip(SAFE_AREA_SIDES, safe_area))

    @classmethod
    def _step_frames(cls, step: dict[str, Any]) -> int:
        """The frames a step of input_play takes: the engine's (hold + wait) * times, each 1 when left out."""
        frames = max(cls._count(step.get("hold"), 1), 0) + max(cls._count(step.get("wait"), 1), 0)
        return frames * max(cls._count(step.get("times"), 1), 0)

    @staticmethod
    def _count(value: Any, default: int) -> int:
        return value if isinstance(value, int) and not isinstance(value, bool) else default

    @staticmethod
    def _check_record_target(path: Path, expect: str) -> None:
        if expect not in scenario.RECORD_MODES:
            raise SessionError(f"expect has to be one of {', '.join(scenario.RECORD_MODES)}, not '{expect}'")
        folder = path.expanduser().resolve().parent
        if not folder.is_dir():
            raise SessionError(f"cannot record to {path}: the folder {folder} does not exist")

    @staticmethod
    def _check_project(path: Path) -> Path:
        folder = path.expanduser().resolve()
        if not (folder / PROJECT_MANIFEST).is_file():
            raise SessionError(f"{folder} is no project folder: it has no {PROJECT_MANIFEST} (project_new makes a project)")
        return folder

    @staticmethod
    def _check_overlay_target(path: Path) -> Path:
        folder = path.expanduser().resolve()
        if folder.exists() and not folder.is_dir():
            raise SessionError(f"content_overlay {path} is not a folder")
        if png_ops.inside_git_work_tree(folder):
            raise SessionError(f"content_overlay {path} is inside a git work tree: the copy of the content must stay outside every repository")
        return folder

    def _start_recording_or_close(self, path: str, expect: str, description: dict[str, Any]) -> None:
        try:
            description["recording"] = self.start_recording(path, expect)
        except SessionError:
            self.close()
            raise

    def _record(self, method: str, params: dict[str, Any] | None, outcome: scenario.Outcome) -> None:
        recording = self._recording
        if recording is not None:
            expect = scenario.full_expect(outcome) if recording.mode == scenario.RECORD_FULL else scenario.minimal_expect(outcome)
            recording.steps.append(scenario.Step(method, params, expect))

    def _finish_recording(self) -> dict[str, Any]:
        recording, self._recording = self._recording, None
        assert recording is not None
        steps = recording.steps
        if steps and steps[-1].method == QUIT_METHOD:
            steps.pop()  # the player stops the app itself
        try:
            scenario.dump(recording.path, recording.header, steps)
        except OSError as error:
            raise SessionError(f"cannot write the scenario to {recording.path}: {error}") from error
        return {"path": str(recording.path), "calls": len(steps)}

    def _drop_client(self) -> None:
        client, self._client = self._client, None
        if client is not None:
            try:
                client.close()
            except (OSError, ConnectionClosed):
                pass

    def _stop_app(self, timeout: float) -> int | None:
        app, self._app = self._app, None
        if app is None:
            return None
        self._finished = app
        exit_code = app.stop(timeout)
        editor_dir, self._editor_dir = self._editor_dir, None
        if editor_dir is not None:
            editor_dir.cleanup()
        return exit_code

    def _exit_note(self) -> str:
        if self._app is None:
            return "start it again with launch_app or connect"
        code = self._app.exit_code
        return "the process is still running" if code is None else f"the process exited with code {code}, app_log has its last lines"
