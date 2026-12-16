#!/usr/bin/env python3
"""Runs the physics of BagiDemo from Python: what docs/guide/physics.md shows, run by ctest as BagiDemoGuideScript.physics.

    python3 docs/guide/scripts/physics.py [path of BagiDemo] [--cleanup]

It pours the objects of the 2D scene and of the 3D scene with the button, presses the 3D field with the control API, pauses and steps the world, and
plays the example folder of the page (docs/guide/examples/physics/) over the demo. The folder it makes for that example is removed by --cleanup (what ctest
passes to every script) after a pass, so a failed run leaves it to look at.

Exit code: 0 every claim held, 1 one did not (an assert), 77 the game is not built (ctest reads it as skipped).
Standard library only; Python 3.10 or later.
"""

import shutil
import sys
import tempfile
from pathlib import Path

ENGINE_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE_ROOT / "tools" / "control"))

from bagi_session import GameSession  # noqa: E402

DEFAULT_GAME = "build/macos-debug/bin/BagiDemo"
EXIT_SKIPPED = 77
CLEANUP_FLAG = "--cleanup"
FRAME_SECONDS = 1 / 60
FRAMES_OF_A_PORTION = 12 * 6 + 4  # twelve objects, one every six steps, and a few steps to see the last
FRAMES_TO_SETTLE = 8 * 60

FIELD_3D = "PhysicsField3D"
PORTION_3D = "Physics3DPortion"
SCENE_BODIES_3D = 16  # the terrain, four walls, the gallows and the ten parts of its figure
PORTION_3D_SIZE = 12
FIELD_2D = "PhysicsField"
PORTION_2D = "PhysicsPortion"
SMALL_WINDOW = "320x180"
EXAMPLE = ENGINE_ROOT / "docs" / "guide" / "examples" / "physics"
MODELS = ["demo_crystal.glb", "demo_terrain.glb"]
# A headless game has no 3D renderer, so a scene with a model says so once
NO_3D = "cannot draw in 3D"


def objects_of(session: GameSession, field: str, prefix: str) -> list[dict]:
    """The nodes the field poured, oldest first: `scene_tree` gives each an id that stays with it, since several share a name."""
    nodes = session.call("scene_tree", {"node": field})["nodes"]
    return [node for node in nodes if node["path"].count("/") == field.count("/") + 1 and node["name"].startswith(prefix)]


def position_of(session: GameSession, node: dict) -> dict:
    return session.call("scene_get", {"node": node["id"], "component": "TransformComponent"})["fields"]


def check_log(session: GameSession, allowed_text: str | None) -> None:
    session.quit()  # the game's stdout is block-buffered: a Warning is in its log for sure only after it has exited
    problems = [line for line in session.log_problems() if allowed_text is None or allowed_text not in line]
    print("log problems:", problems)
    assert problems == []


def pour_in_3d(exe: Path) -> None:
    session = GameSession()
    try:
        session.launch(exe=str(exe), extra=["--physics3d"])
        session.step(2, FRAME_SECONDS)
        assert session.call("physics_pause", {"paused": True})["bodies"] == SCENE_BODIES_3D
        session.call("physics_pause", {"paused": False})

        press = session.call("ui_click", {"name": PORTION_3D})
        print("button:", press["action"], press["takenBy"])
        assert (press["action"], press["takenBy"]) == ("DemoPhysics3DPortion", "element")
        session.step(FRAMES_OF_A_PORTION, FRAME_SECONDS)
        objects = objects_of(session, FIELD_3D, "Demo")
        assert len(objects) == PORTION_3D_SIZE
        first = position_of(session, objects[0])["y"]

        session.step(FRAMES_TO_SETTLE, FRAME_SECONDS)
        report = session.call("physics_pause", {"paused": True})
        print("world:", report)
        assert report["built"] and report["paused"]
        assert report["bodies"] == SCENE_BODIES_3D + PORTION_3D_SIZE
        assert report["contacts"] > 0
        for node in objects:
            height = position_of(session, node)["y"]
            assert 0.0 < height < 3.0, f"{node['name']} is at {height}, not on the terrain"
        assert position_of(session, objects[0])["y"] < first

        stepped = session.call("physics_step")
        assert stepped["steps"] == report["steps"] + 1
        session.call("physics_pause", {"paused": False})

        # A press on the field is a click of the pointer: it pours one more portion where the camera's ray meets the ground
        taken = session.call("scene_click", {"node": FIELD_3D})
        print("press:", taken["takenBy"])
        assert taken["takenBy"] == "node"
        session.step(FRAMES_OF_A_PORTION, FRAME_SECONDS)
        assert len(objects_of(session, FIELD_3D, "Demo")) == 2 * PORTION_3D_SIZE
        check_log(session, NO_3D)
    finally:
        session.close()


def pour_in_2d(exe: Path) -> None:
    session = GameSession()
    try:
        # A small window: the 2D scene draws on the CPU here, and the cost of a frame is its pixels
        session.launch(exe=str(exe), extra=["--physics"], window=SMALL_WINDOW)
        session.step(2, FRAME_SECONDS)
        before = session.call("physics_pause", {"paused": True})
        session.call("physics_pause", {"paused": False})

        press = session.call("ui_click", {"name": PORTION_2D})
        assert (press["action"], press["takenBy"]) == ("DemoPhysicsPortion", "element")
        session.step(FRAMES_OF_A_PORTION, FRAME_SECONDS)
        balls = objects_of(session, FIELD_2D, "DemoBall")
        assert balls
        first = position_of(session, balls[0])["y"]

        session.step(FRAMES_TO_SETTLE, FRAME_SECONDS)
        report = session.call("physics_pause", {"paused": True})
        print("world:", report)
        assert report["built"] and report["bodies"] == before["bodies"] + len(balls)
        assert position_of(session, balls[0])["y"] > first, "the ball did not fall (the 2D field has +Y down)"
        check_log(session, None)
    finally:
        session.close()


def play_the_example(exe: Path, cleanup: bool) -> None:
    """The folder of the page, laid out as the page says, and what the page says happens to its crystal and ball."""
    folder = Path(tempfile.mkdtemp(prefix="bagi-physics-"))
    session = GameSession()
    try:
        shutil.copytree(EXAMPLE / "config", folder / "config")
        (folder / "assets" / "models").mkdir(parents=True)
        for model in MODELS:
            shutil.copy(ENGINE_ROOT / "tools" / "demo" / "assets" / "models" / model, folder / "assets" / "models" / model)

        session.launch(exe=str(exe), extra=["--catalog"], content_overlay=str(folder))
        session.step(2, FRAME_SECONDS)
        ball = {"id": session.call("scene_get", {"node": "Ball", "component": "TransformComponent"})["id"]}
        crystal = {"id": session.call("scene_get", {"node": "Crystal", "component": "TransformComponent"})["id"]}
        start = position_of(session, ball)

        session.step(2 * 60, FRAME_SECONDS)
        rolled = position_of(session, ball)
        print("ball:", start["z"], "->", rolled["z"])
        assert rolled["z"] > start["z"] + 1.5, "the ball did not roll down the ramp"
        session.step(3 * 60, FRAME_SECONDS)
        height = position_of(session, crystal)["y"]
        print("crystal:", height)
        assert 0.2 < height < 1.0, "the crystal is not lying on the terrain"
        assert session.call("physics_pause", {"paused": True})["bodies"] == 3
        check_log(session, NO_3D)
    finally:
        session.close()
        if cleanup:
            shutil.rmtree(folder, ignore_errors=True)
        else:
            print("kept:", folder)


def main() -> int:
    arguments = [argument for argument in sys.argv[1:] if argument != CLEANUP_FLAG]
    exe = Path(arguments[0] if arguments else ENGINE_ROOT / DEFAULT_GAME)
    if not exe.is_file():
        print(f"skipped: no game at {exe.name}")
        return EXIT_SKIPPED
    pour_in_2d(exe)
    pour_in_3d(exe)
    play_the_example(exe, CLEANUP_FLAG in sys.argv[1:])
    return 0


if __name__ == "__main__":
    sys.exit(main())
