#!/usr/bin/env python3
"""Smoke test of a start that fails over a real program: a headless BagiStress that cannot start.

    python tools/control/tests/start_failure_smoke.py --exe build/macos-debug/bin/BagiStress

A taken control port stops the start when everything else is up, so the program shuts all of it down before it exits; a flag refused before the
services start is still said. Neither ends with a signal. Exit code: 0 passed, 1 failed, 77 skipped (no executable).
"""

import argparse
import socket
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from game_process import PORT_TAKEN_MARKER, GameLaunchError, GameProcess, build_game_command, free_port  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, SmokeFailure, check  # noqa: E402

SCENE_FLAGS = ["--game", "--stress-scene=ui", "--stress-count=6"]
CLEANUP_LINE = "[TaskManager] Shutting down"  # only the shutdown of the services writes it
OVERLAY_LINE = "Content overlay:"
EXIT_TIMEOUT = 60.0  # generous: ctest runs several tests at a time


def fail_to_start(exe: Path, port: int, extra: list[str], expected: tuple[str, ...]) -> None:
    command = build_game_command(exe, port, headless=True, manual_clock=False, extra=[*SCENE_FLAGS, *extra])
    with GameProcess(command, cwd=exe.parent) as process:
        code = process.stop(EXIT_TIMEOUT)
        tail = f"\n--- game log (tail) ---\n{process.log_tail()}"
        # A negative code is a signal: a crash, or the kill of a program that did not exit in time
        check(code is not None and code > 0, f"the program exited with code {code}{tail}")
        log = process.log_path.read_text(errors="replace")
        for line in expected:
            check(line in log, f"the output does not hold '{line}'{tail}")


def run(exe: Path) -> None:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as holder:
        holder.bind(("127.0.0.1", 0))
        holder.listen()
        fail_to_start(exe, holder.getsockname()[1], [], (PORT_TAKEN_MARKER, CLEANUP_LINE))
    print("start failure: a taken port: passed", flush=True)
    fail_to_start(exe, free_port(), ["--content-overlay"], (OVERLAY_LINE,))
    print("start failure: a flag refused before the services: passed", flush=True)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--exe", type=Path, required=True, help="the built BagiStress")
    arguments = parser.parse_args(argv)
    exe = arguments.exe.resolve()
    if not exe.is_file():
        print(f"start failure: SKIPPED, there is no executable at {exe}")
        return EXIT_SKIPPED
    try:
        run(exe)
    except (SmokeFailure, GameLaunchError, OSError) as error:
        print(f"start failure: FAILED: {error}")
        return EXIT_FAILED
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
