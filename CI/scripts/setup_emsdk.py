#!/usr/bin/env python3
"""
Install the Emscripten SDK that the `web-*` presets use, once per machine, into a folder named after its version outside every
checkout: `~/.cache/bagi-emsdk/<version>` (Windows: `%LOCALAPPDATA%\\bagi-emsdk\\<version>`).

    python CI/scripts/setup_emsdk.py            # install and activate the pinned SDK; does nothing when it is installed
    python CI/scripts/setup_emsdk.py --check    # exit 0 when it is installed, 1 when not; no network, no change
    python CI/scripts/setup_emsdk.py --force    # install again
    python CI/scripts/setup_emsdk.py --where    # print the folder of the pinned SDK

Any working directory does. In an app that carries the engine as the submodule `engine/`, run it as
`python engine/CI/scripts/setup_emsdk.py`.

The SDK version is the constant `EMSDK_VERSION`, the only pin: the script clones emsdk at the tag of that name (emsdk tags are the
SDK versions), and `cmake/toolchains/emscripten.cmake`, the toolchain file of the presets, reads the constant from this file to find
the same folder. Every checkout, worker folder and app of the machine shares the one install (about 2 GB: the compiler, node,
python, the sysroot) and its Emscripten cache; a commit that pins another version installs that one beside it. The folder is out of
reach of `git clean` and of deleting a worker. Nothing else is written: `activate` runs without `--permanent` (no registry, no shell
profile, no administrator rights), and the config file `.emscripten` lands in the SDK folder. Two runs at once (two workers on a new
machine) take turns on a lock file beside the folder; the second finds the SDK installed.

The install runs `emsdk.py` with the Python that runs this script (not `emsdk.bat` / `emsdk.sh`), so it is the same on Windows,
macOS and Linux. Standard library only. Exit code: 0 done (or installed, with `--check`), 1 not installed (`--check`) or the install
failed, 2 git is missing, the clone failed or the folder is on another tag.
"""

import argparse
import contextlib
import os
import platform
import shutil
import stat
import subprocess
import sys
from pathlib import Path

# The SDK version to install. It is also the name of the emsdk tag that is cloned and of the folder it is installed into.
# cmake/toolchains/emscripten.cmake reads this line: keep its form.
EMSDK_VERSION = "4.0.23"

EMSDK_REPOSITORY = "https://github.com/emscripten-core/emsdk.git"
CACHE_FOLDER = "bagi-emsdk"
# The folder of the checkout's old submodule; a checkout keeps it until its owner deletes it
OLD_SUBMODULE = Path("external") / "emsdk"
ENGINE_DIR = Path(__file__).resolve().parents[2]
# What `emsdk install` unpacks and `emsdk activate` writes; the presets use the toolchain file below it
VERSION_FILE = Path("upstream") / "emscripten" / "emscripten-version.txt"
COMPILER_DRIVER = Path("upstream") / "emscripten" / "emcc.py"
TOOLCHAIN_FILE = Path("upstream") / "emscripten" / "cmake" / "Modules" / "Platform" / "Emscripten.cmake"
CONFIG_FILE = Path(".emscripten")
CLONE_SUFFIX = ".clone"
LOCK_SUFFIX = ".lock"


class SetupError(Exception):
    """Git, the clone or the tag is wrong; the message says what to do. The exit code is 2."""


def sdk_root(environ=os.environ, system: str | None = None) -> Path:
    """The folder that holds one folder per SDK version. cmake/toolchains/emscripten.cmake computes the same path from the same
    variables."""
    if (system or platform.system()) == "Windows":
        local = environ.get("LOCALAPPDATA")
        return (Path(local) if local else Path.home() / "AppData" / "Local") / CACHE_FOLDER
    home = environ.get("HOME")
    return (Path(home) if home else Path.home()) / ".cache" / CACHE_FOLDER


def sdk_dir(version: str = EMSDK_VERSION, environ=os.environ, system: str | None = None) -> Path:
    return sdk_root(environ, system) / version


def read_installed_version(emsdk_dir: Path) -> str | None:
    """The version the unpacked SDK reports (the file holds it in quotes, "4.0.23"), None when it is not there."""
    try:
        text = (emsdk_dir / VERSION_FILE).read_text(encoding="utf-8")
    except OSError:
        return None
    return text.strip().strip("\"'")


def is_installed(emsdk_dir: Path, version: str) -> bool:
    """The pinned SDK is unpacked and activated: the version file says so, the compiler driver and the config are there."""
    return read_installed_version(emsdk_dir) == version and (emsdk_dir / COMPILER_DRIVER).is_file() and (emsdk_dir / CONFIG_FILE).is_file()


def install_commands(emsdk_dir: Path, version: str, python: str) -> list[list[str]]:
    """The commands to run, in order. The same on every OS: emsdk.py is run by the Python that runs this script."""
    emsdk = str(emsdk_dir / "emsdk.py")
    return [[python, emsdk, "install", version], [python, emsdk, "activate", version]]


def clone_command(version: str, folder: Path) -> list[str]:
    return ["git", "clone", "--quiet", "--depth", "1", "--branch", version, "-c", "advice.detachedHead=false", EMSDK_REPOSITORY, str(folder)]


def is_cloned(emsdk_dir: Path) -> bool:
    return (emsdk_dir / "emsdk.py").is_file()


def exact_tag(emsdk_dir: Path, runner=subprocess.run) -> str | None:
    """The tag the checked-out commit of the clone has, None when it has none (or git cannot say)."""
    try:
        result = runner(["git", "-C", str(emsdk_dir), "describe", "--tags", "--exact-match"], capture_output=True, text=True, encoding="utf-8", errors="replace", check=False)
    except OSError:
        return None
    return result.stdout.strip() if result.returncode == 0 and result.stdout.strip() else None


def check_tag(emsdk_dir: Path, tag: str | None, version: str) -> None:
    if tag != version:
        found = f"is on {tag}" if tag else "is not on a tag"
        raise SetupError(f"{emsdk_dir} {found}, but EMSDK_VERSION in CI/scripts/setup_emsdk.py is {version}: "
                         f"delete the folder and run this script again")


def emsdk_environment(environ=os.environ, system: str | None = None) -> dict[str, str]:
    """The environment of emsdk.py. emsdk takes macOS from `platform.mac_ver()`, which some Python builds answer empty (Homebrew's
    3.15); emsdk then lists no SDK for the machine and `install` fails with "tool or SDK not found". `EMSDK_OS` names the system
    instead, so any Python 3 runs it."""
    if (system or platform.system()) == "Darwin" and "EMSDK_OS" not in environ:
        return {**environ, "EMSDK_OS": "macos"}
    return dict(environ)


def run_step(command: list[str], cwd: Path, runner=subprocess.run, env: dict[str, str] | None = None) -> int:
    """Runs one command with its output on ours; returns its exit code (127 when it cannot be started)."""
    print(f"+ ({cwd}) {subprocess.list2cmdline(command)}", flush=True)
    try:
        return runner(command, cwd=cwd, check=False, env=env).returncode
    except OSError as error:
        print(f"setup_emsdk.py: cannot start `{command[0]}`: {error}", file=sys.stderr)
        return 127


@contextlib.contextmanager
def install_lock(emsdk_dir: Path):
    """Holds a lock file beside the SDK folder while one run clones and installs. The system lets it go when the process ends, so a
    run that is killed leaves no stale lock."""
    path = emsdk_dir.with_name(emsdk_dir.name + LOCK_SUFFIX)
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        handle = path.open("a+b")
    except OSError as error:
        raise SetupError(f"cannot create the lock file {path}: {error}") from error
    with handle:
        if os.name == "nt":
            import msvcrt
            handle.seek(0)
            while True:
                try:
                    msvcrt.locking(handle.fileno(), msvcrt.LK_LOCK, 1)
                    break
                except OSError:
                    # LK_LOCK gives up after about ten seconds; another run is still installing
                    continue
            try:
                yield
            finally:
                # The CRT asks for a region to be unlocked before its file is closed
                handle.seek(0)
                msvcrt.locking(handle.fileno(), msvcrt.LK_UNLCK, 1)
        else:
            import fcntl
            fcntl.flock(handle.fileno(), fcntl.LOCK_EX)
            yield


def _make_writable_and_retry(function, path, _info) -> None:
    """Git writes its pack files read-only, and on Windows a read-only file cannot be deleted until it is made writable."""
    os.chmod(path, stat.S_IWRITE)
    function(path)


def remove_tree(folder: Path) -> None:
    """Deletes a half-made clone; a file that still cannot go (held open by another program) is a SetupError, not a traceback."""
    try:
        if sys.version_info >= (3, 12):
            shutil.rmtree(folder, onexc=_make_writable_and_retry)
        else:
            shutil.rmtree(folder, onerror=_make_writable_and_retry)
    except OSError as error:
        raise SetupError(f"cannot delete {folder} (is a program holding a file in it?): {error}") from error


def clone(emsdk_dir: Path, version: str, runner=subprocess.run) -> None:
    """Clones emsdk at the tag `version` into a folder beside `emsdk_dir` and renames it into place, so a broken clone never sits
    under the version's name. A clone holds no absolute path; `activate`, which writes them, runs after the rename."""
    temporary = emsdk_dir.with_name(emsdk_dir.name + CLONE_SUFFIX)
    if temporary.exists():
        remove_tree(temporary)
    print(f"Cloning emsdk {version} (network)", flush=True)
    if run_step(clone_command(version, temporary), emsdk_dir.parent, runner) != 0 or not is_cloned(temporary):
        raise SetupError(f"`git clone --branch {version} {EMSDK_REPOSITORY}` failed (network? does the tag exist?)")
    try:
        temporary.rename(emsdk_dir)
    except OSError as error:
        raise SetupError(f"cannot rename {temporary} to {emsdk_dir}: {error}") from error


def note_old_submodule(engine_dir: Path) -> None:
    """The folder of the old submodule held an SDK of its own (about 2 GB) that nothing reads any more."""
    old = engine_dir / OLD_SUBMODULE
    if old.is_dir() and any(old.iterdir()):
        print(f"Note: {old} is the folder of the old per-checkout SDK; nothing uses it: delete it to free its space", flush=True)


def setup(emsdk_dir: Path, version: str, force: bool, runner=subprocess.run, which=shutil.which, python: str = sys.executable) -> int:
    if not which("git"):
        raise SetupError("git is not on PATH: it clones emsdk and checks its tag")
    with install_lock(emsdk_dir):
        if emsdk_dir.exists() and not is_cloned(emsdk_dir):
            raise SetupError(f"{emsdk_dir} exists but holds no emsdk.py: delete it and run this script again")
        if not emsdk_dir.exists():
            clone(emsdk_dir, version, runner)
        check_tag(emsdk_dir, exact_tag(emsdk_dir, runner), version)

        if is_installed(emsdk_dir, version) and not force:
            print(f"Emscripten SDK {version} is installed in {emsdk_dir}", flush=True)
            return 0

        print(f"Installing Emscripten SDK {version} into {emsdk_dir} (about 2 GB, a few minutes; the download shows its own progress)", flush=True)
        environ = emsdk_environment()
        for command in install_commands(emsdk_dir, version, python):
            if run_step(command, emsdk_dir, runner, environ) != 0:
                print(f"setup_emsdk.py: `emsdk.py {command[2]} {version}` failed (network? disk space? run this script again: a finished download is kept)",
                      file=sys.stderr)
                return 1
        if not is_installed(emsdk_dir, version):
            print(f"setup_emsdk.py: emsdk finished, but {emsdk_dir / VERSION_FILE} does not say {version} or {CONFIG_FILE} / "
                  f"{COMPILER_DRIVER.as_posix()} is missing", file=sys.stderr)
            return 1
    print(f"Emscripten SDK {version} is installed in {emsdk_dir}", flush=True)
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=f"Install the Emscripten SDK {EMSDK_VERSION} once per machine.")
    parser.add_argument("--check", action="store_true", help="exit 0 when the SDK is installed, 1 when not; no network, no change")
    parser.add_argument("--force", action="store_true", help="install again, also when the SDK is installed")
    parser.add_argument("--where", action="store_true", help="print the folder of the pinned SDK; nothing else")
    args = parser.parse_args(argv)

    try:
        emsdk_dir = sdk_dir()
        if args.where:
            print(emsdk_dir)
            return 0
        note_old_submodule(ENGINE_DIR)
        if args.check:
            if is_installed(emsdk_dir, EMSDK_VERSION):
                print(f"Emscripten SDK {EMSDK_VERSION} is installed in {emsdk_dir}")
                return 0
            print(f"Emscripten SDK {EMSDK_VERSION} is not installed in {emsdk_dir}: run `python CI/scripts/setup_emsdk.py` "
                  f"(in an app: python engine/CI/scripts/setup_emsdk.py)")
            return 1
        return setup(emsdk_dir, EMSDK_VERSION, args.force)
    except SetupError as error:
        print(f"setup_emsdk.py: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
