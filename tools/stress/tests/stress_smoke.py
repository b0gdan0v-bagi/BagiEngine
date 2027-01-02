"""Control smoke test of BagiStress (the ctest entries BagiStressControlSmoke and BagiStressControlSmoke.<backend>, `be_add_app_control_tests`).

`--part` runs one of them: `headless` (the headless scenarios and the editor cycle) or a GPU backend (its hidden-window scenarios; 77
when the machine has none of them). Without it everything runs.

Starts the app in a fresh process per scene (sprites 500, entities 500, ui 200, cube, physics 100, physics3d 100, cubes 9, crowd 9, vegetation 500, terrain 9, ride 16), `--headless --control --manual-clock`, and drives
it over the control API: the state, `set_count` shown in the next frame (`frame_stats` draw calls and the `Stress objects` counter),
the bad values, screenshots that are not flat, `set_language` rewording the `ui` scene, `set_scene`, `ui_tree`, the scene methods on the `sprites` scene and the `set_window` step of smoke.py
on the `ui` scene (its Screen canvas must follow the simulated window), and a log with no Warning or Error. The `rmlui` scenario probes `get_state.scenes`
and prints a skip line when the build has no `rmlui` (only `ENGINE_UI_RMLUI` builds list it), so the same script passes in every preset; with it the scene's documents, textures,
`wheel_at` on both axes, `ReloadRmlUiDocuments` and the scene switch are checked. The `cube` scenario checks that a game without 3D says so in one line, no error, and still draws the 2D; `vulkan cube`, on a hidden GPU window, that the picture is not flat and changes with the game clock; the `editor` rows there, that the editor's empty panels have the theme's colour. The `cubes` scenario checks that one line and no draw without 3D; on a GPU window, one draw per cube and floor, into the shadow map and into the picture, and that the picture moves. The `crowd` scenario checks the same for the animated characters: one line without 3D, on a GPU window one draw of the crowd and one of the floor in each pass. The `vegetation` scenario checks one line without 3D and, on a GPU window, that the plants are drawn and sway with the game clock; the `terrain` scenario the same line and, on a GPU window, that the chunks are drawn and a still camera draws the same every frame. The `physics` scenario (shaken, one physics thread) reads the world with `physics_pause`: it is built, holds a body per ball and every ball is awake, and the draw calls follow the count; `physics settled` steps until no body is awake. The `physics3d` scenarios do the same over the 3D world; the scene draws nothing without `meshes`, so they expect no line about 3D and take no picture. The `reflection` scene drives the by-name methods over `StressGame` (`list_types`, `describe_type`, `schema`,
`get_property`, `set_property`, `call_method`), builds the script stubs from the live schema and checks the engine's `config/*.xml` against the XSD made from the live schema (`tools/schema`; printed as skipped when `xmllint` is missing, and the editor's own config files in a build without the editor, which has no type for them). The `editor` scenario runs `--headless --editor` (a temp `BAGI_EDITOR_DIR`): `status.runMode` is `Editor`, the fresh editor answers `playState` `Edit` with no active game, a screenshot is the whole window and differs from the Play mode's of the same game; after `play` a `scene_save` is `save_failed`, the App menu opens the App panel, a chord closes it and opens it again, its filter takes typed text, and an action button changes `get_state` and the picture, all through `imgui_find` / `imgui_input`, and `stop` answers `Edit` again; it also runs with `--content-overlay=<temp folder>`, and `editor_state` must say nothing is dirty, name a `scene:` document whose `file` is inside that folder, and the checkout's `SceneConfig.xml` is unchanged with nothing written into the folder (a build without the editor prints a skip line). The `editor cycle` step starts an editor of its own through `AppSession` (the moves of `tools/qa/bagi_qa_editor.py` need its `imgui_*` helpers) and never leaves Edit: a rename makes the scene dirty in `dirty`, `any_dirty` and `editor_state`, the overlay holds no scene file yet, Save clears the flag and writes the overlay's file only, and the checkout's `SceneConfig.xml` keeps its hash; first a fresh editor shows no panel but the Viewport, and the Scene Editor opens left of it and File changes under it (a stale `imgui.ini` leaves a panel floating). The helpers are those of tools/control/tests/smoke.py (the default scenario of `smoke.py` is not touched).

Unlike smoke.py's `run_smoke` this script drives the process through `AppProcess`, because the check of the game's log needs the log's
path and `smoke.play` keeps it to itself. Exit codes as smoke.py: 0 passed, 1 failed, 77 skipped (the executable is not built).
"""

import argparse
import contextlib
import functools
import hashlib
import os
import sys
import tempfile
from collections.abc import Iterator
from pathlib import Path
from typing import Callable

ENGINE_DIR = Path(os.environ["BAGI_ENGINE_DIR"]) if "BAGI_ENGINE_DIR" in os.environ else Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE_DIR / "tools" / "control"))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "control" / "tests"))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "qa"))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "schema"))

from bagi_control_client import BagiControlClient, ConnectionClosed, ControlError  # noqa: E402
import bagi_qa_editor as editor  # noqa: E402
from bagi_session import AppSession, SessionError, editor_directory  # noqa: E402
from app_process import BACKEND_UNAVAILABLE_MARKER, PORT_TAKEN_MARKER, AppLaunchError, AppProcess, build_app_command, free_port, preset_executable  # noqa: E402
from schema_to_luals import build_stubs  # noqa: E402
from schema_to_xsd import Binding, check_files, convert_config_dir, find_xmllint  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, SmokeFailure, check, check_scene_methods, check_window_control, expect_error, take_screenshot  # noqa: E402

STATUS_STARTUP_TIMEOUT = 30.0
# The start of the line that keeps a skip from failing a full run (tools/alltests/CLAUDE.md): the product is there
UNAVAILABLE_SKIP = "SKIPPED: not available on this machine"
SHUTDOWN_TIMEOUT = 60.0  # above what load alone takes to exit; a hang is still killed, and its threads printed
STEADY_FRAMES = 6  # a window of frames of an unchanged scene
SETTLE_FRAMES = 3  # a change made through the control API reaches the scene in the next frame; one more for the scene switch
MIN_SHOT_COLORS = 3  # a picture of a scene is not flat: a background and at least two more colours
OBJECTS_COUNTER = "Stress objects"
SPRITES_COUNT = 500
ENTITIES_COUNT = 500
UI_COUNT = 200
REFLECTION_COUNT = 50
RMLUI_COUNT = 20
GPU_SPRITES_COUNT = 500
CUBE_COUNT = 1  # the cube scene ignores the count
PHYSICS_COUNT = 100
PHYSICS_OTHER_BODIES = 2  # the kinematic box and the static body of the shelves
PHYSICS_FLAGS = ["--stress-scene=physics", f"--stress-count={PHYSICS_COUNT}", "--stress-physics-threads=1"]
PHYSICS_SLEEP_STEPS = 30  # frames per `step` while the settled balls fall asleep
PHYSICS_SLEEP_LIMIT = 600  # frames: kSettledReadySteps of StressPhysicsComponent, what a measurement waits at most
PHYSICS3D_COUNT = 100
PHYSICS3D_FLAGS = ["--stress-scene=physics3d", f"--stress-count={PHYSICS3D_COUNT}", "--stress-physics-threads=1"]
CUBE_FLAGS = ["--stress-scene=cube", f"--stress-count={CUBE_COUNT}"]
CUBE_TURN_STEPS = 60  # frames of the game clock after which the cube has visibly turned
CUBE_NO_3D = "Scene 'StressCube': cannot draw in 3D"  # the one line of the cube scene where the renderer has no 3D
CUBES_COUNT = 9
CUBES_DRAW_CALLS = 3
CUBES_FLAGS = ["--stress-scene=cubes", f"--stress-count={CUBES_COUNT}"]
CUBES_NO_3D = "StressCubesComponent: cannot draw in 3D"
CROWD_COUNT = 9
CROWD_DRAW_CALLS = 4  # the crowd and the floor, each into the shadow map and into the picture
CROWD_FLAGS = ["--stress-scene=crowd", f"--stress-count={CROWD_COUNT}"]
CROWD_NO_3D = "Scene 'StressCrowd': cannot draw in 3D"
VEGETATION_COUNT = 500
VEGETATION_FLAGS = ["--stress-scene=vegetation", f"--stress-count={VEGETATION_COUNT}"]
VEGETATION_NO_3D = "Scene 'StressVegetation': cannot draw in 3D"
TERRAIN_COUNT = 9
TERRAIN_FLAGS = ["--stress-scene=terrain", f"--stress-count={TERRAIN_COUNT}"]
TERRAIN_NO_3D = "Scene 'StressTerrain': cannot draw in 3D"
RIDE_COUNT = 16
RIDE_FLAGS = ["--stress-scene=ride", f"--stress-count={RIDE_COUNT}"]
RIDE_NO_3D = "Scene 'StressRide': cannot draw in 3D"
RIDE_STOPS = 5  # the places of a ride whose draws are compared
RIDE_STOP_FRAMES = 20  # between two of them: 50 m, so that chunks change their level
VEGETATION_SWAY_STEPS = 30  # frames of the game clock after which the wind has visibly moved the plants
RMLUI_COUNTER_PREFIX = "Stress rmlui "
RMLUI_STEPS = 30  # RmlUi scrolls a wheel step smoothly over the frames of the game clock that follow
# Inside the scroller of the panel (tools/stress/assets/ui/stress_rmlui.rcss: 360 x 240 dp, 40 dp from the right and bottom of the 1920 x 1080 reference, which is the headless output)
RMLUI_PANEL_X = 1700
RMLUI_PANEL_Y = 920
EDITOR_WINDOW = (1280, 720)  # window units: room for the docks of the editor
CYCLE_FLAGS = ["--stress-scene=entities", "--stress-count=1"]  # the scene of the edit charter (tools/stress/qa/editor_charter.py)
CYCLE_NODE = "Run"
CYCLE_RENAMED = "RunRenamed"
EDITOR_FRAMES = 5  # ImGui lays its docks out over more than one frame
EDITOR_PANEL_COLOR = (54, 54, 55)  # `panelBg` of src/Widgets/ImGuiTheme.cpp in bytes
EDITOR_PANEL_TOLERANCE = 2  # a channel: the rounding of the way to linear light and back
EDITOR_MIN_PANEL_SHARE = 0.1  # of the picture; the docked panels around the viewport cover several times that
STRESS_SCENE_FILE = ENGINE_DIR / "tools" / "stress" / "config" / "SceneConfig.xml"  # the tracked file the editor's scene document stands for
EDITOR_SCENE_PATH = "config/SceneConfig.xml"
INSPECTED_CONFIG = "config/LoggerConfig.xml"
CONTENT_OVERLAY_FLAG = "--content-overlay="
NO_EDITOR_WARNING = "this build has no editor"  # the one Warning a build without the editor logs for --editor
APP_PANEL_WINDOW = "App"  # the window of "App Panel" in the App menu: its title is `App###AppPanel`
ACTION_FILTER = "##appActionFilter"  # the InputText that narrows the action buttons of the App panel
FILTER_TEXT = "count"  # keeps `set_count ...` and drops `set_scene ...`
CLICKED_ACTION_TYPE = "set_count"  # a listed action whose button is labelled `set_count count=N` (the Console's syntax); the listed counts depend on the current one
RUN_NUMBER_MAX = 1000  # the range of the field `runNumber` of StressGame
ENGINE_CONFIG_DIR = ENGINE_DIR / "config"
ENGINE_PANELS_DIR = ENGINE_CONFIG_DIR / "panels"  # panel assets: the root element names the type, so no binding is needed
# The engine's config files whose reflected type is not named like their stem (tools/schema/CLAUDE.md, "What the XSD says")
ENGINE_CONFIG_BINDINGS = {
    "LoggerConfig": Binding("LoggerManager"),
    "AssertHandlersConfig": Binding("AssertHandlerManager"),
    "WidgetsConfig": Binding("WidgetList"),
    "PlayWidgetsConfig": Binding("WidgetList"),
    "SDLWindowConfig": Binding("SDLWindowConfig", "window"),
    "AudioConfig": Binding("AudioSettings"),
    "RenderQualityConfig": Binding("RenderQualitySettings"),
}
ENGINE_CONFIG_BY_HAND = {"EditorAgents", "ParticlePresets", "TextConfig", "UIConfig"}  # read by hand: no reflected type named like the file, so no XSD
EDITOR_WIDGETS_CONFIG = "WidgetsConfig"  # the widgets of the Editor run mode
EDITOR_ONLY_CONFIGS = {"EditorConfig"}  # reflected by the editor's code alone, so a build without it makes no XSD for them
EDITOR_WIDGET_TYPE = "EditorLayoutWidget"  # in the live schema only when the build has the editor


def last_frame(client: BagiControlClient) -> dict:
    return client.call("frame_stats", {"frames": 1})["frames"][-1]


def settle(client: BagiControlClient) -> dict:
    """Steps the frames a change needs and gives the stats of the last one."""
    client.call("step", {"frames": SETTLE_FRAMES})
    return last_frame(client)


def stress_state(client: BagiControlClient) -> dict:
    return client.call("get_state")["state"]


def check_state(client: BagiControlClient, scene: str, count: int) -> None:
    state = stress_state(client)
    check(state["scene"] == scene and state["count"] == count, f"get_state shows {state['scene']} {state['count']}, expected {scene} {count}")
    check(client.call("list_apps")["active"] == "Stress", f"list_apps does not say Stress: {client.call('list_apps')}")
    frame = settle(client)
    check(frame["counters"].get(OBJECTS_COUNTER) == count, f"the counter '{OBJECTS_COUNTER}' is {frame['counters'].get(OBJECTS_COUNTER)}, the count is {count}")


def set_count(client: BagiControlClient, count: int) -> dict:
    client.call("perform_action", {"type": "set_count", "count": count})
    frame = settle(client)
    check(stress_state(client)["count"] == count, f"set_count {count} did not change the state")
    check(frame["counters"].get(OBJECTS_COUNTER) == count, f"the counter '{OBJECTS_COUNTER}' is {frame['counters'].get(OBJECTS_COUNTER)} after set_count {count}")
    return frame


def check_bad_counts(client: BagiControlClient) -> None:
    state = client.call("get_state")
    version = state["version"]
    for bad in (0, state["state"]["maxCount"] + 1, 1.5, "7", None):
        expect_error("invalid_params", lambda bad=bad: client.call("perform_action", {"type": "set_count", "count": bad}), f"set_count {bad!r}")
    expect_error("invalid_params", lambda: client.call("perform_action", {"type": "set_count"}), "set_count without a count")
    expect_error("illegal_action", lambda: client.call("perform_action", {"type": "no_such_action"}), "an unknown action")
    check(client.call("get_state")["version"] == version, "a refused action moved the state version")


def check_not_flat(client: BagiControlClient, what: str) -> object:
    image = take_screenshot(client)
    check(len(image.colors()) >= MIN_SHOT_COLORS, f"the screenshot of {what} has {len(image.colors())} colours: it is flat")
    return image


def check_ui_tree(client: BagiControlClient, scene: str) -> None:
    tree = client.call("ui_tree")
    check(tree["scene"] == scene, f"ui_tree is of the scene '{tree['scene']}', not '{scene}'")
    check(len(tree["canvases"]) >= 1, "ui_tree has no canvas")


def scenario_sprites(client: BagiControlClient) -> None:
    check_state(client, "sprites", SPRITES_COUNT)
    before = last_frame(client)["drawCalls"]
    check(before >= SPRITES_COUNT, f"{SPRITES_COUNT} sprites made {before} draw calls")
    after = set_count(client, SPRITES_COUNT * 2)["drawCalls"]
    check(after > before, f"the draw calls did not grow with the count: {before} then {after}")
    check(set_count(client, SPRITES_COUNT // 2)["drawCalls"] < after, "the draw calls did not fall with the count")
    check_bad_counts(client)
    check_not_flat(client, "sprites")
    check_scene_methods(client)
    expect_error("invalid_params", lambda: client.call("perform_action", {"type": "set_scene", "scene": "nowhere"}), "a scene that does not exist")


def scenario_gpu_batching(client: BagiControlClient, batching: bool) -> None:
    """A settled frame of the sprites scene on a GPU backend: batched, far fewer submissions than sprites; with `--stress-no-batching`, one each."""
    check_state(client, "sprites", GPU_SPRITES_COUNT)
    frame = settle(client)
    check(frame["primitives"] == GPU_SPRITES_COUNT, f"{GPU_SPRITES_COUNT} sprites made {frame['primitives']} primitives")
    if batching:
        check(frame["drawCalls"] < GPU_SPRITES_COUNT, f"batched, {GPU_SPRITES_COUNT} sprites still made {frame['drawCalls']} draw calls")
    else:
        check(frame["drawCalls"] == GPU_SPRITES_COUNT, f"unbatched, {GPU_SPRITES_COUNT} sprites made {frame['drawCalls']} draw calls")


def scenario_entities(client: BagiControlClient) -> None:
    check_state(client, "entities", ENTITIES_COUNT)
    check(last_frame(client)["drawCalls"] == 0, "the entities scene drew something")
    check(set_count(client, ENTITIES_COUNT * 2)["drawCalls"] == 0, "the entities scene drew something after set_count")
    check_bad_counts(client)


def physics_report(client: BagiControlClient) -> dict:
    """The world of the active scene; the call that reads it leaves it running."""
    return client.call("physics_pause", {"paused": False})


def check_shaken_world(client: BagiControlClient, count: int, other_bodies: int = PHYSICS_OTHER_BODIES) -> None:
    report = physics_report(client)
    check(report["built"] is True, f"physics_pause says no world is built: {report}")
    check(report["bodies"] == count + other_bodies, f"{count} balls made {report['bodies']} bodies")
    # The balls and the box: none of them may sleep, the static body never does anything else
    check(report["awakeBodies"] == count + 1, f"{report['awakeBodies']} bodies of the shaken {count} balls and the box are awake")


def scenario_physics(client: BagiControlClient) -> None:
    check_state(client, "physics", PHYSICS_COUNT)
    check_shaken_world(client, PHYSICS_COUNT)
    before = last_frame(client)["drawCalls"]
    check(before >= PHYSICS_COUNT, f"{PHYSICS_COUNT} balls made {before} draw calls")
    after = set_count(client, PHYSICS_COUNT * 2)["drawCalls"]
    check(after > before, f"the draw calls did not grow with the count: {before} then {after}")
    check_shaken_world(client, PHYSICS_COUNT * 2)
    check(set_count(client, PHYSICS_COUNT // 2)["drawCalls"] < after, "the draw calls did not fall with the count")
    check_shaken_world(client, PHYSICS_COUNT // 2)
    check_bad_counts(client)
    check_not_flat(client, "physics")


def scenario_physics_settled(client: BagiControlClient) -> None:
    check_state(client, "physics", PHYSICS_COUNT)
    report = physics_report(client)
    stepped = 0
    while report["awakeBodies"] != 0 and stepped < PHYSICS_SLEEP_LIMIT:
        client.call("step", {"frames": PHYSICS_SLEEP_STEPS})
        stepped += PHYSICS_SLEEP_STEPS
        report = physics_report(client)
    check(report["awakeBodies"] == 0, f"{report['awakeBodies']} bodies of the settled balls are still awake after {stepped} frames")
    check(report["bodies"] == PHYSICS_COUNT + PHYSICS_OTHER_BODIES and report["contacts"] > 0, f"the settled world is {report}")
    check_not_flat(client, "physics settled")


def scenario_physics3d(client: BagiControlClient) -> None:
    """The 3D world headless: the scene draws nothing without its `meshes` field (so no line about 3D and no picture to look at), and the world is read like the 2D one."""
    check_state(client, "physics3d", PHYSICS3D_COUNT)
    check(last_frame(client)["drawCalls"] == 0, "the physics3d scene drew something without meshes")
    check_shaken_world(client, PHYSICS3D_COUNT, other_bodies=1)
    set_count(client, PHYSICS3D_COUNT * 2)
    check_shaken_world(client, PHYSICS3D_COUNT * 2, other_bodies=1)
    check_bad_counts(client)


def scenario_physics3d_settled(client: BagiControlClient) -> None:
    check_state(client, "physics3d", PHYSICS3D_COUNT)
    report = physics_report(client)
    stepped = 0
    while report["awakeBodies"] != 0 and stepped < PHYSICS_SLEEP_LIMIT:
        client.call("step", {"frames": PHYSICS_SLEEP_STEPS})
        stepped += PHYSICS_SLEEP_STEPS
        report = physics_report(client)
    check(report["awakeBodies"] == 0, f"{report['awakeBodies']} bodies of the settled 3D objects are still awake after {stepped} frames")
    # The box, and the static body of the shelves when the pile has more than a layer
    check(PHYSICS3D_COUNT + 1 <= report["bodies"] <= PHYSICS3D_COUNT + 2 and report["contacts"] > 0, f"the settled 3D world is {report}")


def check_no_errors(client: BagiControlClient) -> None:
    errors = [line["message"] for line in client.call("log_since", {"mark": 0, "level": "error"})["lines"]]
    check(not errors, f"a headless game without 3D logged errors: {errors}")


def scenario_cube(client: BagiControlClient) -> None:
    """Headless, on the software renderer, which has no 3D: the scene says so in one line, no error, however many frames run, and draws its 2D."""
    check_state(client, "cube", CUBE_COUNT)
    client.call("step", {"frames": STEADY_FRAMES})
    check(last_frame(client)["drawCalls"] > 0, "the cube scene drew no 2D")
    check_not_flat(client, "cube without 3D")
    check_no_errors(client)
    # Picking needs no 3D renderer: the cube is clicked where a GPU backend would show it
    answer = client.call("scene_click", {"node": "Field"})
    check(answer["consumed"] and answer["takenBy"] == "node", f"scene_click of the cube answered {answer}")


def scenario_gpu_cube(client: BagiControlClient) -> None:
    """The cube on a GPU backend: its window can be captured, and the picture moves with the game clock (the 2D over the cube does not)."""
    check_state(client, "cube", CUBE_COUNT)
    first = check_not_flat(client, "the cube")
    client.call("step", {"frames": CUBE_TURN_STEPS})
    check(check_not_flat(client, "the turned cube").rows != first.rows, f"the picture of the cube did not change in {CUBE_TURN_STEPS} frames")


def scenario_cubes(client: BagiControlClient) -> None:
    """The cubes without 3D: one line, no error, however many frames run, and nothing drawn."""
    check_state(client, "cubes", CUBES_COUNT)
    client.call("step", {"frames": STEADY_FRAMES})
    check(last_frame(client)["drawCalls"] == 0, "the cubes scene drew something without 3D")
    check_no_errors(client)


def scenario_gpu_cubes(client: BagiControlClient) -> None:
    """The cubes and the floor are one draw into the shadow map and one each into the picture, which moves with the game clock."""
    check_state(client, "cubes", CUBES_COUNT)
    primitives = 2 * (CUBES_COUNT + 1)
    frame = settle(client)
    check(frame["drawCalls"] == CUBES_DRAW_CALLS, f"{CUBES_COUNT} cubes and a floor made {frame['drawCalls']} draw calls, not {CUBES_DRAW_CALLS}")
    check(frame["primitives"] == primitives, f"{CUBES_COUNT} cubes and a floor in two passes are {frame['primitives']} primitives, not {primitives}")
    first = check_not_flat(client, "the cubes")
    client.call("step", {"frames": CUBE_TURN_STEPS})
    check(check_not_flat(client, "the turned cubes").rows != first.rows, f"the picture of the cubes did not change in {CUBE_TURN_STEPS} frames")


def scenario_crowd(client: BagiControlClient) -> None:
    """The crowd without 3D: one line, no error, however many frames run, and nothing drawn."""
    check_state(client, "crowd", CROWD_COUNT)
    client.call("step", {"frames": STEADY_FRAMES})
    check(last_frame(client)["drawCalls"] == 0, "the crowd scene drew something without 3D")
    check_no_errors(client)


def scenario_gpu_crowd(client: BagiControlClient) -> None:
    """However many characters, they are one draw per pass, and they move with the game clock."""
    check_state(client, "crowd", CROWD_COUNT)
    frame = settle(client)
    check(frame["drawCalls"] == CROWD_DRAW_CALLS, f"{CROWD_COUNT} characters and a floor made {frame['drawCalls']} draw calls, not {CROWD_DRAW_CALLS}")
    first = check_not_flat(client, "the crowd")
    client.call("step", {"frames": CUBE_TURN_STEPS // 2})
    check(check_not_flat(client, "the moved crowd").rows != first.rows, f"the picture of the crowd did not change in {CUBE_TURN_STEPS // 2} frames")


def scenario_vegetation(client: BagiControlClient) -> None:
    """The field without 3D: one line, no error, however many frames run, and nothing drawn."""
    check_state(client, "vegetation", VEGETATION_COUNT)
    client.call("step", {"frames": STEADY_FRAMES})
    check(last_frame(client)["drawCalls"] == 0, "the vegetation scene drew something without 3D")
    check_no_errors(client)


def scenario_gpu_vegetation(client: BagiControlClient) -> None:
    """The plants are drawn as instances and sway in the wind with the game clock."""
    check_state(client, "vegetation", VEGETATION_COUNT)
    frame = settle(client)
    check(frame["drawCalls"] > 0 and frame["primitives"] > VEGETATION_COUNT, f"{VEGETATION_COUNT} plants made {frame['drawCalls']} draw calls of {frame['primitives']} primitives")
    first = check_not_flat(client, "the vegetation")
    client.call("step", {"frames": VEGETATION_SWAY_STEPS})
    check(check_not_flat(client, "the swayed vegetation").rows != first.rows, f"the picture of the vegetation did not change in {VEGETATION_SWAY_STEPS} frames")


def scenario_terrain(client: BagiControlClient) -> None:
    """The tiles without 3D: one line, no error, however many frames run, and nothing drawn."""
    check_state(client, "terrain", TERRAIN_COUNT)
    client.call("step", {"frames": STEADY_FRAMES})
    check(last_frame(client)["drawCalls"] == 0, "the terrain scene drew something without 3D")
    check_no_errors(client)


def scenario_gpu_terrain(client: BagiControlClient) -> None:
    """The chunks of the tiles are drawn, into the shadow map and into the picture, and a still camera draws the same every frame."""
    check_state(client, "terrain", TERRAIN_COUNT)
    frame = settle(client)
    check(frame["drawCalls"] > TERRAIN_COUNT, f"{TERRAIN_COUNT} tiles of several chunks made {frame['drawCalls']} draw calls")
    check_not_flat(client, "the terrain")
    client.call("step", {"frames": STEADY_FRAMES})
    later = last_frame(client)
    check((later["drawCalls"], later["primitives"]) == (frame["drawCalls"], frame["primitives"]), f"the draws of a still terrain changed: {frame} then {later}")


def scenario_ride(client: BagiControlClient) -> None:
    """The streamed tiles without 3D: one line, no error, however many frames run, and nothing drawn."""
    check_state(client, "ride", RIDE_COUNT)
    client.call("step", {"frames": STEADY_FRAMES})
    check(last_frame(client)["drawCalls"] == 0, "the ride scene drew something without 3D")
    check_no_errors(client)


def scenario_gpu_ride(client: BagiControlClient) -> None:
    """The camera rides over the tiles, and a ride that starts again draws the same at the same places."""
    check_state(client, "ride", RIDE_COUNT)

    def ride() -> list[tuple[int, int, int]]:
        # An equal count changes nothing, so it goes by another one; no frame sees that
        for count in (RIDE_COUNT + 1, RIDE_COUNT):
            client.call("perform_action", {"type": "set_count", "count": count})
        draws = []
        for _ in range(RIDE_STOPS):
            client.call("step", {"frames": RIDE_STOP_FRAMES})
            frame = last_frame(client)
            draws.append((frame["drawCalls"], frame["primitives"], frame["triangles"]))
        return draws

    first = ride()
    check(all(draw_calls > 0 for draw_calls, _, _ in first), f"the ride drew nothing at one of its places: {first}")
    check(len(set(first)) > 1, f"the ride draws the same at every place, so the camera stands: {first}")
    check_not_flat(client, "the ride")
    again = ride()
    check(again == first, f"the same ride drew {first} and then {again}")


def share_of_color(image: object, color: tuple[int, ...], tolerance: int) -> float:
    """The part of the pixels of `image` whose first channels are those of `color`, each within `tolerance`."""
    matches = 0
    for row in image.rows:
        for start in range(0, len(row), image.channels):
            matches += all(abs(row[start + channel] - value) <= tolerance for channel, value in enumerate(color))
    return matches / (image.width * image.height)


def scenario_gpu_editor(client: BagiControlClient) -> None:
    """The editor on a GPU backend, where ImGui writes into an sRGB target: its empty panels have the theme's colour, not the lighter one of a colour encoded twice. A build without the editor skips."""
    run_mode = client.call("status")["runMode"]
    if run_mode == "Play":
        print("gpu editor: SKIPPED, status.runMode is Play (the build has no editor)", flush=True)
        return
    check(run_mode == "Editor", f"status.runMode is '{run_mode}' with --editor")
    client.call("step", {"frames": EDITOR_FRAMES})
    shot = take_screenshot(client, {"maxSize": max(EDITOR_WINDOW)})
    share = share_of_color(shot, EDITOR_PANEL_COLOR, EDITOR_PANEL_TOLERANCE)
    check(share >= EDITOR_MIN_PANEL_SHARE, f"only {share:.3f} of the editor's picture has the panel colour {EDITOR_PANEL_COLOR}")


def check_frame_memory_is_given_back(client: BagiControlClient) -> None:
    """Steady frames report the same arenaUsedBytes: the arenas of the frame are reset, not summed. It guards the frame arena only once a scene draws a user of it (a box with a shadow or glow); until then the value is constant and the check cannot fail."""
    settle(client)
    client.call("step", {"frames": STEADY_FRAMES})
    used = [frame["arenaUsedBytes"] for frame in client.call("frame_stats", {"frames": STEADY_FRAMES})["frames"]]
    check(len(used) == STEADY_FRAMES and max(used) == min(used), f"arenaUsedBytes of {STEADY_FRAMES} steady frames differ: {used}")


def scenario_ui(client: BagiControlClient) -> None:
    check_state(client, "ui", UI_COUNT)
    check_frame_memory_is_given_back(client)
    check(last_frame(client)["drawCalls"] > 0, "the ui scene drew nothing")
    check_ui_tree(client, "StressUi")
    check_window_control(client, headless=True)  # the scene with a Screen canvas: the layout follows the simulated window
    english = check_not_flat(client, "ui (en)")
    client.call("perform_action", {"type": "set_language", "language": "ru"})
    client.call("step", {"frames": SETTLE_FRAMES})
    russian = check_not_flat(client, "ui (ru)")
    check(russian.rows != english.rows, "set_language did not change the picture of the ui scene")
    check(set_count(client, UI_COUNT * 2)["drawCalls"] > 0, "the ui scene drew nothing after set_count")
    check_bad_counts(client)


def scenario_scenes(client: BagiControlClient) -> None:
    """Starts as sprites; every set_scene switches what is drawn and the app stays 'Stress'."""
    check_state(client, "sprites", SPRITES_COUNT)
    check(last_frame(client)["drawCalls"] > 0, "sprites drew nothing")
    client.call("perform_action", {"type": "set_scene", "scene": "entities"})
    frame = settle(client)
    check(stress_state(client)["scene"] == "entities" and frame["drawCalls"] == 0, f"after set_scene entities the frame drew {frame['drawCalls']}")
    client.call("perform_action", {"type": "set_scene", "scene": "ui"})
    frame = settle(client)
    check(stress_state(client)["scene"] == "ui" and frame["drawCalls"] > 0, f"after set_scene ui the frame drew {frame['drawCalls']}")
    check_ui_tree(client, "StressUi")
    check(client.call("list_apps")["active"] == "Stress", "list_apps lost the game after set_scene")


def rmlui_counters(client: BagiControlClient) -> dict[str, float]:
    counters = last_frame(client)["counters"]
    return {name.removeprefix(RMLUI_COUNTER_PREFIX): value for name, value in counters.items() if name.startswith(RMLUI_COUNTER_PREFIX)}


def rmlui_counter(client: BagiControlClient, name: str) -> float:
    counters = rmlui_counters(client)
    check(name in counters, f"frame_stats has no counter '{RMLUI_COUNTER_PREFIX}{name}': {sorted(counters)}")
    return counters[name]


def rmlui_wheel(client: BagiControlClient, dx: int, dy: int, flipped: bool = False) -> None:
    answer = client.call("wheel_at", {"x": RMLUI_PANEL_X, "y": RMLUI_PANEL_Y, "dx": dx, "dy": dy, "flipped": flipped})
    check(answer["consumed"] is True, f"wheel_at over the panel was not consumed: {answer}")
    client.call("step", {"frames": RMLUI_STEPS})


def scenario_rmlui(client: BagiControlClient) -> None:
    """Starts as sprites; the scene exists only in a build with the RmlUi host, so the scenario probes for it and skips itself otherwise."""
    if "rmlui" not in client.call("get_state")["state"]["scenes"]:
        print("rmlui: SKIPPED, get_state.scenes has no rmlui (the build has no ENGINE_UI_RMLUI)", flush=True)
        return
    check_state(client, "sprites", RMLUI_COUNT)
    client.call("perform_action", {"type": "set_scene", "scene": "rmlui"})
    settle(client)
    check_state(client, "rmlui", RMLUI_COUNT)
    check(rmlui_counter(client, "documents") == RMLUI_COUNT, f"the documents counter is {rmlui_counter(client, 'documents')}, the count is {RMLUI_COUNT}")
    check(rmlui_counter(client, "textures") > 0, "the scene made no texture")
    check(rmlui_counter(client, "scroll x") == 0 and rmlui_counter(client, "scroll y") == 0, "the panel starts scrolled")
    check(last_frame(client)["drawCalls"] > 0, "the rmlui scene drew nothing")
    check_not_flat(client, "rmlui")

    for count in (RMLUI_COUNT * 2, RMLUI_COUNT // 2):
        set_count(client, count)
        check(rmlui_counter(client, "documents") == count, f"the documents counter is {rmlui_counter(client, 'documents')} after set_count {count}")
    check_bad_counts(client)
    client.call("perform_action", {"type": "set_language", "language": "ru"})
    client.call("step", {"frames": SETTLE_FRAMES})
    check(rmlui_counter(client, "documents") == RMLUI_COUNT // 2, "set_language changed the documents counter")
    client.call("perform_action", {"type": "set_language", "language": "en"})

    # SDL: y negative scrolls down, x positive scrolls right, `flipped` reverses both
    client.call("step", {"frames": SETTLE_FRAMES})
    rmlui_wheel(client, 0, -1)
    down = rmlui_counter(client, "scroll y")
    check(down > 0 and rmlui_counter(client, "scroll x") == 0, f"a wheel down scrolled y to {down} and x to {rmlui_counter(client, 'scroll x')}")
    rmlui_wheel(client, 0, 1)
    check(rmlui_counter(client, "scroll y") < down, "the opposite wheel did not scroll y back")
    rmlui_wheel(client, 1, 0)
    right = rmlui_counter(client, "scroll x")
    check(right > 0, "a wheel to the right did not scroll x")
    rmlui_wheel(client, 1, 0, flipped=True)
    check(rmlui_counter(client, "scroll x") < right, "a flipped wheel to the right did not scroll x back")

    reloads = rmlui_counter(client, "reloads")
    client.call("call_method", {"root": "app", "method": "ReloadRmlUiDocuments"})
    client.call("step", {"frames": SETTLE_FRAMES})
    check(rmlui_counter(client, "reloads") == reloads + 1, f"the reloads counter is {rmlui_counter(client, 'reloads')} after one request")
    check(rmlui_counter(client, "scroll x") == 0 and rmlui_counter(client, "scroll y") == 0, "the panel is still scrolled after a reload")
    check(rmlui_counter(client, "documents") == RMLUI_COUNT // 2, "the reload changed the documents")
    check_not_flat(client, "rmlui after the reload")

    client.call("perform_action", {"type": "set_scene", "scene": "sprites"})
    settle(client)
    check(stress_state(client)["scene"] == "sprites" and last_frame(client)["drawCalls"] > 0, "the switch from rmlui to sprites did not draw sprites")
    client.call("perform_action", {"type": "set_scene", "scene": "rmlui"})
    settle(client)
    check(rmlui_counter(client, "documents") == RMLUI_COUNT // 2, "the switch back to rmlui lost its documents")


def keys_named(value: object, name: str) -> list[str]:
    """The paths of every member called `name` in a JSON value (the schema carries no hash: a number above 2^53 is not safe in a client)."""
    found: list[str] = []
    if isinstance(value, dict):
        for key, child in value.items():
            if key == name:
                found.append(key)
            found.extend(keys_named(child, name))
    elif isinstance(value, list):
        for child in value:
            found.extend(keys_named(child, name))
    return found


def named(items: list[dict], name: str, what: str) -> dict:
    matches = [item for item in items if item.get("name") == name]
    check(len(matches) == 1, f"{what}: {len(matches)} entries named '{name}'")
    return matches[0]


def check_stress_game_description(client: BagiControlClient) -> None:
    listed = client.call("list_types", {"base": "IApp"})["types"]
    check([entry["name"] for entry in listed] == ["StressGame"], f"list_types IApp: {[entry['name'] for entry in listed]}")
    expect_error("unknown_type", lambda: client.call("list_types", {"base": "NoSuchType"}), "list_types of an unknown base")
    expect_error("unknown_type", lambda: client.call("describe_type", {"name": "NoSuchType"}), "describe_type of an unknown type")
    expect_error("invalid_params", lambda: client.call("describe_type", {"name": 7}), "describe_type with a number as the name")
    expect_error("invalid_params", lambda: client.call("describe_type", {"name": "StressGame", "extras": ["methods"]}), "describe_type with an argument it does not take")
    expect_error("invalid_params", lambda: client.call("list_types", {"base": "IApp", "limit": 0}), "list_types with a limit of 0")

    described = client.call("describe_type", {"name": "StressGame"})
    check(described["parent"] == "IApp" and described["bases"] == ["IApp"], f"describe_type StressGame: parent {described['parent']}, bases {described['bases']}")
    check("methods" not in described and "fields" not in described, "the default describe_type carries the extras")
    own_fields = [field for field in described["allFields"] if field["owner"] == "StressGame"]
    run_number = named(own_fields, "runNumber", "the own fields of StressGame")
    check(run_number["type"]["kind"] == "uint32", f"runNumber is {run_number['type']}")
    check(run_number["attributes"]["range"] == [0, RUN_NUMBER_MAX], f"runNumber range: {run_number['attributes']}")
    check("tooltip" in run_number["attributes"], "runNumber has no tooltip")
    state_version = named(own_fields, "stateVersion", "the own fields of StressGame")
    check(state_version["attributes"].get("readonly") is True, f"stateVersion attributes: {state_version['attributes']}")
    check(len(own_fields) == 2 and len(described["allFields"]) == 2, "allFields of StressGame name another owner")
    with_methods = client.call("describe_type", {"name": "StressGame", "fields": ["methods"]})
    set_count = named(with_methods["methods"], "SetObjectCount", "the methods of StressGame")
    check(set_count["callable"] is True and set_count["isConst"] is False, f"SetObjectCount: {set_count}")
    check([param["name"] for param in set_count["params"]] == ["count"], f"SetObjectCount params: {set_count['params']}")
    describe = named(with_methods["methods"], "Describe", "the methods of StressGame")
    check(describe["callable"] is True and describe["isConst"] is True and describe["result"]["kind"] == "string", f"Describe: {describe}")


def check_properties(client: BagiControlClient) -> None:
    first = client.call("get_property", {"root": "app", "path": "runNumber"})
    check(first == {"root": "app", "path": "runNumber", "value": 0}, f"get_property runNumber: {first}")
    written = client.call("set_property", {"root": "app", "path": "runNumber", "value": 42})
    check(written["value"] == 42, f"set_property answered {written}, not the value read back")
    check(client.call("get_property", {"root": "app", "path": "runNumber"})["value"] == 42, "the written runNumber was not read back")

    expect_error("out_of_range", lambda: client.call("set_property", {"root": "app", "path": "runNumber", "value": RUN_NUMBER_MAX + 1}), "runNumber over its range")
    expect_error("type_mismatch", lambda: client.call("set_property", {"root": "app", "path": "runNumber", "value": "seven"}), "a text for a number")
    expect_error("invalid_params", lambda: client.call("set_property", {"root": "app", "path": "runNumber", "value": None}), "a null value")
    expect_error("read_only", lambda: client.call("set_property", {"root": "app", "path": "stateVersion", "value": 1}), "the read-only stateVersion")
    expect_error("not_found", lambda: client.call("get_property", {"root": "app", "path": "noSuchField"}), "a path that does not exist")
    expect_error("invalid_path", lambda: client.call("get_property", {"root": "app", "path": "[["}), "a bad path")
    expect_error("unknown_root", lambda: client.call("get_property", {"root": "nowhere", "path": "runNumber"}), "an unknown root")
    expect_error("invalid_params", lambda: client.call("get_property", {"path": "runNumber"}), "get_property without a root")
    check(client.call("get_property", {"root": "app", "path": "runNumber"})["value"] == 42, "a refused write changed runNumber")


def described_state(state: dict) -> str:
    """What `Describe()` of StressGame says for a `get_state` state."""
    return f"scene={state['scene']} count={state['count']} language={state['language']}"


def check_methods(client: BagiControlClient) -> None:
    described = client.call("call_method", {"root": "app", "method": "Describe"})
    check(described == {"root": "app", "method": "Describe", "result": described_state(stress_state(client))}, f"Describe answered {described}")

    version = client.call("get_state")["version"]
    outcome = client.call("call_method", {"root": "app", "method": "SetObjectCount", "arguments": {"count": REFLECTION_COUNT * 2}})
    check("result" not in outcome, f"SetObjectCount answered a result: {outcome}")
    frame = settle(client)
    state = stress_state(client)
    check(state["count"] == REFLECTION_COUNT * 2, f"SetObjectCount did not change the count: {state}")
    check(frame["counters"].get(OBJECTS_COUNTER) == REFLECTION_COUNT * 2, f"the counter '{OBJECTS_COUNTER}' is {frame['counters'].get(OBJECTS_COUNTER)} after SetObjectCount")
    check(client.call("get_state")["version"] > version, "SetObjectCount did not move the state version")
    check(client.call("call_method", {"root": "app", "method": "Describe"})["result"] == described_state(state), "Describe does not follow get_state after SetObjectCount")
    check(client.call("get_property", {"root": "app", "path": "stateVersion"})["value"] == client.call("get_state")["version"], "stateVersion is not the state version")

    version = client.call("get_state")["version"]
    for bad, description in (("many", "a text"), (-1, "a negative count"), (1.5, "a fraction")):
        expect_error("bad_arguments", lambda bad=bad: client.call("call_method", {"root": "app", "method": "SetObjectCount", "arguments": {"count": bad}}), f"SetObjectCount with {description}")
    expect_error("bad_arguments", lambda: client.call("call_method", {"root": "app", "method": "SetObjectCount"}), "SetObjectCount without its count")
    expect_error("bad_arguments", lambda: client.call("call_method", {"root": "app", "method": "SetObjectCount", "arguments": {"count": 5, "extra": 1}}), "SetObjectCount with an argument it has not")
    check(stress_state(client)["count"] == REFLECTION_COUNT * 2 and client.call("get_state")["version"] == version, "a refused call changed the state")
    expect_error("unknown_function", lambda: client.call("call_method", {"root": "app", "method": "NoSuchMethod"}), "an unknown method")
    expect_error("unknown_root", lambda: client.call("call_method", {"root": "nowhere", "method": "Describe"}), "a call on an unknown root")
    expect_error("invalid_params", lambda: client.call("call_method", {"root": "app", "method": "SetObjectCount", "arguments": [1]}), "arguments that are not an object")


def check_render_quality(client: BagiControlClient) -> None:
    default = client.call("render_quality_state")["default"]
    for level in ("low", "medium", "high"):
        answer = client.call("render_quality_set", {"level": level})
        state = client.call("render_quality_state")
        check(answer == state and state["level"] == level, f"render_quality_set {level} answered {answer}, then the state is {state}")
    client.call("render_quality_set", {"level": default})


def check_schema(client: BagiControlClient) -> dict:
    schema = client.call("schema")
    check(schema["version"] == 1, f"schema version {schema['version']}")
    stress_game = named(schema["types"], "StressGame", "the types of the schema")
    check(stress_game["parent"] == "IApp" and stress_game["creatable"] is True, f"StressGame in the schema: parent {stress_game['parent']}, creatable {stress_game['creatable']}")
    named(schema["types"], "IApp", "the types of the schema")
    games = [entry for entry in schema["factories"] if entry["base"] == "IApp"]
    check(len(games) == 1 and "StressGame" in games[0]["derived"], f"IApp as a factory base: {games}")
    app_root = named(schema["roots"], "app", "the roots of the schema")
    check(app_root.get("type") == "StressGame", f"the root game is of the type {app_root.get('type')}")
    names = [entry["name"] for entry in schema["types"]]
    check(names == sorted(names), "the types of the schema are not sorted by name")
    check(not keys_named(schema, "hash"), "the schema carries a hash")
    return schema


def check_script_stubs(schema: dict) -> None:
    """The script stubs made from the live schema (`tools/schema`) type the game's root and name its methods."""
    lines = [line.strip() for line in build_stubs(schema).splitlines()]
    expected = ("---@class StressGame : IApp", "---@field runNumber integer", "function StressGame:SetObjectCount(count) end", '---@overload fun(name: "app"): StressGame')
    for text in expected:
        check(any(line.startswith(text) for line in lines), f"the script stubs have no line '{text}'")


def check_config_files(schema: dict) -> None:
    """Every config file of the engine that has a reflected type is valid against the XSD made from the live schema (xmllint judges)."""
    if find_xmllint() is None:
        print("reflection: SKIPPED the check of config/*.xml against the schema: xmllint is not on PATH", flush=True)
        return
    with tempfile.TemporaryDirectory() as temp_dir:
        results = convert_config_dir(schema, ENGINE_CONFIG_DIR, Path(temp_dir), ENGINE_CONFIG_BINDINGS)
        uncovered = {result.stem for result in results if result.xsd is None}
        covered = len(results) - len(uncovered)
        print(f"reflection: config/*.xml against the schema: {covered} covered, {len(uncovered)} not covered ({', '.join(sorted(uncovered))})", flush=True)
        # The editor's types are not reflected in a build without the editor, and such a build only ever runs the Play mode, which never reads their files
        editor_built = any(entry["name"] == EDITOR_WIDGET_TYPE for entry in schema["types"])
        expected = ENGINE_CONFIG_BY_HAND if editor_built else ENGINE_CONFIG_BY_HAND | EDITOR_ONLY_CONFIGS
        check(uncovered == expected, f"the config files without an XSD are {sorted(uncovered)}, expected {sorted(expected)}: " + "; ".join(f"{result.stem}: {result.reason}" for result in results if result.xsd is None))
        if not editor_built:
            left_out = ", ".join(f"config/{stem}.xml" for stem in sorted(EDITOR_ONLY_CONFIGS | {EDITOR_WIDGETS_CONFIG}))
            print(f"reflection: SKIPPED the check of {left_out}: the build has no editor, which alone reflects their types", flush=True)
        checked = [result for result in results if editor_built or result.stem != EDITOR_WIDGETS_CONFIG]
        findings = check_files(checked, ENGINE_CONFIG_DIR)
        for stem, lines in findings.items():
            raise SmokeFailure(f"config/{stem}.xml does not match its XSD: {lines[0]}")
        # A panel asset is a pure class, reflected in every build, so none of the files is left out here
        panels = convert_config_dir(schema, ENGINE_PANELS_DIR, Path(temp_dir) / "panels")
        uncovered_panels = [result for result in panels if result.xsd is None]
        check(panels and not uncovered_panels, "config/panels has no file or one without an XSD: " + "; ".join(f"{result.stem}: {result.reason}" for result in uncovered_panels))
        for stem, lines in check_files(panels, ENGINE_PANELS_DIR).items():
            raise SmokeFailure(f"config/panels/{stem}.xml does not match its XSD: {lines[0]}")


def scenario_reflection(client: BagiControlClient) -> None:
    check_state(client, "sprites", REFLECTION_COUNT)
    check_stress_game_description(client)
    check_properties(client)
    check_methods(client)
    check_render_quality(client)
    schema = check_schema(client)
    check_script_stubs(schema)
    check_config_files(schema)


def editor_flags(count: int, editor: bool) -> list[str]:
    width, height = EDITOR_WINDOW
    return [f"--window={width}x{height}", "--stress-scene=sprites", f"--stress-count={count}", *(["--editor"] if editor else [])]


def play_picture(exe: Path) -> object:
    """A screenshot of the same game and window in the Play run mode, from a fresh process."""
    pictures: list[object] = []

    def shoot(client: BagiControlClient) -> None:
        client.call("step", {"frames": SETTLE_FRAMES})
        pictures.append(take_screenshot(client, {"maxSize": max(EDITOR_WINDOW)}))

    play(exe, editor_flags(SPRITES_COUNT, editor=False), shoot, free_port())
    return pictures[0]


def file_hash(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def check_editor_state(client: BagiControlClient, overlay: Path) -> None:
    """`editor_state` of a fresh editor run into an overlay: nothing is dirty, the scene document points into the overlay (not yet written), and nothing is written.

    BagiStress has no TextureLibrary, so the sprite library row is clean with no path, and no config is selected, so there is no `config` row.
    Making a document dirty and saving it needs `imgui_input`: `scenario_editor_cycle` does it in an editor of its own.
    """
    state = client.call("editor_state")
    check(state["anyDirty"] is False, f"editor_state: anyDirty is {state['anyDirty']} in a fresh editor")
    documents = {document["id"]: document for document in state["documents"]}
    check(list(documents) == sorted(documents), f"editor_state: the documents are not sorted by id: {list(documents)}")
    scenes = [document for document in documents.values() if document["kind"] == "scene"]
    check(len(scenes) == 1 and scenes[0]["id"].startswith("scene:"), f"editor_state: expected one scene document, got {list(documents)}")
    scene = scenes[0]
    check(scene["path"] == EDITOR_SCENE_PATH, f"editor_state: the scene path is '{scene['path']}'")
    expected_file = overlay.resolve() / EDITOR_SCENE_PATH
    check(Path(scene["file"]).resolve() == expected_file, f"editor_state: the scene file is '{scene['file']}', expected {expected_file} inside the overlay")
    check(scene["dirty"] is False, "editor_state: a fresh scene is dirty")
    library = documents.get("library:sprites")
    check(library is not None and library["kind"] == "library" and library["dirty"] is False, f"editor_state: the sprite library row is {library}")
    check(not any(document["kind"] == "config" for document in documents.values()), f"editor_state: a config row with no config selected: {list(documents)}")
    print(f"editor: editor_state ok, {len(documents)} documents, scene file {scene['file']}", flush=True)


def imgui_matches(client: BagiControlClient, **params: object) -> list[dict]:
    """The matches of one `imgui_find`; an item that is not drawn in the frame is not in the list."""
    return client.call("imgui_find", params)["matches"]


def imgui_click(client: BagiControlClient, label: str, contains: bool = False) -> dict:
    """Clicks the centre of the one visible item called `label` (with `contains`, holding that text) and answers what ImGui made of the click. The tabs of the
    rail, which carry the names of menus (App), are left out."""
    name = {"labelContains": label} if contains else {"label": label}
    found = [item for item in imgui_matches(client, **name, kind="item", visibleOnly=True) if editor.RAIL_CHILD not in item.get("window", "")]
    check(len(found) == 1, f"{len(found)} visible ImGui items are called '{label}', expected one")
    item = found[0]
    return client.call("imgui_input", {"events": [{"type": "click", "x": item["x"] + item["width"] / 2, "y": item["y"] + item["height"] / 2}]})


def check_app_panel_window(client: BagiControlClient, shown: bool, when: str) -> None:
    windows = imgui_matches(client, label=APP_PANEL_WINDOW, kind="window")
    check(bool(windows) == shown, f"the App panel is {'missing' if shown else 'still there'} {when}")
    if shown:
        check(windows[0]["width"] > 0 and windows[0]["height"] > 0, f"the App panel has an empty rect {windows[0]}")


def drive_editor_panels(client: BagiControlClient) -> None:
    """The editor as a person uses it, through imgui_find and imgui_input: the App menu opens the App panel, a chord closes and opens it, its filter takes text,
    and a click on an action changes the app and the picture (.claude/rules/control-imgui-api.md)."""
    check(imgui_matches(client, label="No Such Item") == [], "a name that is not there is not an empty list")
    check_app_panel_window(client, False, "before anyone opened it")
    check(not imgui_matches(client, label="App Panel"), "a menu item is listed while its menu is closed")

    imgui_click(client, editor.MENU_BUTTON_MARK, contains=True)
    menu = imgui_click(client, "App")
    check(menu["wantCaptureMouse"], "ImGui did not take the click on the App menu")
    imgui_click(client, "App Panel")
    check_app_panel_window(client, True, "after App, App Panel")
    check(not imgui_matches(client, label="App Panel"), "the App menu is still open after its item was clicked")

    chord = [{"type": "key", "key": "G", "mods": ["ctrl", "shift"]}]
    client.call("imgui_input", {"events": chord})
    client.call("step", {"frames": editor.PANEL_CLOSE_FRAMES})
    check_app_panel_window(client, False, "after the chord Ctrl+Shift+G")
    client.call("imgui_input", {"events": chord})
    check_app_panel_window(client, True, "after the chord Ctrl+Shift+G again")
    expect_error("invalid_params", lambda: client.call("imgui_input", {"events": [{"type": "key", "key": "NoSuchKey"}]}), "an unknown key")

    check(imgui_click(client, ACTION_FILTER)["wantTextInput"], "the filter field of the App panel did not take the focus")
    check(client.call("imgui_input", {"events": [{"type": "text", "text": FILTER_TEXT}]})["wantTextInput"], "ImGui lost the focus of the filter while it took the text")
    check(not imgui_matches(client, label="set_scene scene=ui"), "the filter left an action that has no '" + FILTER_TEXT + "' in it")

    version = client.call("get_state")["version"]
    action = next(entry for entry in client.call("list_actions")["actions"] if entry["type"] == CLICKED_ACTION_TYPE)
    label = f"{CLICKED_ACTION_TYPE} count={action['count']}"
    before = take_screenshot(client, {"maxSize": max(EDITOR_WINDOW)})
    imgui_click(client, label)
    state = client.call("get_state")
    check(state["state"]["count"] == action["count"], f"the count is {state['state']['count']} after the button '{label}'")
    check(state["version"] > version, "the state version did not move after the action button")
    client.call("step", {"frames": SETTLE_FRAMES})
    after = take_screenshot(client, {"maxSize": max(EDITOR_WINDOW)})
    check(after.rows != before.rows, f"the picture of the editor did not change after the button '{label}'")


def check_asset_inspector(client: BagiControlClient) -> None:
    """A config opened by `asset_open` has a window that `asset_inspectors` lists and `imgui_find` finds by the name both answer."""
    opened = client.call("asset_open", {"path": INSPECTED_CONFIG})
    check(opened["path"] == INSPECTED_CONFIG and opened["kind"] == "Config", f"asset_open of {INSPECTED_CONFIG} answered {opened}")
    client.call("step", {"frames": EDITOR_FRAMES})
    listed = client.call("asset_inspectors")["inspectors"]
    check([(entry["path"], entry["window"], entry["dirty"]) for entry in listed] == [(INSPECTED_CONFIG, opened["window"], False)], f"asset_inspectors after asset_open: {listed}")
    windows = imgui_matches(client, label=opened["window"], kind="window")
    check(len(windows) == 1 and windows[0]["width"] > 0 and windows[0]["height"] > 0, f"imgui_find of the window '{opened['window']}': {windows}")
    expect_error("asset_not_found", lambda: client.call("asset_open", {"path": "config/NoSuchAsset.xml"}), "asset_open of a file that is not there")
    print(f"editor: asset_open of {INSPECTED_CONFIG}, listed and found by imgui_find", flush=True)


def check_starts_editing(client: BagiControlClient) -> None:
    """A fresh editor edits its scenes: the game is selected, not running, so nothing answers for it until `play`."""
    status = client.call("status")
    check(status.get("playState") == "Edit", f"status.playState is {status.get('playState')!r} in a fresh editor")
    games = client.call("list_apps")
    check("active" not in games, f"a fresh editor runs a game: {games}")
    expect_error("no_active_app", lambda: client.call("get_state"), "get_state in a fresh editor")


def play_and_stop_the_panels(client: BagiControlClient) -> None:
    """The panels over a running game: its scene cannot be saved, the App panel acts on it, and `stop` leaves the editor with nothing to save."""
    check(client.call("play")["playState"] == "Play", "play did not answer Play")
    check_state(client, "sprites", SPRITES_COUNT)
    expect_error("save_failed", lambda: client.call("scene_save"), "scene_save while the game plays")
    drive_editor_panels(client)
    check(client.call("stop")["playState"] == "Edit", "stop did not answer Edit")
    state = client.call("editor_state")
    check(state["anyDirty"] is False, f"editor_state after stop: {state}")


def scenario_editor(client: BagiControlClient, exe: Path, overlay: Path) -> None:
    """The Editor run mode headless: the picture is the whole window, not the app alone, and `editor_state` names the overlay's file. A build without the editor runs Play and the scenario skips itself."""
    run_mode = client.call("status")["runMode"]
    if run_mode == "Play":
        print("editor: SKIPPED, status.runMode is Play (the build has no editor)", flush=True)
        return
    check(run_mode == "Editor", f"status.runMode is '{run_mode}' with --editor")
    check_starts_editing(client)
    client.call("step", {"frames": EDITOR_FRAMES})
    shot = take_screenshot(client, {"maxSize": max(EDITOR_WINDOW)})
    check((shot.width, shot.height) == EDITOR_WINDOW, f"the screenshot of the editor is {shot.width}x{shot.height}, the window is {EDITOR_WINDOW[0]}x{EDITOR_WINDOW[1]}")
    check(len(shot.colors()) >= MIN_SHOT_COLORS, f"the screenshot of the editor has {len(shot.colors())} colours: it is flat")
    check(shot.rows != play_picture(exe).rows, "the screenshot of the editor is the picture of the Play run mode")
    scene_hash = file_hash(STRESS_SCENE_FILE)
    check_editor_state(client, overlay)
    check(file_hash(STRESS_SCENE_FILE) == scene_hash, f"the run changed {STRESS_SCENE_FILE}")
    check(not (overlay / EDITOR_SCENE_PATH).exists(), "a run that saved nothing wrote the overlay's scene file")
    print("editor: the checkout's SceneConfig.xml is unchanged and the overlay holds no scene file", flush=True)
    play_and_stop_the_panels(client)
    check_asset_inspector(client)  # last: its window floats over the left column, where the App panel is clicked
    check(file_hash(STRESS_SCENE_FILE) == scene_hash and not (overlay / EDITOR_SCENE_PATH).exists(), "a Play of the editor wrote a scene file")


def editor_session_error(session: AppSession, error: Exception) -> SmokeFailure:
    return SmokeFailure(f"{error!r}\n--- game log (tail) ---\n{session.app_log()}")


def launch_cycle_editor(session: AppSession, exe: Path, overlay: Path) -> dict:
    """The editor of the cycle step."""
    return session.launch(exe=str(exe), extra=CYCLE_FLAGS, editor=True, content_overlay=str(overlay))


def check_panels_open_at_their_places(session: AppSession) -> None:
    """A fresh editor shows the Viewport alone; a panel opens docked at its place. A layout file that knows a window by an old name leaves it floating."""
    check(not editor.panel_open(session, editor.SCENE_EDITOR) and not editor.panel_open(session, "File changes"), "a fresh editor shows more panels than the Viewport")
    editor.open_panel(session, editor.SCENE_EDITOR)
    editor.open_panel(session, "File changes")
    names = ("Viewport", editor.SCENE_EDITOR, "File changes")
    found = {name: [match for match in session.imgui_find(kind="window", label=name)["matches"] if "/" not in match["label"]] for name in names}  # a child window is `<parent>/...`
    check(all(len(matches) == 1 for matches in found.values()), f"expected one window of each name, found {found}")
    viewport, scene, changes = (matches[0] for matches in found.values())
    left = scene["x"] + scene["width"] <= viewport["x"]
    under = changes["x"] == viewport["x"] and changes["width"] == viewport["width"] and changes["y"] >= viewport["y"] + viewport["height"]
    check(left and under, f"the Scene Editor is not left of the Viewport or File changes not under it: {found}")
    print("editor cycle: the Scene Editor opened left of the Viewport and File changes under it", flush=True)


def drive_editor_cycle(session: AppSession, overlay: Path, scene_hash: str) -> None:
    check(editor.dirty(session) is False and editor.any_dirty(session) is False, "a fresh editor reports unsaved changes")
    session.step(EDITOR_FRAMES)
    check_panels_open_at_their_places(session)
    editor.widen_left_dock(session)
    editor.select_node(session, CYCLE_NODE)
    editor.rename_selected(session, CYCLE_RENAMED)
    scene = editor.scene_document(session)
    check(editor.dirty(session) and editor.any_dirty(session), "after a rename the scene is not dirty")
    check(scene["id"].startswith("scene:") and scene["dirty"] is True, f"editor_state after the rename: {scene}")
    scene_file = Path(scene["file"])
    check(scene_file.resolve().is_relative_to(overlay.resolve()), f"the scene file '{scene_file}' is not inside the overlay {overlay}")
    check(not scene_file.exists(), "the overlay holds the scene file before Save")
    check(file_hash(STRESS_SCENE_FILE) == scene_hash, "the checkout's SceneConfig.xml changed before Save")
    print(f"editor cycle: the rename made {scene['id']} dirty, nothing written yet", flush=True)
    editor.save(session)
    check(not editor.dirty(session) and not editor.any_dirty(session), "after Save the editor still reports unsaved changes")
    check(scene_file.is_file(), f"Save wrote no file at {scene_file}")
    check(f'name="{CYCLE_RENAMED}"' in scene_file.read_text(encoding="utf-8"), f"the saved file has no node '{CYCLE_RENAMED}'")
    check(file_hash(STRESS_SCENE_FILE) == scene_hash, f"Save changed {STRESS_SCENE_FILE}")
    print("editor cycle: Save cleared the flag and wrote the overlay's file only; the checkout's SceneConfig.xml is unchanged", flush=True)


def scenario_editor_cycle(exe: Path) -> None:
    """An edit makes the scene dirty, Save clears it and writes the overlay's copy, the checkout is never written. Its own editor, not `play`: the moves need the helpers of a `AppSession`. A build without the editor skips."""
    scene_hash = file_hash(STRESS_SCENE_FILE)
    session = AppSession()
    try:
        with editor_directory(), temporary_folder() as overlay:
            run_mode = (launch_cycle_editor(session, exe, overlay).get("status") or {}).get("runMode")
            if run_mode == "Play":
                print("editor cycle: SKIPPED, status.runMode is Play (the build has no editor)", flush=True)
                return
            check(run_mode == "Editor", f"status.runMode is '{run_mode}' with --editor")
            drive_editor_cycle(session, overlay, scene_hash)
            code = session.quit(SHUTDOWN_TIMEOUT).get("exitCode")
            check(code == 0, session.finished_app.exit_report("the game"))
            problems = session.log_problems()
            check(not problems, "the game's log has problems:\n" + "\n".join(problems))
    except (SessionError, ControlError, ConnectionClosed, OSError, KeyError) as error:
        raise editor_session_error(session, error) from error
    finally:
        session.close()


@contextlib.contextmanager
def temporary_folder() -> Iterator[Path]:
    with tempfile.TemporaryDirectory() as folder:
        yield Path(folder)


GPU_SPRITES_FLAGS = ["--stress-scene=sprites", f"--stress-count={GPU_SPRITES_COUNT}"]
GPU_UNBATCHED_FLAGS = [*GPU_SPRITES_FLAGS, "--stress-no-batching"]
GPU_BATCHED = functools.partial(scenario_gpu_batching, batching=True)
GPU_UNBATCHED = functools.partial(scenario_gpu_batching, batching=False)
GPU_EDITOR_FLAGS = [*GPU_SPRITES_FLAGS, "--editor"]

# (name, backend, flags, scenario): a fresh game on a hidden window of the GPU; a machine without the backend skips them (never a failure)
GPU_SCENARIOS: list[tuple[str, str, list[str], Callable[..., None]]] = [
    ("sdl-gpu batched", "sdl-gpu", GPU_SPRITES_FLAGS, GPU_BATCHED),
    ("sdl-gpu unbatched", "sdl-gpu", GPU_UNBATCHED_FLAGS, GPU_UNBATCHED),
    ("vulkan batched", "vulkan", GPU_SPRITES_FLAGS, GPU_BATCHED),
    ("vulkan unbatched", "vulkan", GPU_UNBATCHED_FLAGS, GPU_UNBATCHED),
    ("vulkan cube", "vulkan", CUBE_FLAGS, scenario_gpu_cube),
    ("vulkan cubes", "vulkan", CUBES_FLAGS, scenario_gpu_cubes),
    ("vulkan crowd", "vulkan", CROWD_FLAGS, scenario_gpu_crowd),
    ("vulkan vegetation", "vulkan", VEGETATION_FLAGS, scenario_gpu_vegetation),
    ("vulkan terrain", "vulkan", TERRAIN_FLAGS, scenario_gpu_terrain),
    ("vulkan ride", "vulkan", RIDE_FLAGS, scenario_gpu_ride),
    ("vulkan editor", "vulkan", GPU_EDITOR_FLAGS, scenario_gpu_editor),
    ("sdl-gpu-api batched", "sdl-gpu-api", GPU_SPRITES_FLAGS, GPU_BATCHED),
    ("sdl-gpu-api unbatched", "sdl-gpu-api", GPU_UNBATCHED_FLAGS, GPU_UNBATCHED),
    ("sdl-gpu-api cube", "sdl-gpu-api", CUBE_FLAGS, scenario_gpu_cube),
    ("sdl-gpu-api cubes", "sdl-gpu-api", CUBES_FLAGS, scenario_gpu_cubes),
    ("sdl-gpu-api crowd", "sdl-gpu-api", CROWD_FLAGS, scenario_gpu_crowd),
    ("sdl-gpu-api vegetation", "sdl-gpu-api", VEGETATION_FLAGS, scenario_gpu_vegetation),
    ("sdl-gpu-api terrain", "sdl-gpu-api", TERRAIN_FLAGS, scenario_gpu_terrain),
    ("sdl-gpu-api ride", "sdl-gpu-api", RIDE_FLAGS, scenario_gpu_ride),
    ("sdl-gpu-api editor", "sdl-gpu-api", GPU_EDITOR_FLAGS, scenario_gpu_editor),
]


HEADLESS_PART = "headless"
GPU_BACKENDS = list(dict.fromkeys(backend for _, backend, _, _ in GPU_SCENARIOS))


# What the log of a headless scenario holds exactly once. These lines are below Warning, which `log_since` does not answer
NO_3D_LINES = {scenario_cube: (CUBE_NO_3D,), scenario_cubes: (CUBES_NO_3D,), scenario_crowd: (CROWD_NO_3D,), scenario_vegetation: (VEGETATION_NO_3D,), scenario_terrain: (TERRAIN_NO_3D,), scenario_ride: (RIDE_NO_3D,)}


class BackendUnavailable(Exception):
    """The game said it cannot start the backend asked for (no display, no loader, not in this build)."""


SCENARIOS: list[tuple[str, list[str], Callable[..., None]]] = [  # `editor` takes the executable and its overlay folder too: main binds them
    ("sprites", ["--stress-scene=sprites", f"--stress-count={SPRITES_COUNT}"], scenario_sprites),
    ("entities", ["--stress-scene=entities", f"--stress-count={ENTITIES_COUNT}"], scenario_entities),
    ("ui", ["--stress-scene=ui", f"--stress-count={UI_COUNT}"], scenario_ui),
    ("cube", CUBE_FLAGS, scenario_cube),
    ("physics", PHYSICS_FLAGS, scenario_physics),
    ("physics settled", [*PHYSICS_FLAGS, "--stress-physics-mode=settled"], scenario_physics_settled),
    ("physics3d", PHYSICS3D_FLAGS, scenario_physics3d),
    ("physics3d settled", [*PHYSICS3D_FLAGS, "--stress-physics-mode=settled"], scenario_physics3d_settled),
    ("cubes", CUBES_FLAGS, scenario_cubes),
    ("crowd", CROWD_FLAGS, scenario_crowd),
    ("vegetation", VEGETATION_FLAGS, scenario_vegetation),
    ("terrain", TERRAIN_FLAGS, scenario_terrain),
    ("ride", RIDE_FLAGS, scenario_ride),
    ("scenes", ["--stress-scene=sprites", f"--stress-count={SPRITES_COUNT}"], scenario_scenes),
    ("reflection", ["--stress-scene=sprites", f"--stress-count={REFLECTION_COUNT}"], scenario_reflection),
    ("rmlui", ["--stress-scene=sprites", f"--stress-count={RMLUI_COUNT}"], scenario_rmlui),
    ("editor", editor_flags(SPRITES_COUNT, editor=True), scenario_editor),
]


def play(
    exe: Path, flags: list[str], scenario: Callable[[BagiControlClient], None], port: int, tolerated: tuple[str, ...] = (), headless: bool = True, said_once: tuple[str, ...] = ()
) -> None:
    """One fresh game: the scenario, `quit`, a clean exit and a log with no problems (a line with one of the `tolerated` texts is not one) that holds each of the `said_once` texts in exactly one line. Raises SmokeFailure (PortTaken text in the message when the port was lost) and BackendUnavailable (the game logged that the backend of `flags` cannot start)."""
    process = AppProcess(build_app_command(exe, port, headless=headless, manual_clock=True, extra=flags), cwd=exe.parent)
    try:
        process.start()
        try:
            try:
                client = process.connect(port, STATUS_STARTUP_TIMEOUT)
            except AppLaunchError as error:
                if BACKEND_UNAVAILABLE_MARKER in str(error):
                    raise BackendUnavailable(next(line for line in str(error).splitlines() if BACKEND_UNAVAILABLE_MARKER in line)) from error
                raise
            try:
                scenario(client)
                client.call("quit")
            finally:
                try:
                    client.close()
                except (OSError, ConnectionClosed):
                    pass
            code = process.stop(SHUTDOWN_TIMEOUT)
            check(code == 0, process.exit_report("the game"))
            problems = [line for line in process.log_problems() if not any(text in line for text in tolerated)]
            check(not problems, "the game's log has problems:\n" + "\n".join(problems))
            log_lines = process.log_path.read_text(errors="replace").splitlines()
            for text in said_once:
                count = sum(text in line for line in log_lines)
                check(count == 1, f"the game's log holds '{text}' in {count} lines, not one")
        except (SmokeFailure, ControlError, ConnectionClosed, AppLaunchError, OSError, KeyError) as error:
            raise SmokeFailure(f"{type(error).__name__}: {error}\n--- game log (tail) ---\n{process.log_tail()}") from error
    finally:
        process.stop(0)


def play_with_retry(
    exe: Path, flags: list[str], scenario: Callable[[BagiControlClient], None], port: int, name: str, tolerated: tuple[str, ...] = (), headless: bool = True, said_once: tuple[str, ...] = ()
) -> None:
    """play() on `port` (0: a free one); once more on another port when the game says that port was taken (free_port hands it back before the bind)."""
    try:
        play(exe, flags, scenario, port or free_port(), tolerated, headless, said_once)
    except SmokeFailure as error:
        if port or PORT_TAKEN_MARKER not in str(error):
            raise
        print(f"{name}: the port was taken by another process; retrying once on another port", flush=True)
        play(exe, flags, scenario, free_port(), tolerated, headless, said_once)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", type=Path, help="the BagiStress executable (or --preset)")
    parser.add_argument("--preset", help="the CMake preset that built it: the executable is build/<preset>/bin/BagiStress")
    parser.add_argument("--port", type=int, default=0, help="control port (default: a free one for every run)")
    parser.add_argument("--part", choices=[HEADLESS_PART, *GPU_BACKENDS], help="run only this part (default: all)")
    args = parser.parse_args()
    if (args.exe is None) == (args.preset is None):
        parser.error("give the executable either as --exe or as --preset")
    exe = args.exe or preset_executable(args.preset, "BagiStress", ENGINE_DIR)
    if not exe.is_file():
        print(f"SKIPPED: {exe} does not exist")
        return EXIT_SKIPPED
    exe = exe.resolve()
    if args.part in (None, HEADLESS_PART) and not run_headless(exe, args.port):
        return EXIT_FAILED
    ran = 0
    for name, backend, scene_flags, scenario in GPU_SCENARIOS:
        if args.part not in (None, backend):
            continue
        print(f"{name}: running", flush=True)
        flags = [*scene_flags, "--hidden-window", f"--backend={backend}"]
        is_editor = scenario is scenario_gpu_editor
        try:
            with editor_directory() if is_editor else contextlib.nullcontext():
                play_with_retry(exe, flags, scenario, args.port, name, (NO_EDITOR_WARNING,) if is_editor else (), headless=False)
            ran += 1
        except BackendUnavailable as error:
            print(f"SKIPPED ({name}): {error}")
        except SmokeFailure as error:
            print(f"FAILED ({name}): {error}")
            return EXIT_FAILED
    if args.part in GPU_BACKENDS and not ran:
        print(f"{UNAVAILABLE_SKIP}: the {args.part} backend")
        return EXIT_SKIPPED
    print("PASSED")
    return EXIT_PASSED


def run_headless(exe: Path, port: int) -> bool:
    """The headless scenarios and the editor cycle; False after printing the first failure."""
    for name, flags, scenario in SCENARIOS:
        print(f"{name}: running", flush=True)
        is_editor = scenario is scenario_editor
        try:
            with contextlib.ExitStack() as stack:
                if is_editor:
                    stack.enter_context(editor_directory())
                    overlay = stack.enter_context(temporary_folder())
                    flags = [*flags, f"{CONTENT_OVERLAY_FLAG}{overlay}"]
                    scenario = functools.partial(scenario, exe=exe, overlay=overlay)
                tolerated = (NO_EDITOR_WARNING,) if is_editor else ()
                play_with_retry(exe, flags, scenario, port, name, tolerated, said_once=NO_3D_LINES.get(scenario, ()))
        except SmokeFailure as error:
            print(f"FAILED ({name}): {error}")
            return False
    print("editor cycle: running", flush=True)
    try:
        scenario_editor_cycle(exe)
    except SmokeFailure as error:
        print(f"FAILED (editor cycle): {error}")
        return False
    return True


if __name__ == "__main__":
    sys.exit(main())
