#!/usr/bin/env python3
"""Generates an app from the template into a folder outside the checkout, builds it, runs its tests and holds it to the
engine's checks of sources. A whole engine build.

    python3 tools/newapp/tests/build_app_test.py [--work <dir>]   (ctest BagiNewAppBuild, label extended)

engine/ of the app is a link to this checkout, so what is tested is the working tree. --work names the folder the app is made
in (default: a new temp folder): a fixed one lets ccache hit on the next run. The app is removed when everything passed and
kept, with its path printed, when something failed. Exit code 0 passed, 1 failed, 2 a bad argument, 77 no cmake or ninja, or
no preset for this OS.

Python 3.10+, standard library only.
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

EXIT_OK, EXIT_FAILED, EXIT_USAGE, EXIT_SKIP = 0, 1, 2, 77
CHECKOUT = Path(__file__).resolve().parents[3]
PRESETS = {"darwin": "macos-debug", "win32": "windows-clang-debug"}
# No ctest of the engine carries it, so -R selects the app's own
NAME = "Newborn"
# Short: the build folder below it must stay within the path length of Windows
APP_DIR = "app"
SOURCE_CHECKS = ("check_includes.py", "check_types.py", "check_pool_strings.py")

sys.path.insert(0, str(CHECKOUT / "CI" / "scripts"))

from format_sources import find_clang_format  # noqa: E402


class Failed(Exception):
    pass


def run(command: list[str], cwd: Path) -> str:
    """The output of @p command, which is also printed as it comes."""
    print(f"build_app_test: {' '.join(command)}", flush=True)
    lines = []
    with subprocess.Popen(command, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8",
                          errors="replace") as process:
        for line in process.stdout:
            sys.stdout.write(line)
            lines.append(line)
    if process.returncode:
        raise Failed(f"{command[0]} ended with {process.returncode}")
    return "".join(lines)


def remove_app(app: Path) -> None:
    link = app / "engine"
    # First and by itself: nothing may walk into the checkout behind it
    if sys.platform == "win32":
        if link.exists():
            os.rmdir(link)
    elif link.is_symlink():
        link.unlink()
    shutil.rmtree(app)


def check_sources(app: Path) -> None:
    for script in SOURCE_CHECKS:
        run([sys.executable, str(CHECKOUT / "CI" / "scripts" / script), "--root", ".", "--exclude", "engine"], app)
    clang_format = find_clang_format(CHECKOUT)
    if not clang_format:
        print("build_app_test: no clang-format, the format of the sources is not checked")
        return
    sources = [str(path.relative_to(app)) for folder in ("src", "tests")
               for path in sorted((app / folder).rglob("*")) if path.suffix in (".h", ".cpp")]
    run([str(clang_format), "--dry-run", "-Werror", "--style=file", *sources], app)


def build_and_test(app: Path, preset: str) -> None:
    run([sys.executable, str(CHECKOUT / "tools" / "newapp" / "new_app.py"), str(app), "--name", NAME, "--license", "mit",
         "--holder", "BagiEngine", "--engine-link", str(CHECKOUT), "--no-input"], CHECKOUT)
    run(["cmake", "--preset", preset], app)
    run(["cmake", "--build", "--preset", preset, "--target", f"Bagi{NAME}", f"{NAME}Tests"], app)
    output = run(["ctest", "--preset", preset, "-R", NAME, "--no-tests=error"], app)
    # ctest passes a skipped test, and the smoke is the one proof that the app starts
    if not re.search(rf"Bagi{NAME}ControlSmoke \.+ +Passed", output):
        raise Failed(f"Bagi{NAME}ControlSmoke did not run")
    check_sources(app)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--work", type=Path, help="the folder the app is made in, outside the checkout")
    args = parser.parse_args()

    preset = PRESETS.get(sys.platform)
    missing = [tool for tool in ("cmake", "ninja") if not shutil.which(tool)]
    if not preset or missing:
        print(f"build_app_test: skipped, {'no ' + ', '.join(missing) if missing else 'no preset for this OS'}")
        return EXIT_SKIP

    work = (args.work or Path(tempfile.mkdtemp(prefix="bagi-newapp-"))).resolve()
    if work.is_relative_to(CHECKOUT):
        print(f"build_app_test: {work} is inside the checkout", file=sys.stderr)
        return EXIT_USAGE
    app = work / APP_DIR
    try:
        # What a failed run left behind: only an app of this script links engine/ to this checkout
        if (app / "engine").resolve() == CHECKOUT:
            remove_app(app)
        build_and_test(app, preset)
    except (Failed, OSError) as error:
        print(f"build_app_test: {error}\nbuild_app_test: the app is kept in {app}", file=sys.stderr)
        return EXIT_FAILED
    remove_app(app)
    if not args.work:
        work.rmdir()
    print("build_app_test: passed")
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
