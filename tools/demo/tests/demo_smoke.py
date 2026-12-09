"""Control smoke test of BagiDemo (the ctest entry BagiDemoControlSmoke, `be_add_game_control_tests`).

The scenarios of tools/control/tests/smoke.py and one of the demo's own on the manual clock: the dropdown switches to the board scene, `perform_action`
switches back, the physics debug draw goes on and off, the physics is paused and resumed, and none of it leaves a Warning or Error in the log. A second
scenario shows each 2D stress scene (the dropdown and `switch_scene`), sets its object count and reads it back. Exit codes as smoke.py: 0 passed, 1 failed, 77 skipped (the executable is not built).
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
BOARD_BUTTON = "BoardStep"  # an element only the board scene has
DEMO_BUTTON = "Burst"  # and one only the demo scene has
STRESS_SCENES = ["StressSprites", "StressEntities", "StressUi", "StressPhysics"]
STRESS_PANEL = "StressCount"  # the slider of the count every stress scene has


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


def check_stress_scenes(client: BagiControlClient, headless: bool) -> None:
    """Each 2D stress scene is shown by the dropdown and by `switch_scene`, takes a count and reads it back; nothing is logged (the 3D scenes are not here)."""
    mark = client.call("log_mark")["mark"]
    client.call("step", {"frames": 2})
    for scene in STRESS_SCENES:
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
            check_shown(client, scene, STRESS_PANEL)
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
    check(not log["lines"] and not log["dropped"], f"the stress scenes logged: {log['lines']}")


if __name__ == "__main__":
    sys.exit(run_smoke(__doc__, [*SCENARIOS, ("scene switch", ["--manual-clock"], check_scene_switch),
                                     ("stress scenes", ["--manual-clock"], check_stress_scenes)]))
