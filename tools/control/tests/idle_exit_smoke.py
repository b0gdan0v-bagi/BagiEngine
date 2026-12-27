#!/usr/bin/env python3
"""Smoke test of the idle exit over a real program: a headless BagiStress with a short `--idle-exit=`.

    python tools/control/tests/idle_exit_smoke.py --exe build/macos-debug/bin/BagiStress

A program nobody connects to quits by itself, on the manual clock (no frame runs) and on the real clock that sleeps between frames. Each run ends with
exit code 0, the line that says why and no warning or error. That a connected client holds the program is `ControlIdleExitTest`'s.
Exit code: 0 passed, 1 failed, 77 skipped (no executable).
"""

import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from app_process import PORT_TAKEN_MARKER, AppLaunchError, AppProcess, build_app_command, free_port  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, SmokeFailure, check  # noqa: E402

SCENE_FLAGS = ["--play", "--stress-scene=ui", "--stress-count=6"]  # a canvas that changes only when somebody acts on it
IDLE_SECONDS = 1
IDLE_LINE = f"no client for {IDLE_SECONDS} s, quitting"
EXIT_TIMEOUT = 60.0  # generous: ctest runs several tests at a time


def wait_for_exit(process: AppProcess) -> None:
    code = process.stop(EXIT_TIMEOUT)
    check(code == 0, f"the program exited with code {code}; a killed one did not quit in {EXIT_TIMEOUT} s")
    check(IDLE_LINE in process.log_path.read_text(errors="replace"), "the log does not say why the program quit")
    problems = process.log_problems()
    check(not problems, "the log has problems:\n" + "\n".join(problems))


def play(exe: Path, manual_clock: bool, extra: list[str]) -> None:
    command = build_app_command(exe, free_port(), headless=True, manual_clock=manual_clock, extra=[*SCENE_FLAGS, f"--idle-exit={IDLE_SECONDS}", *extra])
    with AppProcess(command, cwd=exe.parent) as process:
        try:
            wait_for_exit(process)
        except (SmokeFailure, AppLaunchError, OSError) as error:
            raise SmokeFailure(f"{error!r}\n--- game log (tail) ---\n{process.log_tail()}") from error


def run(exe: Path) -> None:
    runs = (
        ("manual clock, nobody connects", True, []),
        ("frames on demand, nobody connects", False, ["--frames=on-demand"]),
    )
    for name, manual_clock, extra in runs:
        try:
            play(exe, manual_clock, extra)
        except SmokeFailure as error:
            # free_port gives the port back before the program binds it
            if PORT_TAKEN_MARKER not in str(error):
                raise
            print("idle exit: the port was taken by another process; retrying once", flush=True)
            play(exe, manual_clock, extra)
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
    except (SmokeFailure, AppLaunchError, OSError) as error:
        print(f"idle exit: FAILED: {error}")
        return EXIT_FAILED
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
