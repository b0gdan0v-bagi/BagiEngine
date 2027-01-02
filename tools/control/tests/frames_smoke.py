#!/usr/bin/env python3
"""Smoke test of frames on demand over a real program: a headless BagiStress on the real clock, with `--frames=` on the command line.

    python tools/control/tests/frames_smoke.py --exe build/macos-debug/bin/BagiStress

On demand, a scene nobody touches comes to rest: between two `status` requests only the frames those requests cause run, and the log says that the flag
reached the program. A bad value of the flag does not start. The good run may not log a warning or an error. What a sleeping loop does when something
wakes it is held by `FrameLoopTest`. A line logged by a running program is in its `engine.log` once the loop has gone round, and a clean
exit leaves `App stopped` as the last line of that file. Exit code: 0 passed, 1 failed, 77 skipped (no executable).
"""

import argparse
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from bagi_control_client import BagiControlClient, ConnectionClosed, ControlError  # noqa: E402
from app_process import DEFAULT_SHUTDOWN_TIMEOUT, DEFAULT_STARTUP_TIMEOUT, PORT_TAKEN_MARKER, AppLaunchError, AppProcess, build_app_command, free_port  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, SmokeFailure, check  # noqa: E402

SCENE_FLAGS = ["--play", "--stress-scene=ui", "--stress-count=6"]  # a canvas that changes only when somebody acts on it
ON_DEMAND = "--frames=on-demand"
BAD_FLAG = "--frames=sometimes"
REFUSAL = "Frame pacing:"
ON_DEMAND_LINE = "Frame pacing: on demand"
STOPPED_LINE = "App stopped"
CONNECTED_LINE = "a client connected"  # the last line the good run logs before `quit`

SETTLE_TIMEOUT = 60.0  # ends a hung program only
SETTLE_PROBE_SECONDS = 1.0
# What two `status` requests and one wake of the longest sleep can cause (`FrameDemand`); a loop that never sleeps runs far more
QUIET_FRAMES = 8
EXIT_TIMEOUT = 60.0
POLL_SECONDS = 0.1


def frames_over(client: BagiControlClient, seconds: float) -> int:
    """The frames that run while no request is sent for `seconds`."""
    before = client.call("status")["frame"]
    time.sleep(seconds)
    return client.call("status")["frame"] - before


def wait_until_settled(client: BagiControlClient) -> None:
    deadline = time.monotonic() + SETTLE_TIMEOUT
    while (frames := frames_over(client, SETTLE_PROBE_SECONDS)) > QUIET_FRAMES:
        check(time.monotonic() < deadline, f"the program did not come to rest in {SETTLE_TIMEOUT} s: {frames} frames in {SETTLE_PROBE_SECONDS} s")


def launch(exe: Path, port: int, flag: str, cwd: Path) -> AppProcess:
    return AppProcess(build_app_command(exe, port, headless=True, manual_clock=False, extra=[*SCENE_FLAGS, flag]), cwd=cwd)


def play(exe: Path) -> None:
    """One fresh program on demand: it comes to rest, its `engine.log` is up to date, `quit`, a clean exit, a whole `engine.log` and no problems in the log."""
    # A working folder of its own: `engine.log` lands there, not in bin/, which every program started there truncates
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
        with launch(exe, port := free_port(), ON_DEMAND, Path(folder)) as process:
            try:
                client = process.connect(port, DEFAULT_STARTUP_TIMEOUT)
                try:
                    wait_until_settled(client)
                    written = (Path(folder) / "engine.log").read_text(errors="replace")
                    check(CONNECTED_LINE in written, f"engine.log of the running program has no line '{CONNECTED_LINE}'")
                    client.call("quit")
                finally:
                    client.close()
                code = process.stop(DEFAULT_SHUTDOWN_TIMEOUT)
                check(code == 0, process.exit_report("the program"))
                last = (Path(folder) / "engine.log").read_text(errors="replace").rstrip("\n").rsplit("\n", 1)[-1]
                check(last.endswith(f"] {STOPPED_LINE}"), f"engine.log of the program that exited does not end with '{STOPPED_LINE}': {last!r}")
                problems = process.log_problems()
                check(not problems, "the log has problems:\n" + "\n".join(problems))
                check(ON_DEMAND_LINE in process.log_path.read_text(errors="replace"), f"the log has no line '{ON_DEMAND_LINE}'")
            except (SmokeFailure, ControlError, ConnectionClosed, AppLaunchError, OSError, KeyError) as error:
                raise SmokeFailure(f"{ON_DEMAND}: {error!r}\n--- game log (tail) ---\n{process.log_tail()}") from error


def refuses_to_start(exe: Path) -> None:
    with launch(exe, free_port(), BAD_FLAG, exe.parent) as process:
        deadline = time.monotonic() + EXIT_TIMEOUT
        while process.exit_code is None and time.monotonic() < deadline:
            time.sleep(POLL_SECONDS)
        code = process.exit_code
        process.stop(0)
        check(code is not None and code != 0, f"{BAD_FLAG}: the program started (exit code {code})\n--- game log (tail) ---\n{process.log_tail()}")
        check(REFUSAL in "\n".join(process.log_problems()), f"{BAD_FLAG}: the log does not say why\n--- game log (tail) ---\n{process.log_tail()}")


def run(exe: Path) -> None:
    try:
        play(exe)
    except SmokeFailure as error:
        # free_port gives the port back before the program binds it
        if PORT_TAKEN_MARKER not in str(error):
            raise
        print("frames: the port was taken by another process; retrying once", flush=True)
        play(exe)
    print(f"frames: {ON_DEMAND} passed", flush=True)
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
    except (SmokeFailure, AppLaunchError, OSError) as error:
        print(f"frames: FAILED: {error}")
        return EXIT_FAILED
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
