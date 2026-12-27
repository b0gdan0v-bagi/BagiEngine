#!/usr/bin/env python3
"""
Exports an app for the desktop, the web or an Android phone: configures and builds it in a build folder of the export's own and
packages the result (package_desktop.py, package_app.py, package_windows.py, package_web.py, web_project.py, android_project.py).
`android-player` makes the ready Android player of the checkout instead (android_player.py), and `--android-player` puts a project
into one with no Android SDK and no JDK; with `--app` the editor's package carries it.
The editor's Export panel starts this script and reads its output; a person can run it too. The command line, the output lines
and the cancel contract: tools/export/CLAUDE.md. Standard library only.

    python3 tools/export/export.py build --project . --target BagiStress --config release
    python3 tools/export/export.py build --exe build/macos-debug/bin/BagiStress --config debug
    python3 tools/export/export.py build --project . --target BagiPlayer --config release --app
    python3 tools/export/export.py build --project . --target BagiPlayer --config release --app --arch x86_64
    python3 tools/export/export.py build --project . --target BagiPlayer --config release --app --require-identity
    python3 tools/export/export.py build --project . --target BagiPlayer --config release --app --web-player
    python3 tools/export/export.py build --project . --target BagiPlayer --config release --app --android-player <player.zip>
    python3 tools/export/export.py build --project . --target BagiDemo --config release --app --play
    python3 tools/export/export.py build --project . --target BagiDemo --config release --app --chat --zip-name BagiEngine-macos-arm64.zip
    python3 tools/export/export.py build --project . --target BagiStress --config release --platform web
    python3 tools/export/export.py build --project tools/player/projects/sample --config release --app --play
    python3 tools/export/export.py build --project tools/player/projects/sample --config release --platform web
    python3 tools/export/export.py build --project tools/player/projects/sample --config release --platform android
    python3 tools/export/export.py android-player
    python3 tools/export/export.py build --project tools/player/projects/sample --config release --platform android --android-player <player.zip>
    python3 tools/export/export.py build --project tools/player/projects/sample --config release --platform android --android-player <player.zip> --host-player <BagiPlayer>
    python3 tools/export/export.py run --dir dist/BagiStress-release
    python3 tools/export/export.py serve --dir dist/BagiStress-web-release --open
"""

from __future__ import annotations

import argparse
import contextlib
import functools
import os
import platform
import signal
import subprocess
import sys
import tempfile
import threading
import time
import traceback
import webbrowser
from collections.abc import Callable, Iterator
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "dev"))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "web"))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "mobile"))

import android_apk  # noqa: E402
import android_player  # noqa: E402
import android_project  # noqa: E402
import android_signing  # noqa: E402
import build_and_deploy  # noqa: E402
import data_project  # noqa: E402
import dev  # noqa: E402
import editor_identity  # noqa: E402
import package_app  # noqa: E402
import package_desktop  # noqa: E402
import package_web  # noqa: E402
import package_windows  # noqa: E402
import pe_imports  # noqa: E402
import scenes  # noqa: E402
import shader_cook  # noqa: E402
import serve as web_server  # noqa: E402
import touch_controls  # noqa: E402
import web_project  # noqa: E402

EXIT_OK = 0
EXIT_FAILED = 1
EXIT_CANCELLED = 3  # 2 is argparse's own: a wrong command line

# The editor reads these: a step is `== step <k>/<n>: <name>`, the last line is one of the three results
RESULT_OK = "== export ok: "
RESULT_FAILED = "== export failed: "
RESULT_CANCELLED = "== export cancelled"
# The editor reads this one too: the address of `serve`, printed once it listens
SERVE_LINE = "== serve: "
SERVE_HOST = "127.0.0.1"  # this machine only: the page is served to whoever exported it

STEPS = ("configure", "build", "package")
DESKTOP = "desktop"
WEB = "web"
ANDROID = "android"
# The system of the macOS app: its signing, --chat and --zip-name; --play is made on it and on Windows
MAC_APP_SYSTEM = "Darwin"
PLAY_APP_SYSTEMS = ("Darwin", "Windows")
# By the host's system: the build of the editor's app; an app's own app (--play) takes the plain preset
APP_PRESETS = {
    "Darwin": {"release": "macos-release-editor", "debug": "macos-debug"},
    "Windows": {"release": "windows-clang-release", "debug": "windows-clang-debug"},
}
EDITOR_DEFINITION = "-DBE_WITH_EDITOR=ON"
# Said of every Windows app: nothing of it is signed. The editor's panel reads the output, so it holds no mark of an error or a warning
UNSIGNED_WINDOWS_NOTE = ('the program has no signature: on another PC Windows may show "Windows protected your PC" '
                         "(More info, then Run anyway)")
STATIC_DEFINITIONS = ("-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded", "-DENGINE_STATIC_SDL=ON",
                      "-DSDLIMAGE_DEPS_SHARED=OFF", "-DSDLIMAGE_WEBP_SHARED=OFF", "-DSDLIMAGE_TIF_SHARED=OFF")
APP_DEFINITIONS = {
    # The app's oldest system, whatever the machine that builds it; its processor is --arch's
    "Darwin": (f"-DCMAKE_OSX_DEPLOYMENT_TARGET={package_app.MINIMUM_SYSTEM}",),
    # The editor, which a release preset leaves out, and the C runtime, SDL and the image codecs inside the executable
    "Windows": (EDITOR_DEFINITION, *STATIC_DEFINITIONS),
}
# Added to the app's build folder: what it defines stays in a CMake cache, which a plain export of the same preset must not read
APP_BUILD_SUFFIX = "-app"
# An app's own Windows app has no editor, and the editor's `-app` folder keeps BE_WITH_EDITOR=ON in its cache
PLAY_BUILD_SUFFIX = "-play-app"
# The page of a project folder: the engine's player built with no project, in a build folder of its own
PLAYER_BUILD_SUFFIX = "-player"
BARE_PLAYER_DEFINITION = "-DBAGI_PLAYER_WEB_BARE=ON"
PAGE_TEMP_PREFIX = "bagi-export-page-"
APK_TEMP_PREFIX = "bagi-export-android-"
# The content folders of a web page: empty for the sources, else what takes the place of their config/ (cmake/BagiWeb.cmake)
WEB_CONTENT_DEFINITION = "-DENGINE_WEB_COOKED_DIR="
# The page has no shader tools: the shaders a desktop build cooked (tools/web/shader_cook.py), kept by both configures
WEB_SHADER_DEFINITION = shader_cook.WEB_SHADER_DIR_DEFINITION
CANCEL_WORD = b"cancel"
POLL_SECONDS = 0.05
# From the polite signal to the kill. Whoever cancels this script waits longer than this before killing it, or the build outlives it
KILL_GRACE_SECONDS = 5.0
STDIN_CHUNK = 4096
PRESET_PREFIXES = shader_cook.PRESET_PREFIXES
CACHE_NAME = "CMakeCache.txt"
CACHE_SOURCE_KEY = "CMAKE_HOME_DIRECTORY:INTERNAL="


class ExportError(Exception):
    """The export cannot go on; the message says why."""


class Cancelled(Exception):
    pass


class Cancel:
    """A request to give the export up. A signal handler and the stdin thread only set the flag; the main thread acts on it."""

    def __init__(self):
        self.requested = False

    def request(self, *_signal) -> None:
        self.requested = True

    def check(self) -> None:
        if self.requested:
            raise Cancelled


# Runs a command and returns its exit code; raises Cancelled
Runner = Callable[[list[str], Path, dict, Cancel], int]
# Runs a tool of an APK with this environment and keeps what it says; raises Cancelled
ToolRunner = Callable[[list[str], dict, Cancel], subprocess.CompletedProcess]


def watch_input(cancel: Cancel, descriptor: int) -> None:
    """Requests a cancel on a `cancel` line or at the end of the input. Reads the descriptor itself: a thread blocked in
    `sys.stdin` would hold its lock while the interpreter shuts down."""
    pending = b""
    while True:
        try:
            chunk = os.read(descriptor, STDIN_CHUNK)
        except OSError:
            chunk = b""
        if not chunk:
            break
        *lines, pending = (pending + chunk).split(b"\n")
        if any(line.strip() == CANCEL_WORD for line in lines):
            break
    cancel.request()


# --- processes ---------------------------------------------------------------------------------------------


def _descendants(roots: set[int]) -> set[int]:
    """The processes below `roots` (POSIX)."""
    listing = subprocess.run(["ps", "-A", "-o", "pid=,ppid="], capture_output=True, text=True)
    children: dict[int, list[int]] = {}
    for line in listing.stdout.splitlines():
        fields = line.split()
        if len(fields) == 2:
            children.setdefault(int(fields[1]), []).append(int(fields[0]))
    found: set[int] = set()
    pending = list(roots)
    while pending:
        for child in children.get(pending.pop(), []):
            if child not in found:
                found.add(child)
                pending.append(child)
    return found


def _signal(send: Callable[[int, int], None], target: int, number: int) -> bool:
    """`os.kill` or `os.killpg`; False when nothing is left to take the signal (macOS says EPERM for a group of zombies)."""
    try:
        send(target, number)
    except (ProcessLookupError, PermissionError):
        return False
    return True


def stop_tree(child: subprocess.Popen) -> None:
    """Ends `child` and everything it started, and returns when they are gone or have been killed."""
    if os.name == "nt":
        subprocess.run(["taskkill", "/T", "/F", "/PID", str(child.pid)], capture_output=True, creationflags=subprocess.CREATE_NO_WINDOW)
        child.wait()
        return
    # ninja gives each compiler a group of its own and ends them when it is told to. Every descendant is listed before the signal,
    # because an orphan can no longer be found from the child, so one that does not obey can still be killed
    tree = _descendants({child.pid})
    _signal(os.killpg, child.pid, signal.SIGTERM)
    deadline = time.monotonic() + KILL_GRACE_SECONDS
    while time.monotonic() < deadline:
        child.poll()  # reaps it: a zombie is still a member of the group
        if not _signal(os.killpg, child.pid, 0) and not any(_signal(os.kill, pid, 0) for pid in tree):
            return
        time.sleep(POLL_SECONDS)
    tree |= _descendants(tree | {child.pid})
    _signal(os.killpg, child.pid, signal.SIGKILL)
    for pid in tree:
        _signal(os.kill, pid, signal.SIGKILL)
    child.wait()


def _run_group(command: list[str], cancel: Cancel, **popen) -> subprocess.CompletedProcess:
    """Runs a command in a process group of its own and stops its whole tree on a cancel; `popen` goes to subprocess.Popen."""
    cancel.check()
    options = {"creationflags": subprocess.CREATE_NO_WINDOW} if os.name == "nt" else {"start_new_session": True}
    sys.stdout.flush()  # the child writes to the same place: what is said before it must be there first
    try:
        # No input: the script's own carries the cancel
        child = subprocess.Popen(command, stdin=subprocess.DEVNULL, **options, **popen)
    except FileNotFoundError as error:
        raise ExportError(f"{command[0]} is not on PATH") from error
    with child:
        try:
            while True:
                cancel.check()
                try:
                    output, errors = child.communicate(timeout=POLL_SECONDS)
                    break
                except subprocess.TimeoutExpired:
                    pass
        except BaseException:
            stop_tree(child)
            raise
    cancel.check()
    return subprocess.CompletedProcess(command, child.returncode, output, errors)


def run_child(command: list[str], cwd: Path, env: dict, cancel: Cancel) -> int:
    """Runs a command with this script's output."""
    return _run_group(command, cancel, cwd=cwd, env=env).returncode


def run_captured(command: list[str], env: dict, cancel: Cancel) -> subprocess.CompletedProcess:
    """Runs a command and keeps what it says, for the one who reads its failure."""
    return _run_group(command, cancel, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors="replace")


# --- the export --------------------------------------------------------------------------------------------


def say(line: str) -> None:
    print(line, flush=True)


def resolve_executable(executable: Path) -> tuple[Path, str]:
    """(project, target) of an app's executable in a build folder: the editor knows only the file it runs from."""
    executable = executable.resolve()
    if not executable.is_file():
        raise ExportError(f"no executable {executable}")
    if (executable.parent / package_desktop.MARKER_NAME).is_file():
        raise ExportError(f"{executable} belongs to an exported package, which cannot export: start the editor from a build of the app")
    for folder in executable.parents:
        cache = folder / CACHE_NAME
        if not cache.is_file():
            continue
        for line in cache.read_text(encoding="utf-8", errors="replace").splitlines():
            if line.startswith(CACHE_SOURCE_KEY):
                return Path(line.removeprefix(CACHE_SOURCE_KEY)), executable.name.removesuffix(".exe")
        raise ExportError(f"{cache} names no source folder")
    raise ExportError(f"no {CACHE_NAME} above {executable}: start the editor from a build of the app (a package cannot export)")


def preset_for(config: str, system: str) -> str:
    if system not in PRESET_PREFIXES:
        raise ExportError(f"no export preset for {system}: a desktop export is made on macOS or Windows (--preset names one)")
    return PRESET_PREFIXES[system] + config


def configure_command(preset: str, build_dir: Path, *definitions: str) -> list[str]:
    # -B: never the preset's own folder, which holds the program that may be running this export
    return ["cmake", "--preset", preset, "-B", str(build_dir), *definitions]


def build_commands(build_dir: Path, preset: str, target: str, platform_name: str, shader_dir: Path | None = None,
                   app_definitions: tuple[str, ...] = ()) -> list[list[str]]:
    """The commands of the steps `configure` and `build`; `shader_dir` is the cooked shaders of a web page."""
    # Web: the folder an earlier export left in the cache is cleared. Desktop: nothing of the tests is exported
    definitions = (WEB_CONTENT_DEFINITION, f"{WEB_SHADER_DEFINITION}{shader_dir}") if platform_name == WEB else ("-DENGINE_BUILD_TESTS=OFF",)
    commands = [
        configure_command(preset, build_dir, *definitions, *app_definitions),
        ["cmake", "--build", str(build_dir), "--target", target],
    ]
    return commands


def signer_of_the_app(env: dict, required: bool, security: package_app.Security) -> str | None:
    """The identity that signs the macOS app, or None with a line that says why it is signed ad hoc; `required` makes that a failure."""
    name = env.get(package_app.SIGNING_IDENTITY_VARIABLE) or package_app.SIGNING_IDENTITY
    try:
        identity = package_app.signing_identity(name, security)
    except package_app.PackageError as error:
        reason = " ".join(str(error).split())
    else:
        if identity:
            return identity
        reason = (f"{package_app.SIGNING_IDENTITY_VARIABLE} is {name}" if name == package_app.AD_HOC
                  else f"the keychain has no code signing identity {name!r}")
    if required:
        raise ExportError(f"--require-identity: {reason}")
    say(f"the app is signed ad hoc: {reason}")
    return None


def editor_bundle_name(project: Path, manifest_file: Path) -> str:
    """The bundle an export of the editor would make, for a dry run: a configure may not have written the manifest yet."""
    app_root = package_desktop.manifest_app_root(manifest_file) if manifest_file.is_file() else project
    own = editor_identity.read(app_root)
    return f"{own.name}.app" if own else package_app.BUNDLE_NAME


def is_data_project(args: argparse.Namespace) -> bool:
    """Whether `--project` names a project folder of data and not the CMake project of `--target`."""
    return args.project is not None and args.target is None


def check_data_project_form(args: argparse.Namespace, system: str) -> None:
    """Refuses what a project folder cannot be exported as."""
    if args.platform == WEB:
        if args.exclude_scene:
            raise ExportError("the page of a project folder takes every scene: --exclude-scene is for the app of a CMake project")
        if args.shader_dir:
            raise ExportError("the shaders of a project folder are cooked by the export, with its own: --shader-dir is for the app of "
                              "a CMake project")
        return
    if system not in PLAY_APP_SYSTEMS:
        raise ExportError("a project folder can be made into a desktop app on macOS or Windows; --platform web makes its page")
    if not (args.app and args.play):
        raise ExportError("for the desktop a project folder is exported as its own app: add --app --play")


def check_android_form(args: argparse.Namespace, system: str) -> None:
    """Refuses what cannot be made into an APK; --app and --play are refused with the command line."""
    if not is_data_project(args):
        raise ExportError("--platform android takes a project folder of data (--project, no --target and no --exe): an app of a "
                          "CMake project gets its APK from tools/mobile/apk_target.py")
    if system not in PLAY_APP_SYSTEMS and not args.host_player:
        raise ExportError("the APK of a project folder is made on macOS or Windows, or on another system out of a ready Android "
                          "player with a built desktop one (--android-player, --host-player)")
    if args.exclude_scene:
        raise ExportError("the APK of a project folder takes every scene: --exclude-scene is for the app of a CMake project")
    if args.shader_dir:
        raise ExportError("the shaders of a project folder are cooked by the export, with its own: --shader-dir is for the app of a "
                          "CMake project")


class Steps:
    """The commands and the step lines of one export: its build commands run in `project`, with the tools of `project`."""

    def __init__(self, project: Path, cancel: Cancel, runner: Runner, tool_runner: ToolRunner, dry_run: bool):
        self.project = project
        self.env = dev.tool_env(project)
        self.cancel = cancel
        self.runner = runner
        self.tool_runner = tool_runner
        self.dry_run = dry_run

    def run(self, command: list[str], cwd: Path) -> int:
        say(f"$ {subprocess.list2cmdline(command)}")
        return 0 if self.dry_run else self.runner(command, cwd, self.env, self.cancel)

    def run_step(self, step: str, command: list[str]) -> None:
        code = self.run(command, self.project)
        if code != 0:
            raise ExportError(f"{step} failed with exit code {code}")

    def announce(self, number: int) -> None:
        self.cancel.check()
        say(f"== step {number}/{len(STEPS)}: {STEPS[number - 1]}")

    def run_tool(self, command: list[str]) -> subprocess.CompletedProcess:
        say(f"$ {subprocess.list2cmdline(command)}")
        # The environment of this process, not the build's: finding the JDK puts JAVA_HOME there
        return self.tool_runner(list(command), dict(os.environ), self.cancel)


def host_player_executable(host: str) -> Path:
    """The desktop player of the preset `host`, which is built by now."""
    # The configure of the cook wrote its manifest
    return package_desktop.read_manifest(ENGINE_DIR / "build" / host / "export" / f"{data_project.PLAYER_TARGET}.json").executable


def check_project_copy(project: data_project.Project, player: Path, staged: Path, cooked: Path, run: package_desktop.Runner,
                       cancel: Cancel) -> None:
    """Copies the project into `staged` and has the desktop player `player` open and cook that copy into `cooked`: the content of a
    page or of an APK."""
    data_project.stage(project, staged, cancel.check)
    data_project.check_with_player(player, staged, cooked, run)


def warn_without_touch(staged: Path) -> None:
    unplayable = touch_controls.without_touch(staged, ENGINE_DIR)
    if unplayable:
        say(f"warning: no touch control for {', '.join(unplayable)}: on a phone nothing presses or moves them")


def build_player_page(page: Path, *, build_dir: Path, preset: str, system: str, dry_run: bool, run: package_desktop.Runner,
                      run_step: Callable[[str, list[str]], None], announce: Callable[[int], None] = lambda _number: None,
                      after_cook: Callable[[str], None] = lambda _host: None, package_options: tuple[str, ...] = ()) -> None:
    """Has `package.py` write into `page` the web page of the engine's player with no project in it: the release preset of the host
    cooks its shaders, then `preset` builds it in `build_dir`. `after_cook` gets that host preset, whose desktop player is built by
    then. A dry run writes no page."""
    target = data_project.PLAYER_TARGET
    try:
        host = shader_cook.host_preset(system)
        shader_dir = shader_cook.cook_shader_dir(ENGINE_DIR, target, host, run, dry_run)
    except shader_cook.ShaderCookError as error:
        raise ExportError(str(error)) from None
    after_cook(host)
    configure, build = build_commands(build_dir, preset, target, WEB, shader_dir, (BARE_PLAYER_DEFINITION,))
    run_step("configure", configure)
    announce(2)
    run_step("build", build)
    announce(3)
    if dry_run:
        return
    command = [sys.executable, str(package_web.PACKAGE_SCRIPT), str(build_dir / "bin"), str(page), "--app", target]
    if build_and_deploy.SINGLE_THREAD_SUFFIX in preset:
        command.append("--single-thread")
    run_step("package", [*command, *package_options])


def export_project_page(project: data_project.Project, out: Path, *, build_dir: Path, preset: str, system: str, dry_run: bool,
                        run: package_desktop.Runner, run_step: Callable[[str, list[str]], None], announce: Callable[[int], None],
                        cancel: Cancel) -> None:
    """The steps of a web export of a project folder, the first of them announced already: the desktop player cooks the shaders and
    checks a copy of the project, the player is built for the web with no project and web_project.py puts the copy beside it."""
    target = data_project.PLAYER_TARGET
    with tempfile.TemporaryDirectory(prefix=PAGE_TEMP_PREFIX) as temp:
        work = Path(temp)
        staged, cooked, page = work / "content", work / "cooked", work / "page"

        def check_project(host: str) -> None:
            if not dry_run:
                check_project_copy(project, host_player_executable(host), staged, cooked, run, cancel)

        build_player_page(page, build_dir=build_dir, preset=preset, system=system, dry_run=dry_run, run=run, run_step=run_step,
                          announce=announce, after_cook=check_project)
        if dry_run:
            say(f"would package {target} and the project into {out}")
            return
        web_project.package(project, page, staged, cooked, out, build_dir=build_dir, engine_dir=ENGINE_DIR, checkpoint=cancel.check)


def cook_player_on_host(system: str, run: package_desktop.Runner, dry_run: bool) -> tuple[str, Path]:
    """Has the release desktop preset of `system` build the player and cook its shaders: a phone has no shader tool. Returns that
    preset and the folder of the cook."""
    try:
        host = shader_cook.host_preset(system)
        return host, shader_cook.cook_shader_dir(ENGINE_DIR, data_project.PLAYER_TARGET, host, run, dry_run)
    except shader_cook.ShaderCookError as error:
        raise ExportError(str(error)) from None


def build_android_library(build_dir: Path, preset: str, run_step: Callable[[str, list[str]], None],
                          announce: Callable[[int], None]) -> None:
    """The steps `configure` and `build` of the player for Android; announces the one that follows."""
    configure, build = build_commands(build_dir, preset, data_project.PLAYER_TARGET, DESKTOP)
    run_step("configure", configure)
    announce(2)
    run_step("build", build)
    announce(3)


def export_android_app(project: data_project.Project, out: Path, *, release: bool, build_dir: Path, preset: str, system: str,
                       dry_run: bool, run: package_desktop.Runner, run_step: Callable[[str, list[str]], None],
                       announce: Callable[[int], None], cancel: Cancel,
                       run_tool: android_apk.Runner) -> None:
    """The steps of an APK of a project folder, the first of them announced already: the desktop player cooks the shaders and checks
    a copy of the project, the player is built for Android and android_project.py packs the two. `run_tool` runs a tool of the APK."""
    target = data_project.PLAYER_TARGET
    # All of this before the long builds: the settings, the key's folder and the tools are refused at once
    settings = android_project.read(project, ENGINE_DIR)
    key_folder = android_signing.key_folder()
    android_signing.check(key_folder, project.folder, out)
    tools = None if dry_run else android_project.find_tools()
    with tempfile.TemporaryDirectory(prefix=APK_TEMP_PREFIX) as temp:
        staged, cooked = Path(temp) / "content", Path(temp) / "cooked"
        host, _ = cook_player_on_host(system, run, dry_run)
        if not dry_run:
            check_project_copy(project, host_player_executable(host), staged, cooked, run, cancel)
            warn_without_touch(staged)
        build_android_library(build_dir, preset, run_step, announce)
        if dry_run:
            say(f"would pack {target} and the project into {out / (project.name + android_project.APK_SUFFIX)}, signed with the key "
                f"in {key_folder}")
            return
        app = android_apk.read_build(build_dir / "android" / f"{target}.json")
        key = android_signing.signing_key(key_folder, log=say)
        android_project.package(project, settings, app, staged, cooked, out, release=release, tools=tools, key=key,
                                build_dir=build_dir, engine_dir=ENGINE_DIR, runner=run_tool, checkpoint=cancel.check, log=say)


def export_app_from_player(project: data_project.Project, out: Path, *, player_file: Path, host_player: Path | None, build_dir: Path,
                           system: str, dry_run: bool, run: package_desktop.Runner, announce: Callable[[int], None],
                           cancel: Cancel) -> None:
    """The steps of an APK of a project folder out of a ready Android player, the first of them announced already: nothing is built
    for Android and no tool of its SDK runs. A desktop player, `host_player` or else the release one built here, checks and cooks a
    copy of the project."""
    # All of this before the build and the cook
    settings = android_project.read(project, ENGINE_DIR)
    player = android_player.read(player_file, ENGINE_DIR)
    key_folder = android_signing.key_folder()
    android_signing.check(key_folder, project.folder, out)
    if host_player is not None and not host_player.is_file():
        raise ExportError(f"there is no --host-player {host_player}")
    check_named_file_stays(out, "--android-player", player_file)
    if host_player is not None:
        check_named_file_stays(out, "--host-player", host_player)
    with tempfile.TemporaryDirectory(prefix=APK_TEMP_PREFIX) as temp:
        staged, cooked = Path(temp) / "content", Path(temp) / "cooked"
        host = None if host_player else cook_player_on_host(system, run, dry_run)[0]
        announce(2)
        if not dry_run:
            check_project_copy(project, host_player or host_player_executable(host), staged, cooked, run, cancel)
            warn_without_touch(staged)
        announce(3)
        if dry_run:
            say(f"would pack {player_file} and the project into {out / (project.name + android_project.APK_SUFFIX)}, signed with the "
                f"key in {key_folder}")
            return
        key = android_signing.signing_key(key_folder, log=say)
        android_project.package_from_player(project, settings, player, staged, cooked, out, key=key, build_dir=build_dir,
                                            engine_dir=ENGINE_DIR, checkpoint=cancel.check, log=say)


def make_android_player(args: argparse.Namespace, cancel: Cancel, runner: Runner, system: str, tool_runner: ToolRunner) -> Path:
    """Runs the steps of `android-player` and returns the player file."""
    if system not in PLAY_APP_SYSTEMS:
        raise ExportError("the Android player is made on macOS or Windows")
    out = (args.out.expanduser() if args.out else android_player.default_path(ENGINE_DIR)).resolve()
    # Before the long builds: a file the player would replace and a missing tool are told at once
    android_player.check_out(out)
    tools = None if args.dry_run else android_project.find_tools()
    preset = f"{ANDROID}-release"
    build_dir = ENGINE_DIR / "build" / "export" / (preset + PLAYER_BUILD_SUFFIX)
    steps = Steps(ENGINE_DIR, cancel, runner, tool_runner, args.dry_run)
    steps.announce(1)
    _, cooked = cook_player_on_host(system, steps.run, args.dry_run)
    build_android_library(build_dir, preset, steps.run_step, steps.announce)
    if args.dry_run:
        say(f"would write the Android player {out}")
        return out
    app = android_apk.read_build(build_dir / "android" / f"{data_project.PLAYER_TARGET}.json")
    android_player.write(out, app, cooked, tools=tools, engine_dir=ENGINE_DIR, runner=steps.run_tool, checkpoint=cancel.check, log=say)
    say(f"player: {out} ({out.stat().st_size / 1024 / 1024:.1f} MB)")
    return out


@contextlib.contextmanager
def carried_player(wanted: bool, *, system: str, dry_run: bool, run: package_desktop.Runner,
                   run_step: Callable[[str, list[str]], None]) -> Iterator[Path | None]:
    """The page an editor's app carries, in a temp folder that lasts as long as the block; None when it is not `wanted`. It is a
    release page whatever the app's --config: the Export window of a package offers no configuration."""
    if not wanted:
        yield None
        return
    preset = f"{WEB}-release{build_and_deploy.SINGLE_THREAD_SUFFIX}"
    with tempfile.TemporaryDirectory(prefix=PAGE_TEMP_PREFIX) as temp:
        page = Path(temp) / "page"
        build_player_page(page, build_dir=ENGINE_DIR / "build" / "export" / (preset + PLAYER_BUILD_SUFFIX), preset=preset,
                          system=system, dry_run=dry_run, run=run, run_step=run_step, package_options=("--no-compressed",))
        yield page


def check_named_file_stays(out: Path, option: str, named: Path) -> None:
    """Refuses a file the person named that lies where the export removes: an earlier package is replaceable, and the file would go
    with it."""
    for replaced in package_desktop.replaced_folders(out):
        if package_desktop.is_within(named, replaced):
            raise ExportError(f"the {option} file cannot lie in the output folder: {named} is inside {replaced}, which the export "
                              f"removes")


def export(args: argparse.Namespace, cancel: Cancel, runner: Runner, system: str, emsdk_dir: Path,
           otool: package_app.Otool, imports: package_windows.Imports, security: package_app.Security,
           tool_runner: ToolRunner) -> Path:
    """Runs the steps of `build` and returns the package folder."""
    android = args.platform == ANDROID
    if android:
        check_android_form(args, system)
    elif is_data_project(args):
        check_data_project_form(args, system)
    carries_android = args.app and args.android_player is not None
    if (args.chat or args.zip_name is not None or args.require_identity or args.web_player or carries_android) and system != MAC_APP_SYSTEM:
        raise ExportError("--chat, --zip-name, --require-identity, --web-player and --app --android-player are the macOS app's")
    if args.arch is not None and system != MAC_APP_SYSTEM:
        raise ExportError("--arch is the macOS app's")
    architecture = args.arch or package_app.DEFAULT_ARCHITECTURE
    if args.play and system not in PLAY_APP_SYSTEMS:
        raise ExportError("--app --play makes an app's own app, on macOS or Windows")
    if args.app and system not in APP_PRESETS:
        raise ExportError("--app makes the editor's package for the host, on macOS or Windows")
    data = None
    if args.exe:
        project, target = resolve_executable(args.exe)
    elif is_data_project(args):
        data = data_project.read_project(args.project)
        # What is built is the engine's player; the project only names the app and fills it
        project, target = ENGINE_DIR, data_project.PLAYER_TARGET
    else:
        project, target = args.project.resolve(), args.target
    if not project.is_dir():
        raise ExportError(f"no project folder {project}")
    web = args.platform == WEB
    project_page = web and data is not None
    if project_page:
        # One page for every host: a plain static server, with no isolation headers, is enough
        preset = args.preset or f"{WEB}-{args.config}{build_and_deploy.SINGLE_THREAD_SUFFIX}"
    elif args.app and not args.play:
        preset = args.preset or APP_PRESETS[system][args.config]
    elif android:
        preset = args.preset or f"{ANDROID}-{args.config}"
    else:
        preset = args.preset or (f"{WEB}-{args.config}" if web else preset_for(args.config, system))
    if args.app:
        # Only the editor's Windows build defines BE_WITH_EDITOR, so only there the plain build needs a folder of its own
        suffix = PLAY_BUILD_SUFFIX if args.play and system == "Windows" else APP_BUILD_SUFFIX
        # A CMake cache holds one processor; the default's folder has no mark of it
        if system == MAC_APP_SYSTEM and architecture != package_app.DEFAULT_ARCHITECTURE:
            suffix += f"-{architecture}"
    else:
        suffix = PLAYER_BUILD_SUFFIX if project_page or android else ""
    build_dir = project / "build" / "export" / (preset + suffix)
    name = f"{target}-app" if args.app else f"{target}-{WEB}-{args.config}" if web else f"{target}-{args.config}"
    default_out = project / "dist" / name
    if data:
        kind = f"{args.platform}-{args.config}" if web or android else "app"
        default_out = data.folder / "dist" / f"{data.name}-{kind}"
    out = (args.out.expanduser() if args.out else default_out).resolve()
    # Every export replaces its output folder, and nothing makes the person's key a second time
    android_signing.check_output(android_signing.key_folder(), out)
    if data:
        (web_project if web else data_project).check_output(data, out, project, build_dir)
        if system == "Windows" and android:
            data_project.check_windows_name(data)
        elif system == "Windows" and not web:
            data_project.check_windows(data)
    manifest_file = build_dir / "export" / f"{target}.json"
    without = f" without the scenes {', '.join(args.exclude_scene)}" if args.exclude_scene else ""
    steps = Steps(project, cancel, runner, tool_runner, args.dry_run)
    run, run_step, announce = steps.run, steps.run_step, steps.announce

    identity = None
    if args.app and system == MAC_APP_SYSTEM and not args.dry_run:
        # Before the long build: a machine without the certificate is told at once
        identity = signer_of_the_app(steps.env, args.require_identity, security)
    android_carried = None
    if carries_android:
        # Before the long build too: a player of another commit is refused at once
        player_file = args.android_player.expanduser().resolve()
        android_carried = functools.partial(android_player.unpack, android_player.read(player_file, ENGINE_DIR))
        check_named_file_stays(out, "--android-player", player_file)

    announce(1)
    if (web or args.web_player) and not args.dry_run and not build_and_deploy.is_sdk_installed(emsdk_dir):
        raise ExportError(build_and_deploy.SDK_MISSING_MESSAGE)
    if project_page:
        export_project_page(data, out, build_dir=build_dir, preset=preset, system=system, dry_run=args.dry_run, run=run,
                            run_step=run_step, announce=announce, cancel=cancel)
        return out
    if android and args.android_player:
        host_player = args.host_player.expanduser().resolve() if args.host_player else None
        export_app_from_player(data, out, player_file=args.android_player.expanduser().resolve(), host_player=host_player,
                               build_dir=build_dir, system=system, dry_run=args.dry_run, run=run, announce=announce, cancel=cancel)
        return out
    if android:
        export_android_app(data, out, release=args.config == "release", build_dir=build_dir, preset=preset, system=system,
                           dry_run=args.dry_run, run=run, run_step=run_step, announce=announce, cancel=cancel,
                           run_tool=steps.run_tool)
        return out
    shader_dir = None
    if web:
        # The page has no shader tools: a desktop build of the game cooks them first, in the project's own build folder of that preset
        try:
            if args.shader_dir:
                shader_dir = args.shader_dir.resolve()
                shader_cook.check_cooked(shader_dir, target)
            else:
                shader_dir = shader_cook.cook_shader_dir(project, target, shader_cook.host_preset(system), run, args.dry_run)
        except shader_cook.ShaderCookError as error:
            raise ExportError(str(error)) from None
    app_definitions = APP_DEFINITIONS[system] if args.app else ()
    if args.app and system == MAC_APP_SYSTEM:
        app_definitions += (f"-DCMAKE_OSX_ARCHITECTURES={architecture}",)
    if args.play:
        app_definitions = tuple(definition for definition in app_definitions if definition != EDITOR_DEFINITION)
    configure, build = build_commands(build_dir, preset, target, args.platform, shader_dir, app_definitions)
    run_step("configure", configure)
    if args.app and not args.play and system == MAC_APP_SYSTEM and not args.dry_run:
        # The configure wrote the manifest: a file that is refused is refused before the long build
        editor_identity.read(package_desktop.manifest_app_root(manifest_file))
    if web:
        content = build_dir / package_web.CONTENT_FOLDER
        if not args.dry_run:
            # The configure wrote the manifest: a folder that is refused is refused before the long build
            manifest = package_web.read_manifest(manifest_file)
            package_web.check_output(out, manifest, project, build_dir)
        if args.exclude_scene:
            if args.dry_run:
                say(f"would copy the config/ folders into {content}{without}")
            else:
                package_web.stage_content(manifest, content, args.exclude_scene, cancel.check)
            run_step("configure", configure_command(preset, build_dir, WEB_CONTENT_DEFINITION + content.as_posix(),
                                                    f"{WEB_SHADER_DEFINITION}{shader_dir}"))

    announce(2)
    run_step("build", build)

    with carried_player(args.web_player, system=system, dry_run=args.dry_run, run=run, run_step=run_step) as player_page:
        announce(3)
        if args.dry_run and not args.app:
            say(f"would package {target} into {out}{without}")
        elif args.dry_run:
            if args.play:
                app = data.name if data else target
                app_name = app if system == "Windows" else f"{app}.app"
            elif system == "Windows":
                app_name = package_windows.APP_FOLDER
            else:
                app_name = editor_bundle_name(project, manifest_file)
            say(f"would package {target} into {out / app_name} and its zip")
        elif data and system == "Windows":
            data_project.package_windows_app(data, manifest_file, out, release=args.config == "release", runner=run, imports=imports,
                                             checkpoint=cancel.check)
        elif data:
            data_project.package(data, manifest_file, out, release=args.config == "release", runner=run, otool=otool, checkpoint=cancel.check,
                                 identity=identity, archive_name=args.zip_name, architecture=architecture)
        elif args.app and system == "Windows":
            package_windows.package(manifest_file, out, project_dir=project, runner=run, imports=imports, release_url=args.release_url,
                                    checkpoint=cancel.check, play=args.play, release=args.config == "release")
        elif args.app:
            package_app.package(manifest_file, out, project_dir=project, runner=run, otool=otool, play=args.play,
                                release=args.config == "release", release_url=args.release_url, chat=args.chat, archive_name=args.zip_name,
                                checkpoint=cancel.check, identity=identity, web_player=player_page, android_player=android_carried,
                                architecture=architecture)
        elif web:
            package_web.package(manifest_file, out, target=target, single_thread=build_and_deploy.SINGLE_THREAD_SUFFIX in preset,
                                project_dir=project, app_file=project / build_and_deploy.APP_FILE, runner=run, checkpoint=cancel.check)
        else:
            package_desktop.package(manifest_file, out, release=args.config == "release", project_dir=project, runner=run,
                                    checkpoint=cancel.check, excluded_scenes=args.exclude_scene)
    if args.app and system == "Windows" and not args.dry_run:
        say(UNSIGNED_WINDOWS_NOTE)
    return out


# --- run and serve -----------------------------------------------------------------------------------------


def read_marker(package_dir: Path) -> tuple[Path, str]:
    """(folder, first line of its marker) of an exported package: the file it starts with."""
    folder = package_dir.resolve()
    marker = folder / package_desktop.MARKER_NAME
    if not marker.is_file():
        raise ExportError(f"{folder} is no exported package (no {package_desktop.MARKER_NAME})")
    lines = marker.read_text(encoding="utf-8").splitlines()
    return folder, lines[0].strip() if lines else ""


def launch(package_dir: Path) -> Path:
    """Starts the app of a package, in its folder and on its own: it lives on after this script."""
    folder, name = read_marker(package_dir)
    if name == package_web.INDEX_NAME:
        raise ExportError(f"{folder} is a web package: serve it with `export.py serve --dir`")
    if name.endswith(android_project.APK_SUFFIX):
        raise ExportError(f"{folder} is an Android app, which runs on a phone: install {folder / name} there with `adb install -r`")
    # An app starts what its own config says: the editor, or the game
    is_app = package_app.is_bundle_executable(name) or package_windows.is_app_executable(name)
    if not name or (Path(name).name != name and not is_app) or not (folder / name).is_file():
        raise ExportError(f"{folder / package_desktop.MARKER_NAME} names no executable of the package: {name!r}")
    options = ({"creationflags": subprocess.DETACHED_PROCESS | subprocess.CREATE_NEW_PROCESS_GROUP} if os.name == "nt"
               else {"start_new_session": True})
    try:
        subprocess.Popen([str(folder / name), *([] if is_app else ["--play"])], cwd=folder, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL, **options)
    except OSError as error:
        raise ExportError(f"cannot start {folder / name}: {error}") from error
    return folder


def serve(package_dir: Path, port: int, cancel: Cancel, opener: Callable[[str], object] | None) -> None:
    """Serves a web package until the cancel, which it raises. `opener` gets the address once the server listens."""
    folder, name = read_marker(package_dir)
    if name != package_web.INDEX_NAME or not (folder / name).is_file():
        raise ExportError(f"{folder} is no web package: a desktop one starts with `export.py run --dir`")
    isolation, _ = web_server.decide_cross_origin_isolation(None, None, folder)
    try:
        # Only these arguments: no password, sign-in or match store, whatever the environment of a deploy says
        server = web_server.make_server(folder, SERVE_HOST, port, isolation, quiet=True)
    except (OSError, OverflowError) as error:
        raise ExportError(f"cannot serve on port {port}: {error}") from error
    thread = threading.Thread(target=server.serve_forever, kwargs={"poll_interval": POLL_SECONDS}, daemon=True)
    thread.start()
    try:
        url = f"http://{SERVE_HOST}:{server.server_address[1]}/"
        say(SERVE_LINE + url)
        if opener:
            try:
                opened = opener(url)
            except Exception as error:
                say(f"cannot open a browser ({error}): open {url} yourself")
            else:
                if not opened:
                    say(f"no browser opened: open {url} yourself")
        while True:
            cancel.check()
            time.sleep(POLL_SECONDS)
    finally:
        server.shutdown()
        server.server_close()


# --- command line ------------------------------------------------------------------------------------------


def parse_arguments(argv: list[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Export an app into a folder that runs by itself, for the desktop, the web or an "
                                     "Android phone.")
    commands = parser.add_subparsers(dest="command", required=True)
    build = commands.add_parser("build", help="build the app and package it")
    source = build.add_mutually_exclusive_group(required=True)
    source.add_argument("--exe", type=Path, help="the app's executable in a build folder: names the project and the target")
    source.add_argument("--project", type=Path, help="the CMake project of the app (with --target), or a project folder of data "
                        f"({package_app.PROJECT_MANIFEST}), which BagiPlayer is made into an app with (--app --play, macOS or "
                        "Windows), a web page (--platform web) or an APK (--platform android)")
    build.add_argument("--target", help="the app executable's target (with --project)")
    build.add_argument("--config", required=True, choices=("debug", "release"))
    build.add_argument("--platform", choices=(DESKTOP, WEB, ANDROID), default=DESKTOP, help="what to export for (default desktop); "
                       "android is for a project folder and needs the Android SDK, NDK and a JDK, or --android-player")
    build.add_argument("--android-player", type=Path, metavar="FILE", help="a ready Android player (made by `android-player`): with "
                       "--platform android and --config release the project is put into it, with no Android SDK and no JDK; with --app, "
                       "the editor's of the engine's BagiPlayer, on macOS, the app carries it")
    build.add_argument("--host-player", type=Path, metavar="EXE", help="with --android-player: a built desktop BagiPlayer of this "
                       "checkout that checks and cooks the project, so that nothing is built (default: this OS's release preset "
                       "builds one)")
    build.add_argument("--out", type=Path, help="the package folder (default <project>/dist/<target>-[web-|android-]<config>, the target "
                       "of a project folder being its name)")
    build.add_argument("--preset", help="the configure preset (default: the host's Ninja preset of --config, or web-<config>, "
                       "web-<config>-single-thread for a project folder, android-<config>)")
    build.add_argument("--shader-dir", type=Path, help="web: a folder a desktop cook wrote (<desktop build>/cooked/<target>): its shaders go "
                       "into the page and no cook is run (default: this OS's release preset cooks <target>Cook first)")
    build.add_argument("--app", action="store_true", help="make the editor as one download for this system, macOS (BagiEngine.app, or the "
                       "name the app gives in macos/editor.json) or Windows (a BagiEngine folder), and a zip of it (default folder "
                       "<project>/dist/<target>-app)")
    build.add_argument("--play", action="store_true", help="with --app: make the app's own app, <target>.app on macOS, a <target> "
                       "folder on Windows, not the editor")
    build.add_argument("--release-url", metavar="URL", help="with --app: the https:// or file:// address the app asks for a newer release")
    build.add_argument("--arch", choices=package_app.ARCHITECTURES, help="with --app, on macOS: the processor the app is built for "
                       f"(default {package_app.DEFAULT_ARCHITECTURE}; x86_64 is an Intel Mac's)")
    build.add_argument("--chat", action="store_true", help="with --app, the editor's: it opens the Chat workspace")
    build.add_argument("--zip-name", metavar="NAME", help="with --app: the file name of the zip (default BagiEngine-<version>-macos-<arch>.zip)")
    build.add_argument("--web-player", action="store_true", help="with --app, the editor's of the engine's BagiPlayer, on macOS: the app "
                       "carries the ready web player, which needs the Emscripten SDK")
    build.add_argument("--require-identity", action="store_true", help="with --app, on macOS: fail when the keychain lacks the signing "
                       "identity, instead of signing ad hoc")
    build.add_argument("--exclude-scene", action="append", default=[], metavar="NAME",
                       help="a scene of SceneConfig.xml the package leaves out; once per scene")
    build.add_argument("--cancel-on-stdin-close", action="store_true", help="give up on a `cancel` line or the end of stdin")
    build.add_argument("--dry-run", action="store_true", help="print the commands and the folder; run and write nothing")
    player = commands.add_parser("android-player", help="make the ready Android player of this checkout: everything an APK needs but "
                                 "the project (needs the Android SDK, NDK and a JDK)")
    player.add_argument("--out", type=Path, help="the player file (default <engine>/dist/BagiAndroidPlayer-<version>.zip)")
    player.add_argument("--cancel-on-stdin-close", action="store_true", help="give up on a `cancel` line or the end of stdin")
    player.add_argument("--dry-run", action="store_true", help="print the commands and the file; run and write nothing")
    run = commands.add_parser("run", help="start an exported desktop app")
    run.add_argument("--dir", type=Path, required=True, help="the package folder")
    web = commands.add_parser("serve", help="serve an exported web app on this machine until cancelled")
    web.add_argument("--dir", type=Path, required=True, help="the web package folder")
    web.add_argument("--port", type=int, default=0, help="the port (default 0: a free one)")
    web.add_argument("--open", action="store_true", help="open the page in the system browser")
    web.add_argument("--cancel-on-stdin-close", action="store_true", help="stop on a `cancel` line or the end of stdin")
    args = parser.parse_args(argv)
    if args.command == "build" and args.target and not args.project:
        build.error("--target goes with --project")
    if args.command == "build" and is_data_project(args) and not (args.project / package_app.PROJECT_MANIFEST).is_file():
        build.error(f"--project needs --target, unless its folder is a project with a {package_app.PROJECT_MANIFEST}")
    if args.command == "build":
        engine_editor = (args.app and not args.play and args.target == data_project.PLAYER_TARGET
                         and args.project.is_dir() and args.project.samefile(ENGINE_DIR))
        if args.android_player and args.app:
            if not engine_editor:
                build.error(f"--app --android-player is the engine's editor: --project <the engine> --target {data_project.PLAYER_TARGET}, "
                            "without --play")
        elif args.android_player:
            if args.platform != ANDROID:
                build.error("--android-player goes with --platform android or --app")
            if args.config != "release":
                build.error("--android-player goes with --config release: the player holds release libraries")
            if args.preset:
                build.error("--android-player builds nothing for Android and takes no --preset")
        if args.host_player and (args.app or not args.android_player):
            build.error("--host-player goes with --platform android --android-player")
        if args.app and args.platform != DESKTOP:
            build.error("--app is a desktop package")
        if args.app and args.exclude_scene:
            build.error("--app takes no --exclude-scene")
        if args.play and not args.app:
            build.error("--play goes with --app")
        if args.play and args.release_url is not None:
            build.error("--release-url is the editor's: an app's macOS app asks for no newer release")
        if args.chat and (not args.app or args.play):
            build.error("--chat goes with --app, the editor's: an app's macOS app only starts the app")
        if args.arch is not None and not args.app:
            build.error("--arch goes with --app")
        if args.require_identity and not args.app:
            build.error("--require-identity goes with --app")
        if args.web_player:
            if not args.app or args.play:
                build.error("--web-player goes with --app, the editor's")
            if not engine_editor:
                build.error(f"--web-player is the engine's editor: --project <the engine> --target {data_project.PLAYER_TARGET}")
        if args.zip_name is not None:
            if not args.app:
                build.error("--zip-name goes with --app")
            try:
                package_app.check_zip_name(args.zip_name)
            except package_desktop.PackageError as error:
                build.error(str(error))
        if args.release_url is not None:
            if not args.app:
                build.error("--release-url goes with --app")
            try:
                package_app.check_release_url(args.release_url)
            except package_desktop.PackageError as error:
                build.error(str(error))
    return args


def main(argv: list[str] | None = None, *, runner: Runner = run_child, system: str | None = None,
         emsdk_dir: Path = build_and_deploy.EMSDK_DIR, opener: Callable[[str], object] = webbrowser.open,
         otool: package_app.Otool = package_app.otool_output,
         imports: package_windows.Imports = pe_imports.imported_libraries,
         security: package_app.Security = package_app.security_output, tool_runner: ToolRunner = run_captured) -> int:
    args = parse_arguments(argv)
    cancel = Cancel()
    previous = {}
    if args.command != "run":
        previous = {number: signal.signal(number, cancel.request) for number in (signal.SIGINT, signal.SIGTERM)}
        if args.cancel_on_stdin_close:
            threading.Thread(target=watch_input, args=(cancel, 0), daemon=True).start()
    try:
        if args.command == "run":
            folder = launch(args.dir)
        elif args.command == "serve":
            serve(args.dir, args.port, cancel, opener if args.open else None)  # ends only by raising
        elif args.command == "android-player":
            folder = make_android_player(args, cancel, runner, system or platform.system(), tool_runner)
        else:
            folder = export(args, cancel, runner, system or platform.system(), emsdk_dir, otool, imports, security, tool_runner)
    except Cancelled:
        say(RESULT_CANCELLED)
        return EXIT_CANCELLED
    except Exception as error:
        if not isinstance(error, (ExportError, package_desktop.PackageError, scenes.SceneError, android_apk.ApkError)):
            traceback.print_exc()
            sys.stderr.flush()
        say(RESULT_FAILED + " ".join(str(error).split()))  # one line, whatever the message holds
        return EXIT_FAILED
    finally:
        for number, handler in previous.items():
            signal.signal(number, handler)
    say(RESULT_OK + str(folder))
    return EXIT_OK


if __name__ == "__main__":
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8", errors="replace")  # the editor reads UTF-8, whatever the system's code page
    sys.exit(main())
