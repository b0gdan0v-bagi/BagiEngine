#!/usr/bin/env python3
"""
Install the Playwright venv of the browser smoke, once per machine, into a folder named after the Playwright version outside every
checkout: `~/.cache/bagi-web-venv/<version>` (Windows: `%LOCALAPPDATA%\\bagi-web-venv\\<version>`).

    python CI/scripts/setup_web_venv.py            # make the venv, install the pinned Playwright and its Chromium; nothing when done
    python CI/scripts/setup_web_venv.py --check    # exit 0 when it is installed, 1 when not; no network, no change
    python CI/scripts/setup_web_venv.py --force    # install again (the venv is made anew)
    python CI/scripts/setup_web_venv.py --where    # print the folder of the venv
    python CI/scripts/setup_web_venv.py --python   # print its interpreter

Any working directory does; in a game run it as `python engine/CI/scripts/setup_web_venv.py`.

Why per machine: the smoke (`tools/web/tests/web_smoke.py`, `web_target.py --smoke`, `web_game.py`) needs Playwright and the one
Chromium build its version names. A venv inside a checkout's `build/` was made by hand, went with `git clean`, was missing on the
other PCs and in a CI job's cleaned worktree, and two venvs with different Playwright versions each wanted their own Chromium, so
the smoke skipped where a browser of the wrong build was installed. `PLAYWRIGHT_VERSION` is the only pin: the folder is named after
it, and a commit that pins another version installs that one beside it. Chromium goes where Playwright keeps its browsers (its own
cache per user, `PLAYWRIGHT_BROWSERS_PATH` when set), shared by every venv of the machine.

The venv is made by `uv` when it is on PATH, on Python `PYTHON_VERSION` (uv finds it or downloads it), as `CI/setup_venv.sh`
prefers uv; else by the Python that runs this script with `venv` and pip. The pin is there because a Python whose
`platform.mac_ver()` answers empty (Homebrew's 3.15) can neither install a wheel with pip nor be taken by uv. Two runs at once (two workers on a new machine) take turns on a lock file
beside the folder; the second finds the venv installed. A venv is counted installed only after the browser is: the ready file is
written last, so a run that was stopped half way is completed by the next one. Standard library only. Exit code: 0 done (or
installed, with `--check`), 1 not installed (`--check`) or a step failed, 2 the lock file cannot be made.
"""

import argparse
import os
import platform
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import setup_emsdk  # noqa: E402

# The Playwright version to install; also the name of the folder of the venv. Each version names its own Chromium build.
PLAYWRIGHT_VERSION = "1.65.1"
# The Python of the venv when uv makes it
PYTHON_VERSION = "3.12"

CACHE_FOLDER = "bagi-web-venv"
BROWSER = "chromium"
# Written last, after the browser is installed: its presence (with the version inside) is what "installed" means
READY_FILE = "bagi-ready.txt"


def venv_root(environ=os.environ, system: str | None = None) -> Path:
    """The folder that holds one venv per Playwright version, beside the machine's Emscripten SDKs."""
    return setup_emsdk.sdk_root(environ, system).with_name(CACHE_FOLDER)


def venv_dir(version: str = PLAYWRIGHT_VERSION, environ=os.environ, system: str | None = None) -> Path:
    return venv_root(environ, system) / version


def venv_python(folder: Path, system: str | None = None) -> Path:
    windows = (system or platform.system()) == "Windows"
    return folder / ("Scripts/python.exe" if windows else "bin/python")


def is_installed(folder: Path, version: str = PLAYWRIGHT_VERSION) -> bool:
    try:
        ready = (folder / READY_FILE).read_text(encoding="utf-8").strip()
    except OSError:
        return False
    return ready == version and venv_python(folder).is_file()


def install_commands(folder: Path, version: str, python: str, force: bool, uv: str | None) -> list[list[str]]:
    """The commands to run, in order: the venv, the pinned Playwright, its browser."""
    venv = str(venv_python(folder))
    package = f"playwright=={version}"
    if uv:
        make = [uv, "venv", "--quiet", "--python", PYTHON_VERSION, "--clear" if force else "--allow-existing", str(folder)]
        install = [uv, "pip", "install", "--quiet", "--python", venv, package]
    else:
        make = [python, "-m", "venv", *(["--clear"] if force else []), str(folder)]
        install = [venv, "-m", "pip", "install", "--disable-pip-version-check", "--quiet", package]
    return [make, install, [venv, "-m", "playwright", "install", BROWSER]]


def run_step(command: list[str], runner=subprocess.run) -> int:
    print(f"+ {subprocess.list2cmdline(command)}", flush=True)
    try:
        return runner(command, check=False).returncode
    except OSError as error:
        print(f"setup_web_venv.py: cannot start `{command[0]}`: {error}", file=sys.stderr)
        return 127


def setup(folder: Path, version: str, force: bool, runner=subprocess.run, python: str = sys.executable, which=shutil.which) -> int:
    with setup_emsdk.install_lock(folder):
        if is_installed(folder, version) and not force:
            print(f"Playwright {version} and its {BROWSER} are installed in {folder}", flush=True)
            return 0
        (folder / READY_FILE).unlink(missing_ok=True)
        print(f"Installing Playwright {version} and its {BROWSER} into {folder} (network; about 170 MB for the browser)", flush=True)
        for command in install_commands(folder, version, python, force, which("uv")):
            if run_step(command, runner) != 0:
                print(f"setup_web_venv.py: `{subprocess.list2cmdline(command)}` failed (network? disk space? run this script again)",
                      file=sys.stderr)
                return 1
        (folder / READY_FILE).write_text(f"{version}\n", encoding="utf-8")
    print(f"Playwright {version} and its {BROWSER} are installed in {folder}", flush=True)
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=f"Install the Playwright {PLAYWRIGHT_VERSION} venv of the browser smoke once per machine.")
    parser.add_argument("--check", action="store_true", help="exit 0 when it is installed, 1 when not; no network, no change")
    parser.add_argument("--force", action="store_true", help="install again, the venv made anew")
    parser.add_argument("--where", action="store_true", help="print the folder of the venv; nothing else")
    parser.add_argument("--python", action="store_true", help="print the interpreter of the venv; nothing else")
    args = parser.parse_args(argv)

    folder = venv_dir()
    if args.where or args.python:
        print(venv_python(folder) if args.python else folder)
        return 0
    if args.check:
        if is_installed(folder):
            print(f"Playwright {PLAYWRIGHT_VERSION} is installed in {folder}")
            return 0
        print(f"Playwright {PLAYWRIGHT_VERSION} is not installed in {folder}: run `python CI/scripts/setup_web_venv.py` "
              f"(in a game: python engine/CI/scripts/setup_web_venv.py)")
        return 1
    try:
        return setup(folder, PLAYWRIGHT_VERSION, args.force)
    except setup_emsdk.SetupError as error:
        print(f"setup_web_venv.py: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
