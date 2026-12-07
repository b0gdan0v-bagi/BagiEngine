#!/usr/bin/env python3
"""Smoke test of the idle exit over a real program: a headless BagiStress with a short `--idle-exit=`.

    python tools/control/tests/idle_exit_smoke.py --exe build/macos-debug/bin/BagiStress

A program nobody connects to quits by itself, on the manual clock (no frame runs) and on the real clock that sleeps between frames; a connected client
that asks nothing holds it, and the limit starts again when it leaves. Each run ends with exit code 0, the line that says why and no warning or error.
Exit code: 0 passed, 1 failed, 77 skipped (no executable).
"""

import argparse
import sys
import time
from pathlib import Path
from typing import Callable

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from bagi_control_client import ConnectionClosed, ControlError  # noqa: E402
from game_process import DEFAULT_STARTUP_TIMEOUT, PORT_TAKEN_MARKER, GameLaunchError, GameProcess, build_game_command, free_port  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, SmokeFailure, check  # noqa: E402

SCENE_FLAGS = ["--game", "--stress-scene=ui", "--stress-count=6"]  # a canvas that changes only when somebody acts on it
IDLE_SECONDS = 4  # long enough for a client of a loaded machine to connect before it passes
HOLD_SECONDS = IDLE_SECONDS * 2
IDLE_LINE = f"no client for {IDLE_SECONDS} s, quitting"
EXIT_TIMEOUT = 60.0  # generous: ctest runs several tests at a time


def wait_for_exit(process: GameProcess) -> None:
    code = process.stop(EXIT_TIMEOUT)
    check(code == 0, f"the program exited with code {code}; a killed one did not quit in {EXIT_TIMEOUT} s")
    check(IDLE_LINE in process.log_path.read_text(errors="replace"), "the log does not say why the program quit")
    problems = process.log_problems()
    check(not problems, "the log has problems:\n" + "\n".join(problems))


def nobody_connects(process: GameProcess, port: int) -> None:
    wait_for_exit(process)


def a_client_holds_it(process: GameProcess, port: int) -> None:
    client = process.connect(port, DEFAULT_STARTUP_TIMEOUT)
    try:
        time.sleep(HOLD_SECONDS)  # silent: the connection alone has to hold the program
        client.call("status")
        left_at = time.monotonic()
    finally:
        client.close()
    wait_for_exit(process)
    waited = time.monotonic() - left_at
    check(waited >= IDLE_SECONDS, f"the program quit {waited:.1f} s after the client left: the limit did not start again")


def play(exe: Path, manual_clock: bool, extra: list[str], scenario: Callable[[GameProcess, int], None]) -> None:
    port = free_port()
    command = build_game_command(exe, port, headless=True, manual_clock=manual_clock, extra=[*SCENE_FLAGS, f"--idle-exit={IDLE_SECONDS}", *extra])
    with GameProcess(command, cwd=exe.parent) as process:
        try:
            scenario(process, port)
        except (SmokeFailure, ControlError, ConnectionClosed, GameLaunchError, OSError) as error:
            raise SmokeFailure(f"{error!r}\n--- game log (tail) ---\n{process.log_tail()}") from error


def run(exe: Path) -> None:
    runs = (
        ("manual clock, nobody connects", True, [], nobody_connects),
        ("manual clock, a client stays", True, [], a_client_holds_it),
        ("frames on demand, nobody connects", False, ["--frames=on-demand"], nobody_connects),
    )
    for name, manual_clock, extra, scenario in runs:
        try:
            play(exe, manual_clock, extra, scenario)
        except SmokeFailure as error:
            # free_port gives the port back before the program binds it
            if PORT_TAKEN_MARKER not in str(error):
                raise
            print("idle exit: the port was taken by another process; retrying once", flush=True)
            play(exe, manual_clock, extra, scenario)
        print(f"idle exit: {name}: passed", flush=True)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--exe", type=Path, required=True, help="the built BagiStress")
    arguments = parser.parse_args(argv)
    exe = arguments.exe.resolve()
    if not exe.is_file():
        print(f"idle exit: SKIPPED, there is no executable at {exe}")
        return EXIT_SKIPPED
    try:
        run(exe)
    except (SmokeFailure, GameLaunchError, OSError) as error:
        print(f"idle exit: FAILED: {error}")
        return EXIT_FAILED
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
