"""Smoke test of the Windows zip of a game, on BagiDemo (ctest BagiDemoWindowsPlaySmoke); tools/export/CLAUDE.md, "An app's Windows package".

    python tools/demo/tests/demo_windows_play_smoke.py                       # makes the zip: export.py --config release --app --play
    python tools/demo/tests/demo_windows_play_smoke.py --zip BagiDemo-windows-x64.zip   # takes a zip that exists

The zip is made by the real export, so what runs is the release executable of the game (a Debug build always serves the control API, and only
a release build holds the refusal). The first run is a full release build in `build/export/`, which takes many minutes. The zip is unpacked
into a temp folder and run as on a friend's PC: the package folder as the working folder, an empty PATH, no VULKAN_SDK and its per-user
folder in the temp folder. A start without flags opens a window, logs the Play run mode and no Warning or Error, goes on until its log
shows it, closes on WM_CLOSE (no control API: the release game has none) and exits with 0; its engine.log lies in the user folder and the
package folder is byte for byte as unpacked. `--control` and `--mcp` end non-zero with a line in the log and listen on nothing. A second
start with the Vulkan driver hidden draws with the SDL renderer and logs that its 3D start scene cannot be drawn. Both starts read the game's
stderr, not engine.log: it has every line as the game delivers it, engine.log holds the last ones back in a buffer. The executable has the
engine's version and an icon.
Exit codes as tools/control/tests/smoke.py: 0 passed, 1 failed, 77 skipped (not Windows, no desktop, no slangc or Vulkan loader, no zip).
"""

import argparse
import ctypes
import hashlib
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zipfile
from collections.abc import Callable
from ctypes import wintypes
from pathlib import Path

ENGINE_DIR = Path(os.environ["BAGI_ENGINE_DIR"]) if "BAGI_ENGINE_DIR" in os.environ else Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ENGINE_DIR / "tools" / "control"))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "control" / "tests"))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "export"))

import app_process  # noqa: E402
import package_app  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, SmokeFailure, check  # noqa: E402

TARGET = "BagiDemo"
ZIP_NAME = f"{TARGET}-windows-x64.zip"
EXPORT_TIMEOUT_SECONDS = 2700.0  # a full release build of the engine
START_TIMEOUT_SECONDS = 60.0  # generous: ctest runs several tests at a time
WINDOW_TIMEOUT_SECONDS = 30.0
CLOSE_TIMEOUT_SECONDS = 30.0
REFUSAL_TIMEOUT_SECONDS = 60.0
POLL_SECONDS = 0.1
SETTLE_SECONDS = 1.0  # default of play_and_close for tools/player's smoke, which reads engine.log
LOG_NAME = "engine.log"
LOG_TAIL_LINES = 30
WM_CLOSE = 0x0010
SM_CMONITORS = 80
# What a program keeps of the environment a person's PC gives it; the developer's tools, PATH and the SDK are gone
KEPT_VARIABLES = ("SystemRoot", "SystemDrive", "windir", "TEMP", "TMP", "USERPROFILE", "APPDATA", "LOCALAPPDATA")

RUN_MODE_LINE = "Run mode: Play"
FALLBACK_LINE = "drawing with the fallback 'SDLRendererBackend'"
SDL_RENDERER_LINE = "SDLRendererBackend: renderer '"
REFUSED_FLAGS = {"--control": "Control API: not available in this build", "--mcp": "MCP: not available in this build"}
# A PC with no sound output is no fault of the package
NO_SOUND_LINES = ("SDLAudioBackend: no playback device", "Audio: the backend did not open an output")
# What the Vulkan driver hidden costs on the way to the SDL renderer: the window is made again without the Vulkan flag, the Vulkan backend
# says so and the fabric names the fallback
NO_DRIVER_LINES = ("[SDLMainWindow] cannot create the window with SDL_WINDOW_VULKAN", "VulkanRendererBackend: SDL_Window was not created with SDL_WINDOW_VULKAN",
                   "ApplicationConfig: renderer 'VulkanRendererBackend' cannot start on this machine")
# The SDL renderer has no GPU device, so nothing of the 3D start scene is drawn and the engine says so as an Error behind a real window.
# The scene and the reason are part of the match: a model or a render that failed logs `cannot draw in 3D:` too and must fail the run
NO_3D_LINE = "Scene 'DemoShowcase': cannot draw in 3D: the SDL 2D renderer has no depth buffer"
# The NVIDIA OpenGL driver crashes when the loader of Vulkan lists no driver (it asks the loader itself), which a PC without any driver has
# no OpenGL driver to do, so the run with the driver hidden has SDL draw in software
SOFTWARE_RENDERER = {"SDL_RENDER_DRIVER": "software"}


class Skipped(Exception):
    pass


def skip_reason() -> str | None:
    if sys.platform != "win32":
        return "a Windows package"
    if ctypes.windll.user32.GetSystemMetrics(SM_CMONITORS) < 1:
        return "no desktop to open a window on"
    return None


def find_export_tools() -> None:
    """The export cooks shaders with slangc and ships the Vulkan loader: without them it is refused, which is no fault of the game."""
    sdk = os.environ.get("VULKAN_SDK")
    sdk_tool = Path(sdk) / "Bin" / "slangc.exe" if sdk else None
    if not shutil.which("slangc") and not (sdk_tool and sdk_tool.is_file()):
        raise Skipped("slangc is not installed (the Vulkan SDK)")
    loader = ENGINE_DIR / "external" / "Vulkan-Loader" / "Windows" / "Bin" / "vulkan-1.dll"
    if not loader.is_file() and not (sdk and (Path(sdk) / "Bin" / "vulkan-1.dll").is_file()):
        raise Skipped(f"there is no Vulkan loader to ship: {loader} (external/Vulkan-Loader/README.md)")


def make_zip(work: Path) -> Path:
    out = work / "dist"
    command = [sys.executable, str(ENGINE_DIR / "tools" / "export" / "export.py"), "build", "--project", str(ENGINE_DIR), "--target", TARGET,
               "--config", "release", "--app", "--play", "--out", str(out)]
    print(f"$ {subprocess.list2cmdline(command)}", flush=True)
    try:
        code = subprocess.run(command, timeout=EXPORT_TIMEOUT_SECONDS).returncode
    except subprocess.TimeoutExpired as error:
        raise SmokeFailure(f"the export did not end in {EXPORT_TIMEOUT_SECONDS:g} s") from error
    check(code == 0, f"the export failed with exit code {code}: its report is above")
    return out / ZIP_NAME


def unpack(archive: Path, work: Path, folder: str = TARGET) -> Path:
    """The package folder `folder` of the zip, in a folder of the temp one."""
    with zipfile.ZipFile(archive) as opened:
        names = opened.namelist()
        outside = [name for name in names if name.split("/")[0] != folder]
        check(not outside, f"{archive.name} holds files outside {folder}/: {outside[:5]}")
        opened.extractall(work / "unpacked")
    return work / "unpacked" / folder


def check_layout(package: Path) -> Path:
    exe = package / f"{TARGET}.exe"
    marker = (package / "bagi-package.txt").read_text(encoding="utf-8").splitlines()
    check(marker == [exe.name, "app"], f"the marker of the package holds {marker}")
    for name in (exe.name, "vulkan-1.dll", "THIRD_PARTY_NOTICES.txt", "content/engine/config", "content/app/config", "content/app/assets",
                 "content/platform/config/ApplicationConfig.xml"):
        check((package / name).exists(), f"the package has no {name}")
    check(not (package / "content" / "app" / "templates").exists(), "the package ships the templates of new projects")
    platform = (package / "content" / "platform" / "config" / "ApplicationConfig.xml").read_text(encoding="utf-8")
    check('mode="Play"' in platform, "the platform config does not start in the Play mode")
    return exe


def read_version(exe: Path, string_name: str) -> str:
    """The string `string_name` of the executable's version resource."""
    library = ctypes.WinDLL("version")
    library.GetFileVersionInfoSizeW.argtypes = [wintypes.LPCWSTR, ctypes.POINTER(wintypes.DWORD)]
    library.GetFileVersionInfoW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p]
    library.VerQueryValueW.argtypes = [ctypes.c_void_p, wintypes.LPCWSTR, ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(wintypes.UINT)]
    size = library.GetFileVersionInfoSizeW(str(exe), None)
    check(size > 0, f"{exe.name} has no version resource")
    data = ctypes.create_string_buffer(size)
    check(bool(library.GetFileVersionInfoW(str(exe), 0, size, data)), f"cannot read the version resource of {exe.name}")
    translation, length = ctypes.c_void_p(), wintypes.UINT()
    check(bool(library.VerQueryValueW(data, "\\VarFileInfo\\Translation", ctypes.byref(translation), ctypes.byref(length))), "no translation")
    language, codepage = struct.unpack("<HH", ctypes.string_at(translation, 4))
    value = ctypes.c_void_p()
    key = f"\\StringFileInfo\\{language:04x}{codepage:04x}\\{string_name}"
    check(bool(library.VerQueryValueW(data, key, ctypes.byref(value), ctypes.byref(length))), f"{exe.name} has no {string_name}")
    return ctypes.wstring_at(value.value, length.value).rstrip("\0")


def count_icons(exe: Path) -> int:
    shell = ctypes.WinDLL("shell32")
    shell.ExtractIconExW.argtypes = [wintypes.LPCWSTR, ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p, wintypes.UINT]
    return shell.ExtractIconExW(str(exe), -1, None, None, 0)


def check_executable(exe: Path) -> None:
    expected = package_app.engine_version(ENGINE_DIR)
    version = read_version(exe, "ProductVersion")
    check(version == expected, f"{exe.name} has the version {version}, the engine's is {expected}")
    check(count_icons(exe) >= 1, f"{exe.name} has no icon")


def snapshot(root: Path) -> dict[str, tuple[int, str]]:
    result = {}
    for path in sorted(root.rglob("*")):
        if path.is_file():
            result[path.relative_to(root).as_posix()] = (path.stat().st_size, hashlib.sha256(path.read_bytes()).hexdigest())
    return result


def check_untouched(package: Path, before: dict[str, tuple[int, str]], what: str) -> None:
    after = snapshot(package)
    changed = sorted(name for name in before.keys() | after.keys() if before.get(name) != after.get(name))
    check(not changed, f"{what} changed files of the package: {changed[:10]}")


def friend_environment(user: Path, extra: dict[str, str] | None = None) -> dict[str, str]:
    """What a friend's PC gives the program: no PATH, no SDK, no Python and a user folder in the temp one."""
    environment = {name: os.environ[name] for name in KEPT_VARIABLES if name in os.environ}
    environment["PATH"] = ""
    environment["BAGI_PACKAGE_USER_DIR"] = str(user)
    environment.update(extra or {})
    return environment


def hide_vulkan_driver(work: Path) -> dict[str, str]:
    """The loader is there (it is in the package), no driver is: a json that lists none, as a PC without a GPU driver sees."""
    no_driver = work / "no-vulkan-driver.json"
    no_driver.write_text('{"file_format_version": "1.0.0"}', encoding="utf-8")
    return {"VK_DRIVER_FILES": str(no_driver), "VK_ICD_FILENAMES": str(no_driver), **SOFTWARE_RENDERER}


def read_log(user: Path) -> str:
    log = user / LOG_NAME
    return log.read_text(encoding="utf-8", errors="replace") if log.is_file() else ""


def problems_of(log: Path, allowed: tuple[str, ...]) -> list[str]:
    return [line for line in app_process.log_problems(log) if not any(known in line for known in allowed)] if log.is_file() else []


class Game:
    """One run of the packaged executable where a double click starts it: the package folder as the working folder."""

    def __init__(self, exe: Path, user: Path, work: Path, environment: dict[str, str], flags: list[str]):
        self.user = user
        self.output = work / f"output-{len(list(work.glob('output-*')))}.txt"
        (user / LOG_NAME).unlink(missing_ok=True)
        with open(self.output, "wb") as output:
            self.process = subprocess.Popen([str(exe), *flags], cwd=exe.parent, env=environment, stdout=output, stderr=subprocess.STDOUT)

    def read_output(self) -> str:
        return self.output.read_text(encoding="utf-8", errors="replace")

    def tail(self) -> str:
        log = "\n".join(read_log(self.user).splitlines()[-LOG_TAIL_LINES:])
        output = self.read_output().strip()
        return f"--- {LOG_NAME} (tail) ---\n{log}\n--- output ---\n{output[-2000:]}"

    def wait_until(self, condition: Callable[[], bool], timeout: float) -> bool:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if condition():
                return True
            if self.process.poll() is not None:
                return condition()
            time.sleep(POLL_SECONDS)
        return condition()

    def windows(self) -> list[int]:
        """The visible top-level windows of the process."""
        found: list[int] = []
        user32 = ctypes.windll.user32

        @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
        def collect(handle, _parameter):
            owner = wintypes.DWORD()
            user32.GetWindowThreadProcessId(handle, ctypes.byref(owner))
            if owner.value == self.process.pid and user32.IsWindowVisible(handle):
                found.append(handle)
            return True

        user32.EnumWindows(collect, 0)
        return found

    def close(self) -> int:
        """Closes its windows as the person does and gives the exit code."""
        for handle in self.windows():
            ctypes.windll.user32.PostMessageW(handle, WM_CLOSE, 0, 0)
        try:
            return self.process.wait(timeout=CLOSE_TIMEOUT_SECONDS)
        except subprocess.TimeoutExpired:
            self.kill()
            raise SmokeFailure(f"the game did not end in {CLOSE_TIMEOUT_SECONDS:g} s after its window was closed\n{self.tail()}") from None

    def kill(self) -> None:
        if self.process.poll() is None:
            self.process.kill()
            self.process.wait()


def play_and_close(exe: Path, user: Path, work: Path, environment: dict[str, str], required: tuple[str, ...], allowed: tuple[str, ...],
                   settle_seconds: float | None = SETTLE_SECONDS) -> None:
    """A start with no flags: a window, the lines of `required`, a close on WM_CLOSE, exit 0 and nothing worse than `allowed`.

    With `settle_seconds` None nothing sleeps and the lines are those of the game's stderr. The game delivers its log at the end of a cycle
    of its loop, the first of which draws a frame, so a line that is there means a frame was drawn. With a number the lines are those of
    engine.log and the window stays open that long.
    """
    game = Game(exe, user, work, environment, [])
    read = game.read_output if settle_seconds is None else lambda: read_log(user)
    try:
        started = game.wait_until(lambda: all(line in read() for line in required), START_TIMEOUT_SECONDS)
        check(started, f"the game did not log {[line for line in required if line not in read()]} (exit code {game.process.poll()})\n{game.tail()}")
        shown = game.wait_until(lambda: bool(game.windows()), WINDOW_TIMEOUT_SECONDS)
        check(shown, f"the game has no window\n{game.tail()}")
        if settle_seconds is not None:
            time.sleep(settle_seconds)
        code = game.close()
        check(code == 0, f"the game exited with {code}\n{game.tail()}")
        problems = problems_of(game.output if settle_seconds is None else user / LOG_NAME, (*allowed, *NO_SOUND_LINES))
        check(not problems, "the game logged:\n" + "\n".join(problems[:10]))
        check((user / LOG_NAME).is_file(), f"there is no {user / LOG_NAME}")
    finally:
        game.kill()


def check_refusal(exe: Path, user: Path, work: Path, environment: dict[str, str], flag: str, expected: str) -> None:
    port = _free_port()
    port_flag = "--control-port" if flag == "--control" else "--mcp-port"
    game = Game(exe, user, work, environment, [flag, f"{port_flag}={port}"])
    try:
        try:
            code = game.process.wait(timeout=REFUSAL_TIMEOUT_SECONDS)
        except subprocess.TimeoutExpired:
            raise SmokeFailure(f"{flag}: the game did not end in {REFUSAL_TIMEOUT_SECONDS:g} s (it serves the API?)\n{game.tail()}") from None
        check(code != 0, f"{flag}: the game exited with 0\n{game.tail()}")
        check(expected in read_log(user), f"{flag}: {LOG_NAME} of the user folder lacks '{expected}'\n{game.tail()}")
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as probe:
            probe.settimeout(1.0)
            check(probe.connect_ex(("127.0.0.1", port)) != 0, f"{flag}: something listens on port {port}")
    finally:
        game.kill()


def _free_port() -> int:
    return app_process.free_port()


def check_game(package: Path, work: Path) -> None:
    exe = check_layout(package)
    check_executable(exe)
    before = snapshot(package)
    user = work / "user"
    user.mkdir()

    play_and_close(exe, user, work, friend_environment(user), (RUN_MODE_LINE,), (), settle_seconds=None)
    print("start: passed", flush=True)
    for flag, expected in REFUSED_FLAGS.items():
        check_refusal(exe, user, work, friend_environment(user), flag, expected)
        print(f"{flag}: refused", flush=True)
    play_and_close(exe, user, work, friend_environment(user, hide_vulkan_driver(work)), (RUN_MODE_LINE, FALLBACK_LINE, SDL_RENDERER_LINE, NO_3D_LINE),
                   (*NO_DRIVER_LINES, NO_3D_LINE), settle_seconds=None)
    print("without the Vulkan driver: passed", flush=True)
    check_untouched(package, before, "the runs of the game")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--zip", type=Path, help=f"a {ZIP_NAME} that exists, instead of making one")
    args = parser.parse_args(argv)
    given = args.zip.expanduser().resolve() if args.zip else None
    if given is not None and not given.is_file():
        print(f"SKIPPED: there is no {given}")
        return EXIT_SKIPPED

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as temp_dir:
        work = Path(temp_dir).resolve()
        try:
            if (reason := skip_reason()) is not None:
                raise Skipped(reason)
            if given is None:
                find_export_tools()
            archive = given or make_zip(work)
            check(archive.is_file(), f"there is no {archive}")
            check_game(unpack(archive, work), work)
        except Skipped as reason:
            print(f"SKIPPED: {reason}")
            return EXIT_SKIPPED
        except (SmokeFailure, OSError, zipfile.BadZipFile) as error:
            print(f"FAILED: {error}")
            return EXIT_FAILED
    print("PASSED")
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
