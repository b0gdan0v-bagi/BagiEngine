#!/usr/bin/env python3
"""Smoke test of frames on demand over a real program: a headless BagiStress on the real clock, with `--frames=` on the command line.

    python tools/control/tests/frames_smoke.py --exe build/macos-debug/bin/BagiStress

On demand, a scene nobody touches settles: frames and game time all but stop, and no frame time holds the sleep. A paused program that sleeps still
answers `step` and `screenshot`. With `--frames=always` the frames go on, and a bad value of the flag does not start. Neither good run may log a
warning or an error. Exit code: 0 passed, 1 failed, 77 skipped (no executable).
"""

import argparse
import sys
import time
from pathlib import Path
from typing import Callable

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from bagi_control_client import BagiControlClient, ConnectionClosed, ControlError  # noqa: E402
from game_process import DEFAULT_STARTUP_TIMEOUT, PORT_TAKEN_MARKER, GameLaunchError, GameProcess, build_game_command, free_port  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, SmokeFailure, check, check_screenshot_basics  # noqa: E402

SCENE_FLAGS = ["--game", "--stress-scene=ui", "--stress-count=6"]  # a canvas that changes only when somebody acts on it
ON_DEMAND = "--frames=on-demand"
ALWAYS = "--frames=always"
BAD_FLAG = "--frames=sometimes"
REFUSAL = "Frame pacing:"

# The limits are generous: ctest runs several tests at a time
SETTLE_TIMEOUT = 60.0
SETTLE_PROBE_SECONDS = 1.0
QUIET_SECONDS = 4.0
QUIET_FRAMES = 30  # the requests that read the frame count run a few frames themselves; a loop that never sleeps runs far more
QUIET_GAME_SECONDS = 1.0
RECENT_FRAMES = 16  # of `frame_stats`: reaches back over the requests to the first frame after the quiet time
SLEEP_SECONDS = 1.5  # without a request, for the loop to be asleep when the next one comes
STEP_FRAMES = 3
STEP_SECONDS = 0.1
CLOCK_TOLERANCE = 1e-3
RUNNING_SECONDS = 2.0
RUNNING_FRAMES = 30
RUNNING_GAME_SECONDS = 0.5
SHUTDOWN_TIMEOUT = 30.0
EXIT_TIMEOUT = 60.0
POLL_SECONDS = 0.1
MILLISECONDS = 1000.0


def advance_over(client: BagiControlClient, seconds: float) -> tuple[int, float]:
    """The frames and the game seconds that pass while no request is sent for `seconds`."""
    before = client.call("status")
    time.sleep(seconds)
    after = client.call("status")
    return after["frame"] - before["frame"], after["totalTime"] - before["totalTime"]


def wait_until_settled(client: BagiControlClient) -> None:
    deadline = time.monotonic() + SETTLE_TIMEOUT
    while True:
        frames, _ = advance_over(client, SETTLE_PROBE_SECONDS)
        if frames <= QUIET_FRAMES:
            return
        check(time.monotonic() < deadline, f"the program did not come to rest in {SETTLE_TIMEOUT} s: {frames} frames in {SETTLE_PROBE_SECONDS} s")


def on_demand(client: BagiControlClient) -> None:
    wait_until_settled(client)
    frames, seconds = advance_over(client, QUIET_SECONDS)
    check(frames <= QUIET_FRAMES, f"{frames} frames in {QUIET_SECONDS} quiet seconds")
    check(seconds <= QUIET_GAME_SECONDS, f"game time moved {seconds} s in {QUIET_SECONDS} quiet seconds")
    longest = max(frame["frameMs"] for frame in client.call("frame_stats", {"frames": RECENT_FRAMES})["frames"])
    check(longest < QUIET_SECONDS * MILLISECONDS / 2, f"a frame time of {longest} ms holds the sleep")

    client.call("pause")
    time.sleep(SLEEP_SECONDS)
    paused_at = client.call("status")["totalTime"]
    time.sleep(SLEEP_SECONDS)
    stepped = client.call("step", {"frames": STEP_FRAMES, "dt": STEP_SECONDS})["totalTime"]
    check(abs(stepped - paused_at - STEP_FRAMES * STEP_SECONDS) < CLOCK_TOLERANCE, f"a step of a sleeping paused program went from {paused_at} to {stepped} s")
    time.sleep(SLEEP_SECONDS)
    check_screenshot_basics(client)
    client.call("resume")


def always(client: BagiControlClient) -> None:
    frames, seconds = advance_over(client, RUNNING_SECONDS)
    check(frames >= RUNNING_FRAMES, f"only {frames} frames in {RUNNING_SECONDS} s")
    check(seconds >= RUNNING_GAME_SECONDS, f"game time moved only {seconds} s in {RUNNING_SECONDS} s")


def launch(exe: Path, port: int, flag: str) -> GameProcess:
    return GameProcess(build_game_command(exe, port, headless=True, manual_clock=False, extra=[*SCENE_FLAGS, flag]), cwd=exe.parent)


def play(exe: Path, flag: str, scenario: Callable[[BagiControlClient], None]) -> None:
    """One fresh program: the scenario, `quit`, a clean exit and a log with no problems."""
    with launch(exe, port := free_port(), flag) as process:
        try:
            client = process.connect(port, DEFAULT_STARTUP_TIMEOUT)
            try:
                scenario(client)
                client.call("quit")
            finally:
                client.close()
            code = process.stop(SHUTDOWN_TIMEOUT)
            check(code == 0, f"the program exited with code {code} after quit")
            problems = process.log_problems()
            check(not problems, "the log has problems:\n" + "\n".join(problems))
        except (SmokeFailure, ControlError, ConnectionClosed, GameLaunchError, OSError, KeyError) as error:
            raise SmokeFailure(f"{flag}: {error!r}\n--- game log (tail) ---\n{process.log_tail()}") from error


def refuses_to_start(exe: Path) -> None:
    with launch(exe, free_port(), BAD_FLAG) as process:
        deadline = time.monotonic() + EXIT_TIMEOUT
        while process.exit_code is None and time.monotonic() < deadline:
            time.sleep(POLL_SECONDS)
        code = process.exit_code
        process.stop(0)
        check(code is not None and code != 0, f"{BAD_FLAG}: the program started (exit code {code})\n--- game log (tail) ---\n{process.log_tail()}")
        check(REFUSAL in "\n".join(process.log_problems()), f"{BAD_FLAG}: the log does not say why\n--- game log (tail) ---\n{process.log_tail()}")


def run(exe: Path) -> None:
    for flag, scenario in ((ON_DEMAND, on_demand), (ALWAYS, always)):
        try:
            play(exe, flag, scenario)
        except SmokeFailure as error:
            # free_port gives the port back before the program binds it
            if PORT_TAKEN_MARKER not in str(error):
                raise
            print("frames: the port was taken by another process; retrying once", flush=True)
            play(exe, flag, scenario)
        print(f"frames: {flag} passed", flush=True)
    refuses_to_start(exe)
    print(f"frames: {BAD_FLAG} is refused", flush=True)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--exe", type=Path, required=True, help="the built BagiStress")
    arguments = parser.parse_args(argv)
    exe = arguments.exe.resolve()
    if not exe.is_file():
        print(f"frames: SKIPPED, there is no executable at {exe}")
        return EXIT_SKIPPED
    try:
        run(exe)
    except (SmokeFailure, GameLaunchError, OSError) as error:
        print(f"frames: FAILED: {error}")
        return EXIT_FAILED
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
