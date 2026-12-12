"""Control smoke test of BagiDemo (the ctest entry BagiDemoControlSmoke, `be_add_game_control_tests`).

The scenarios of tools/control/tests/smoke.py and one of the demo's own on the manual clock: the dropdown switches to the board scene, `perform_action`
switches back, the physics debug draw goes on and off, the physics is paused and resumed, and none of it leaves a Warning or Error in the log. A second
scenario shows every stress scene the build lists in `get_state.scenes` (the dropdown and `switch_scene`; `StressRmlUi` only where the RmlUi host is built), sets
its object count where it has one and reads it back, and then goes back to `DemoScene`. Its log holds no Warning or Error but the by-design errors of a renderer with
no 3D: when headless, each line of NO_3D_ERRORS exactly once (they are logged once per process however often the scene shows), with `--window` a GPU
may draw the scenes, so each is allowed up to once. Exit codes as smoke.py: 0 passed, 1 failed, 77 skipped (the executable is not built).
A third scenario shows the 3D physics scene, pours with its button, and pauses and steps its world; its log holds the by-design 3D error and nothing else.
"""

import os
import sys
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
PHYSICS_3D_SCENE = "DemoPhysics3D"
PHYSICS_3D_BUTTON = "Physics3DPortion"  # pours a portion in the 3D physics scene
PHYSICS_3D_SCENE_BODIES = 16  # what the scene starts with: the terrain, four walls, the gallows, its figure
BOARD_BUTTON = "BoardStep"  # an element only the board scene has
DEMO_BUTTON = "Burst"  # and one only the demo scene has
STRESS_PREFIX = "Stress"
STRESS_SCENES_2D = ["StressSprites", "StressEntities", "StressUi", "StressPhysics"]
STRESS_SCENES_3D = ["StressCube", "StressCubes", "StressCrowd", "StressPhysics3D"]
UNCOUNTED_SCENE = "StressCube"  # shows one cube: its panel is hidden, the state has no count, there is no set_count
STRESS_PLATE = "StressPlate"  # the plate of the panel, which holds the count slider
STRESS_PANEL = "StressCount"  # the slider of the count every other stress scene has
# What a renderer with no 3D logs when a 3D scene shows (tools/stress/tests/stress_smoke.py: CUBE_NO_3D, CUBES_NO_3D, CROWD_NO_3D)
NO_3D_ERRORS = [
    "Scene 'StressCube': cannot draw in 3D",
    "StressCubesComponent: cannot draw in 3D",
    "Scene 'StressCrowd': cannot draw in 3D",
    "Scene 'StressPhysics3D': cannot draw in 3D",  # its `meshes` are set in the demo's copy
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
    # The 3D world draws no debug shapes yet: the switch is the process's and it answers as in 2D
    for enabled in (True, False):
        answer = client.call("physics_debug_draw", {"enabled": enabled})
        check(answer["enabled"] is enabled, f"physics_debug_draw answered {answer} to enabled={enabled}")
        client.call("step")
    client.call("physics_pause", {"paused": False})

    client.call("perform_action", {"type": "switch_scene", "scene": DEMO_SCENE})
    client.call("step", {"frames": 2})
    check_shown(client, DEMO_SCENE, DEMO_BUTTON)
    lines = [line["message"] for line in client.call("log_since", {"mark": mark})["lines"]]
    unexpected = [line for line in lines if "Scene 'DemoPhysics3D': cannot draw in 3D" not in line]
    check(not unexpected, f"the 3D physics scene logged: {unexpected}")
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

    lines = [line["message"] for line in client.call("log_since", {"mark": mark})["lines"]]
    unexpected = [line for line in lines if not any(expected in line for expected in NO_3D_ERRORS)]
    check(not unexpected, f"the stress scenes logged: {unexpected}")
    for expected in NO_3D_ERRORS:
        count = sum(expected in line for line in lines)
        check(count <= 1 and (count == 1 or not headless), f"expected the by-design line '{expected}' {'once' if headless else 'at most once'}, the log has it {count} times: {lines}")


if __name__ == "__main__":
    sys.exit(run_smoke(__doc__, [*SCENARIOS, ("scene switch", ["--manual-clock"], check_scene_switch),
                                     ("physics 3d scene", ["--manual-clock"], check_physics_3d_scene),
                                     ("stress scenes", ["--manual-clock"], check_stress_scenes)]))
