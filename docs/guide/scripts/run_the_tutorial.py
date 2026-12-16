#!/usr/bin/env python3
"""Plays the tour of BagiDemo through the control API: what docs/guide/tutorial.md shows, run by ctest as BagiDemoGuideScript.run_the_tutorial.

    python3 docs/guide/scripts/run_the_tutorial.py [path of BagiDemo] [--cleanup]

It writes no file, so --cleanup (what ctest passes to every script) has nothing to remove.
Exit code: 0 every claim held, 1 one did not (an assert), 77 the game is not built (ctest reads it as skipped).
Standard library only; Python 3.10 or later.
"""

import sys
from pathlib import Path

ENGINE_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE_ROOT / "tools" / "control"))

from bagi_control_client import ControlError  # noqa: E402
from bagi_session import GameSession  # noqa: E402

DEFAULT_GAME = "build/macos-debug/bin/BagiDemo"
EXIT_SKIPPED = 77
CLEANUP_FLAG = "--cleanup"
FRAME_SECONDS = 1 / 60
SETTLE_FRAMES = 2  # one applies what a press asked and ends the step, the next shows the step that follows
TOUR = "demoTour"
STEPS = ["welcome", "burst", "gem", "fountain", "animate", "bye"]
ADVANCED_STEP = "gem"  # passed over with tutorial_advance, as a QA run does with a step it cannot play
NEXT_BUTTON = "TutorialNext"
OUTSIDE_TARGET = {"burst": "Animate", "animate": "Burst"}  # for a step that takes its target only: a control of the panel that is not it


def settle(session: GameSession) -> dict:
    session.step(SETTLE_FRAMES, FRAME_SECONDS)
    return session.call("tutorial_state")


def follow(session: GameSession, state: dict) -> None:
    """Does what the active step asks of a player."""
    step = state["step"]
    if state["input"] == "target":
        press = session.call("ui_click", {"name": OUTSIDE_TARGET[step]})
        print("  a press on", OUTSIDE_TARGET[step], "is taken by:", press["takenBy"])
        assert press["takenBy"] == "target"
        assert settle(session)["step"] == step
        target = state["target"]
        session.call("click_at", {"x": target["x"] + target["w"] / 2, "y": target["y"] + target["h"] / 2})
    elif step == ADVANCED_STEP:
        session.call("tutorial_advance")
    else:
        assert state["confirm"]
        session.call("ui_click", {"name": NEXT_BUTTON})


def record_state(state: dict) -> str:
    return next(tutorial["state"] for tutorial in state["tutorials"] if tutorial["id"] == TOUR)


def main() -> int:
    arguments = [argument for argument in sys.argv[1:] if argument != CLEANUP_FLAG]
    exe = Path(arguments[0] if arguments else ENGINE_ROOT / DEFAULT_GAME)
    if not exe.is_file():
        print(f"skipped: no game at {exe.name}")
        return EXIT_SKIPPED

    session = GameSession()
    try:
        session.launch(exe=str(exe), extra=["--catalog"])
        session.call("tutorial_start", {"id": TOUR, "replay": True})
        state = settle(session)
        seen = []
        while state["phase"] == "active":
            seen.append(state["step"])
            assert len(seen) <= len(STEPS), f"the tour does not end: {seen}"
            print(f"step {state['step']}: {state['text']}")
            follow(session, state)
            state = settle(session)
        assert seen == STEPS, seen
        assert (state["phase"], record_state(state)) == ("idle", "completed"), state
        print("the tour is", record_state(state))

        try:
            session.call("tutorial_start", {"id": TOUR})
            raise AssertionError("a finished tutorial started without a replay")
        except ControlError as error:
            print("refused:", error.code)
            assert error.code == "tutorial_finished"

        session.call("tutorial_start", {"id": TOUR, "replay": True})
        assert settle(session)["step"] == STEPS[0]
        skipped = session.call("tutorial_skip")
        print("after a skip the tour is", record_state(skipped))
        assert (skipped["phase"], record_state(skipped)) == ("idle", "skipped"), skipped

        session.quit()  # the game's stdout is block-buffered: a Warning is in its log for sure only after it has exited
        problems = session.log_problems()
        print("log problems:", problems)
        assert problems == []
    finally:
        session.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
