#!/usr/bin/env python3
"""Smoke test of a build that does not serve the control API: it refuses `--control` and `--mcp` at start-up and listens on nothing.

    python tools/control/tests/control_refused_smoke.py --exe build/windows-clang-release/bin/BagiDemo.exe

A release build of an app that did not declare `CONTROL_SERVER` in `be_add_app_executable` (cmake/CLAUDE.md, "The control server") ends
the start with a line in its log and a non-zero exit code, before any window exists. Each flag runs alone, in a folder of its own, so
no other flag can be the reason it fails. Exit code: 0 passed, 1 failed, 77 skipped (the executable does not exist).
"""

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

EXIT_PASSED = 0
EXIT_FAILED = 1
EXIT_SKIPPED = 77

REFUSED_FLAGS = {"--control": "Control API: not available in this build", "--mcp": "MCP: not available in this build"}
LOG_NAME = "engine.log"
START_TIMEOUT_SECONDS = 60.0  # generous: ctest runs several tests at a time
LOG_TAIL_LINES = 20


class RefusedSmokeFailure(Exception):
    pass


def run_refused(exe: Path, flag: str, expected_line: str) -> None:
    """Starts `exe` with `flag` alone in a fresh working folder and checks the refusal."""
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as work_dir:
        work = Path(work_dir)
        try:
            finished = subprocess.run(
                [str(exe), flag], cwd=work, capture_output=True, text=True, errors="replace", timeout=START_TIMEOUT_SECONDS, check=False
            )
        except subprocess.TimeoutExpired as error:
            raise RefusedSmokeFailure(f"{flag}: the program did not end in {START_TIMEOUT_SECONDS:g} s (it serves the API?)") from error
        log_file = work / LOG_NAME
        log = log_file.read_text(encoding="utf-8", errors="replace") if log_file.is_file() else ""
        tail = "\n".join((log or finished.stdout + finished.stderr).splitlines()[-LOG_TAIL_LINES:])
        if finished.returncode == 0:
            raise RefusedSmokeFailure(f"{flag}: the program exited with 0\n--- log (tail) ---\n{tail}")
        if expected_line not in log:
            raise RefusedSmokeFailure(f"{flag}: {LOG_NAME} of the working folder lacks '{expected_line}'\n--- log (tail) ---\n{tail}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--exe", type=Path, required=True, help="the built executable of an app that does not serve the control API")
    arguments = parser.parse_args(argv)
    exe = arguments.exe.resolve()
    if not exe.is_file():
        print(f"control refused: SKIPPED, there is no executable at {exe}")
        return EXIT_SKIPPED
    try:
        for flag, expected_line in REFUSED_FLAGS.items():
            run_refused(exe, flag, expected_line)
            print(f"control refused: {flag}: passed", flush=True)
    except (RefusedSmokeFailure, OSError) as error:
        print(f"control refused: FAILED: {error}")
        return EXIT_FAILED
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
