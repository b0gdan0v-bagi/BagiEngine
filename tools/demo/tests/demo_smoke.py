"""Control smoke test of BagiDemo (the ctest entry BagiDemoControlSmoke, `be_add_app_control_tests`).

The scenarios of tools/control/tests/smoke.py and one of the demo's own on the manual clock: the dropdown switches to the board scene, `perform_action`
switches back, the physics debug draw goes on and off, the physics is paused and resumed, and none of it leaves a Warning or Error in the log. A second
scenario shows every stress scene the build lists in `get_state.scenes` (the dropdown and `switch_scene`; `StressRmlUi` only where the RmlUi host is built), sets
its object count where it has one and reads it back, and then goes back to `DemoScene`. Its log holds no Warning or Error but the by-design errors of a renderer with
no 3D: when headless, each line of NO_3D_ERRORS exactly once (they are logged once per process however often the scene shows), with `--window` a GPU
may draw the scenes, so each is allowed up to once. Exit codes as smoke.py: 0 passed, 1 failed, 77 skipped (the executable is not built).
A third scenario shows the 3D physics scene, pours with its button, and pauses and steps its world; its log holds the by-design 3D error and nothing else. The scenario of the
showcase starts with no flag, which is the first launch: it opens on that scene, and its log holds the same line. The other scenarios start with `--catalog`, on `DemoScene`.
The meadow scenario shows `DemoMeadow` and clicks a slider of its panel; its log holds the by-design 3D error alone.
The script scenario plays the gem's Luau script over a content overlay: it runs, a Burst moves its node, `script_reload` takes a changed file with the state
kept, and a broken one leaves the old code running with its error.
"""

import os
import shutil
import sys
import tempfile
from pathlib import Path

ENGINE_DIR = Path(os.environ["BAGI_ENGINE_DIR"]) if "BAGI_ENGINE_DIR" in os.environ else Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE_DIR / "tools" / "control"))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "control" / "tests"))

from bagi_control_client import BagiControlClient  # noqa: E402
from smoke import SCENARIOS, check, check_state_push, expect_error, find_ui_element, run_smoke  # noqa: E402

DEMO_SCENE = "DemoScene"
BOARD_SCENE = "BoardScene"
SWITCHER = "SceneSwitcher"
SWITCH_ACTION = "DemoSwitchScene"
CATALOG_FLAG = "--catalog"  # the launch that shows DemoScene
SHOWCASE_SCENE = "DemoShowcase"
SHOWCASE_ELEMENT = SWITCHER  # the scene has no 2D but the dropdown
PHYSICS_3D_SCENE = "DemoPhysics3D"
PHYSICS_3D_BUTTON = "Physics3DPortion"  # pours a portion in the 3D physics scene
PHYSICS_3D_SCENE_BODIES = 16  # what the scene starts with: the terrain, four walls, the gallows, its figure
MEADOW_SCENE = "DemoMeadow"
MEADOW_SLIDER = "MeadowDensity"  # one of the sliders of the meadow's panel
GEM_NODE = "Sprites/Gem"
GEM_SCRIPT = "assets/scripts/demo_gem.luau"
GEM_RISE = 24  # the script's `rise`: how far a Burst moves the gem
GEM_NEW_RISE = 50  # what the scenario changes it to
BOARD_BUTTON = "BoardStep"  # an element only the board scene has
DEMO_BUTTON = "Burst"  # and one only the demo scene has
STRESS_PREFIX = "Stress"
STRESS_SCENES_2D = ["StressSprites", "StressEntities", "StressUi", "StressPhysics"]
STRESS_SCENES_3D = ["StressCube", "StressCubes", "StressCrowd", "StressPhysics3D", "StressVegetation", "StressTerrain"]
UNCOUNTED_SCENE = "StressCube"  # shows one cube: its panel is hidden, the state has no count, there is no set_count
STRESS_PLATE = "StressPlate"  # the plate of the panel, which holds the count slider
STRESS_PANEL = "StressCount"  # the slider of the count every other stress scene has
# What a renderer with no 3D logs when a 3D scene shows (tools/stress/tests/stress_smoke.py: CUBE_NO_3D, CUBES_NO_3D, CROWD_NO_3D, VEGETATION_NO_3D, TERRAIN_NO_3D)
NO_3D_ERRORS = [
    "Scene 'StressCube': cannot draw in 3D",
    "StressCubesComponent: cannot draw in 3D",
    "Scene 'StressCrowd': cannot draw in 3D",
    "Scene 'StressPhysics3D': cannot draw in 3D",  # its `meshes` are set in the demo's copy
    "Scene 'StressVegetation': cannot draw in 3D",
    "Scene 'StressTerrain': cannot draw in 3D",
]


def check_shown(client: BagiControlClient, scene: str, element: str) -> None:
    """The state names `scene`, and its screen is the one on show: `element` of it, and the dropdown with the scene chosen."""
    state = client.call("get_state")["state"]
    check(state["scene"] == scene, f"get_state says {state}, expected the scene {scene}")
    tree = client.call("ui_tree")
    check(tree["scene"] == scene and find_ui_element(tree, element) is not None, f"ui_tree does not show {element} of {scene}: {tree}")
    switcher = find_ui_element(tree, SWITCHER)
    check(switcher is not None and switcher["selectedValue"] == scene, f"the dropdown of {scene} does not have it chosen: {switcher}")


def check_physics_debug_draw(client: BagiControlClient) -> None:
    """The method is registered in a real executable; what it draws is the engine tests' business."""
    for enabled in (True, False):
        answer = client.call("physics_debug_draw", {"enabled": enabled})
        check(answer["enabled"] is enabled, f"physics_debug_draw answered {answer} to enabled={enabled}")
        client.call("step")


def check_physics_pause(client: BagiControlClient) -> None:
    """DemoScene has no physics world, so a step of the paused physics is refused as such."""
    for paused in (True, False):
        answer = client.call("physics_pause", {"paused": paused})
        check(answer["paused"] is paused and answer["built"] is False, f"physics_pause answered {answer} to paused={paused}")
        expect_error("no_world" if paused else "not_paused", lambda: client.call("physics_step"), f"physics_step with paused={paused}")
        client.call("step")


def check_scene_switch(client: BagiControlClient, headless: bool) -> None:
    mark = client.call("log_mark")["mark"]
    client.call("step", {"frames": 2})
    check_shown(client, DEMO_SCENE, DEMO_BUTTON)
    version = client.call("get_state")["version"]

    client.call("ui_click", {"name": SWITCHER})
    client.call("step")
    chosen = client.call("ui_click", {"name": BOARD_SCENE})
    check(chosen["action"] == SWITCH_ACTION and chosen["value"] == BOARD_SCENE, f"the option of the dropdown answered {chosen}")
    client.call("step")
    check_shown(client, BOARD_SCENE, BOARD_BUTTON)
    check(client.call("get_state")["version"] > version, "a choice in the dropdown did not move the state version")

    back = client.call("perform_action", {"type": "switch_scene", "scene": DEMO_SCENE})
    client.call("step")
    check_state_push(client, back)
    check_shown(client, DEMO_SCENE, DEMO_BUTTON)
    check_physics_debug_draw(client)
    check_physics_pause(client)

    log = client.call("log_since", {"mark": mark})
    check(not log["lines"] and not log["dropped"], f"the switch of scenes logged: {log['lines']}")


def check_shown_without_count(client: BagiControlClient, scene: str) -> None:
    """The scene with no count: its screen is on show but the plate of the count slider is hidden, and the state has neither `count` nor `maxCount`."""
    state = client.call("get_state")["state"]
    check(state["scene"] == scene, f"get_state says {state}, expected the scene {scene}")
    tree = client.call("ui_tree")
    plate = find_ui_element(tree, STRESS_PLATE)
    check(tree["scene"] == scene and plate is not None and plate["visible"] is False, f"the count plate of {scene} is not hidden: {plate}")
    switcher = find_ui_element(tree, SWITCHER)
    check(switcher is not None and switcher["selectedValue"] == scene, f"the dropdown of {scene} does not have it chosen: {switcher}")
    check("count" not in state and "maxCount" not in state, f"the state of {scene} has a count: {state}")


def check_physics_3d_scene(client: BagiControlClient, headless: bool) -> None:
    """The 3D physics scene: the button pours, the world is built and its pause and step answer, and the by-design error of a renderer with no 3D is the only line logged."""
    mark = client.call("log_mark")["mark"]
    client.call("step", {"frames": 2})
    client.call("perform_action", {"type": "switch_scene", "scene": PHYSICS_3D_SCENE})
    client.call("step", {"frames": 2})
    check_shown(client, PHYSICS_3D_SCENE, PHYSICS_3D_BUTTON)

    chosen = client.call("ui_click", {"name": PHYSICS_3D_BUTTON})
    check(chosen["action"] == "DemoPhysics3DPortion", f"the button answered {chosen}")
    client.call("step", {"frames": 60})
    report = client.call("physics_pause", {"paused": True})
    check(report["built"] is True and report["paused"] is True, f"physics_pause of the 3D scene answered {report}")
    check(report["bodies"] > PHYSICS_3D_SCENE_BODIES, f"the portion made no body: {report}")
    stepped = client.call("physics_step")
    check(stepped["steps"] == report["steps"] + 1, f"physics_step answered {stepped} after {report}")
    check_physics_debug_draw(client)
    client.call("physics_pause", {"paused": False})

    client.call("perform_action", {"type": "switch_scene", "scene": DEMO_SCENE})
    client.call("step", {"frames": 2})
    check_shown(client, DEMO_SCENE, DEMO_BUTTON)
    log = client.call("log_since", {"mark": mark})
    lines = [line["message"] for line in log["lines"]]
    unexpected = [line for line in lines if "Scene 'DemoPhysics3D': cannot draw in 3D" not in line]
    check(not unexpected, f"the 3D physics scene logged: {unexpected}")
    check(not log["dropped"], f"the log dropped lines of the 3D physics scene: {log['dropped']}")
    count = len(lines) - len(unexpected)
    check(count <= 1 and (count == 1 or not headless), f"expected the by-design 3D error once, the log has it {count} times: {lines}")


def check_meadow_scene(client: BagiControlClient, headless: bool) -> None:
    """The meadow: `switch_scene` shows it, a slider of its panel answers, and the by-design error of a renderer with no 3D is the only line logged."""
    mark = client.call("log_mark")["mark"]
    client.call("step", {"frames": 2})
    client.call("perform_action", {"type": "switch_scene", "scene": MEADOW_SCENE})
    client.call("step", {"frames": 2})
    check_shown(client, MEADOW_SCENE, MEADOW_SLIDER)

    chosen = client.call("ui_click", {"name": MEADOW_SLIDER})
    check(chosen["action"] == "DemoMeadowDensity", f"the slider answered {chosen}")
    client.call("step", {"frames": 2})

    client.call("perform_action", {"type": "switch_scene", "scene": DEMO_SCENE})
    client.call("step", {"frames": 2})
    check_shown(client, DEMO_SCENE, DEMO_BUTTON)
    log = client.call("log_since", {"mark": mark})
    lines = [line["message"] for line in log["lines"]]
    unexpected = [line for line in lines if f"Scene '{MEADOW_SCENE}': cannot draw in 3D" not in line]
    check(not unexpected, f"the meadow scene logged: {unexpected}")
    check(not log["dropped"], f"the log dropped lines of the meadow scene: {log['dropped']}")
    count = len(lines) - len(unexpected)
    check(count <= 1 and (count == 1 or not headless), f"expected the by-design 3D error once, the log has it {count} times: {lines}")


def check_showcase_scene(client: BagiControlClient, headless: bool) -> None:
    """The game opens on the showcase scene (no flag names another), the dropdown and `switch_scene` show it again, and its log holds the by-design 3D error of a renderer with no 3D alone."""
    client.call("step", {"frames": 30})
    state = client.call("get_state")["state"]
    check(SHOWCASE_SCENE in state["scenes"] and state["scenes"][0] == SHOWCASE_SCENE, f"get_state lists the scenes {state['scenes']}, the first one is the showcase")
    check_shown(client, SHOWCASE_SCENE, SHOWCASE_ELEMENT)
    for by_dropdown in (True, False):
        client.call("perform_action", {"type": "switch_scene", "scene": DEMO_SCENE})
        client.call("step", {"frames": 2})
        check_shown(client, DEMO_SCENE, DEMO_BUTTON)
        if by_dropdown:
            client.call("ui_click", {"name": SWITCHER})
            client.call("step")
            chosen = client.call("ui_click", {"name": SHOWCASE_SCENE})
            check(chosen["action"] == SWITCH_ACTION and chosen["value"] == SHOWCASE_SCENE, f"the option {SHOWCASE_SCENE} answered {chosen}")
        else:
            client.call("perform_action", {"type": "switch_scene", "scene": SHOWCASE_SCENE})
        client.call("step", {"frames": 30})
        check_shown(client, SHOWCASE_SCENE, SHOWCASE_ELEMENT)

    log = client.call("log_since", {"mark": 0})
    lines = [line["message"] for line in log["lines"]]
    unexpected = [line for line in lines if f"Scene '{SHOWCASE_SCENE}': cannot draw in 3D" not in line]
    check(not unexpected, f"the showcase scene logged: {unexpected}")
    check(not log["dropped"], f"the log dropped lines of the showcase scene: {log['dropped']}")
    count = len(lines) - len(unexpected)
    check(count <= 1 and (count == 1 or not headless), f"expected the by-design 3D error once, the log has it {count} times: {lines}")


def check_stress_scenes(client: BagiControlClient, headless: bool) -> None:
    """Every stress scene of `get_state.scenes` is shown by the dropdown and by `switch_scene`, takes a count where it has one and reads it back."""
    stress = [scene for scene in client.call("get_state")["state"]["scenes"] if scene.startswith(STRESS_PREFIX)]
    for scene in [*STRESS_SCENES_2D, *STRESS_SCENES_3D]:
        check(scene in stress, f"get_state lists no scene {scene}: {stress}")
    mark = client.call("log_mark")["mark"]
    client.call("step", {"frames": 2})
    for scene in stress:
        for by_dropdown in (True, False):
            if by_dropdown:
                client.call("ui_click", {"name": SWITCHER})
                client.call("step")
                chosen = client.call("ui_click", {"name": scene})
                check(chosen["action"] == SWITCH_ACTION and chosen["value"] == scene, f"the option {scene} answered {chosen}")
            else:
                client.call("perform_action", {"type": "switch_scene", "scene": DEMO_SCENE})
                client.call("step")
                client.call("perform_action", {"type": "switch_scene", "scene": scene})
            client.call("step", {"frames": 2})
            if scene == UNCOUNTED_SCENE:
                check_shown_without_count(client, scene)
            else:
                check_shown(client, scene, STRESS_PANEL)
                plate = find_ui_element(client.call("ui_tree"), STRESS_PLATE)
                check(plate is not None and plate["visible"] is True, f"the count plate of {scene} is not shown: {plate}")
        if scene != UNCOUNTED_SCENE:
            state = client.call("get_state")["state"]
            check(state["maxCount"] >= 2 and state["count"] >= 1, f"the state of {scene} has no count: {state}")
            wanted = state["count"] // 2 or 1
            answer = client.call("perform_action", {"type": "set_count", "count": wanted})
            client.call("step", {"frames": 2})
            check(answer["outcome"]["count"] == wanted, f"set_count answered {answer} to {wanted}")
            check(client.call("get_state")["state"]["count"] == wanted, f"{scene} did not keep the count {wanted}")
        client.call("perform_action", {"type": "switch_scene", "scene": DEMO_SCENE})
        client.call("step", {"frames": 2})
        check_shown(client, DEMO_SCENE, DEMO_BUTTON)

    log = client.call("log_since", {"mark": mark})
    lines = [line["message"] for line in log["lines"]]
    unexpected = [line for line in lines if not any(expected in line for expected in NO_3D_ERRORS)]
    check(not unexpected, f"the stress scenes logged: {unexpected}")
    check(not log["dropped"], f"the log dropped lines of the stress scenes: {log['dropped']}")
    for expected in NO_3D_ERRORS:
        count = sum(expected in line for line in lines)
        check(count <= 1 and (count == 1 or not headless), f"expected the by-design line '{expected}' {'once' if headless else 'at most once'}, the log has it {count} times: {lines}")


def gem_value(client: BagiControlClient, component: str, field: str) -> object:
    return client.call("scene_get", {"node": GEM_NODE, "component": component, "path": field})["value"]


def burst(client: BagiControlClient) -> None:
    client.call("ui_click", {"name": DEMO_BUTTON})
    client.call("step", {"frames": 2})


def reload_gem(client: BagiControlClient, path: Path, source: str) -> dict:
    """Writes `source` as the gem's script of the overlay, asks for a reload and answers its one row."""
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(source, encoding="utf-8")
    scripts = client.call("script_reload", {"path": GEM_SCRIPT})["scripts"]
    check(len(scripts) == 1 and scripts[0]["path"] == GEM_SCRIPT, f"script_reload answered {scripts}")
    client.call("step", {"frames": 2})
    return scripts[0]


def check_script(client: BagiControlClient, overlay: Path) -> None:
    # A retried scenario finds what the first try wrote; nothing has read it, as no frame ran yet
    shutil.rmtree(overlay / "assets" / "scripts", ignore_errors=True)
    changed = overlay / GEM_SCRIPT
    source = (Path(__file__).resolve().parents[1] / GEM_SCRIPT).read_text(encoding="utf-8")
    line = f"rise = {GEM_RISE}"
    check(line in source, f"{GEM_SCRIPT} has no line '{line}' to change")

    mark = client.call("log_mark")["mark"]
    client.call("step", {"frames": 2})
    error = gem_value(client, "ScriptComponent", "error")
    check(error == "", f"the gem's script failed: {error}")
    home = gem_value(client, "TransformComponent", "y")
    burst(client)
    check(gem_value(client, "TransformComponent", "y") == home - GEM_RISE, "a Burst did not move the gem")

    row = reload_gem(client, changed, source.replace(line, f"rise = {GEM_NEW_RISE}"))
    check(row["swapped"] is True and "error" not in row, f"script_reload of a changed script answered {row}")
    y = gem_value(client, "TransformComponent", "y")
    check(y == home - GEM_NEW_RISE, f"the new code did not take the hop over: y is {y}, home {home}")
    log = client.call("log_since", {"mark": mark})
    check(not log["lines"] and not log["dropped"], f"the script logged: {log['lines']}")

    mark = client.call("log_mark")["mark"]
    row = reload_gem(client, changed, "local Gem = {}\nfunction Gem:start(\nreturn Gem\n")
    where = f"{GEM_SCRIPT}:3: "
    check(row["swapped"] is False and where in row.get("error", ""), f"script_reload of a broken script answered {row}")
    error = gem_value(client, "ScriptComponent", "error")
    check(where in error, f"the component's error is '{error}', expected {where}")
    burst(client)
    y = gem_value(client, "TransformComponent", "y")
    check(y == home - 2 * GEM_NEW_RISE, f"the old code did not go on: y is {y}, home {home}")
    lines = [line["message"] for line in client.call("log_since", {"mark": mark})["lines"]]
    check(len(lines) == 1 and where in lines[0], f"expected the one line of the refused reload: {lines}")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="bagi-demo-script-") as overlay:
        sys.exit(run_smoke(__doc__, [*SCENARIOS, ("showcase scene", ["--manual-clock"], check_showcase_scene),
                                         ("scene switch", [CATALOG_FLAG, "--manual-clock"], check_scene_switch),
                                         ("physics 3d scene", [CATALOG_FLAG, "--manual-clock"], check_physics_3d_scene),
                                         ("meadow scene", [CATALOG_FLAG, "--manual-clock"], check_meadow_scene),
                                         ("stress scenes", [CATALOG_FLAG, "--manual-clock"], check_stress_scenes),
                                         ("script reload", [CATALOG_FLAG, "--manual-clock", f"--content-overlay={overlay}"],
                                          lambda client, headless: check_script(client, Path(overlay)))]))
