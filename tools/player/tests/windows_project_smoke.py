"""Smoke test of the Windows app of a project folder of data (ctest BagiPlayerWindowsProjectSmoke); tools/export/windows/CLAUDE.md,
"A project's app".

    python tools/player/tests/windows_project_smoke.py                                # makes a project and its zip with export.py
    python tools/player/tests/windows_project_smoke.py --zip Name-windows-x64.zip     # takes a zip that exists

The project is an older copy of the sample with a name outside ASCII and an icon of its own, and the zip is made by the real release
export, so what runs is what a friend gets. The first run is a full release build in `build/export/`, which takes many minutes. The zip
is unpacked into a temp folder and run as on a friend's PC (tools/demo/tests/demo_windows_play_smoke.py): a start with no flags opens a
window in the Play run mode, logs no Warning or Error, closes on WM_CLOSE and exits with 0, and the package stays as unpacked. The
executable carries the project's name, the engine's version and the project's icon, the script of its start scene has kept its value
in the user folder, and the source project is byte for byte as before. The zip of `--zip` is of any project, so its icon is only
counted and no value is looked for.
Exit codes as tools/control/tests/smoke.py: 0 passed, 1 failed, 77 skipped (not Windows, no desktop, no slangc or Vulkan loader, no zip).
"""

import argparse
import ctypes
import os
import struct
import subprocess
import sys
import tempfile
import zipfile
from ctypes import wintypes
from pathlib import Path

ENGINE_DIR = Path(os.environ["BAGI_ENGINE_DIR"]) if "BAGI_ENGINE_DIR" in os.environ else Path(__file__).resolve().parents[3]
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "demo" / "tests"))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "export" / "tests"))

import demo_windows_play_smoke as windows_smoke  # noqa: E402  (also puts tools/control and tools/export on the path)
import data_project  # noqa: E402
import package_app  # noqa: E402
import package_desktop  # noqa: E402
import package_windows  # noqa: E402
from export_support import ico_file  # noqa: E402
from smoke import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, SmokeFailure, check  # noqa: E402

ZIP_SUFFIX = package_windows.play_zip_name("")
ICON_SIDE = 32
BITMAP_HEADER = struct.Struct("<IiiHHIIiiII")  # BITMAPINFOHEADER
RT_ICON = 3
LOAD_LIBRARY_AS_DATAFILE = 2


def icon_image() -> bytes:
    """A 32-bit bitmap of one colour, as an .ico holds it: the height counts the transparency mask behind the pixels too."""
    header = BITMAP_HEADER.pack(BITMAP_HEADER.size, ICON_SIDE, 2 * ICON_SIDE, 1, 32, 0, 0, 0, 0, 0, 0)
    pixels = bytes((40, 160, 230, 255)) * ICON_SIDE * ICON_SIDE
    mask = bytes(ICON_SIDE // 8 * ICON_SIDE)
    return header + pixels + mask


def icon_resource(exe: Path, number: int) -> bytes:
    """The image of the icon resource `number` of the executable, as Windows reads it."""
    kernel = ctypes.WinDLL("kernel32")
    kernel.LoadLibraryExW.argtypes = [wintypes.LPCWSTR, wintypes.HANDLE, wintypes.DWORD]
    kernel.LoadLibraryExW.restype = wintypes.HMODULE
    kernel.FreeLibrary.argtypes = [wintypes.HMODULE]
    kernel.FindResourceW.argtypes = [wintypes.HMODULE, ctypes.c_void_p, ctypes.c_void_p]
    kernel.FindResourceW.restype = ctypes.c_void_p
    kernel.SizeofResource.argtypes = [wintypes.HMODULE, ctypes.c_void_p]
    kernel.SizeofResource.restype = wintypes.DWORD
    kernel.LoadResource.argtypes = [wintypes.HMODULE, ctypes.c_void_p]
    kernel.LoadResource.restype = ctypes.c_void_p
    kernel.LockResource.argtypes = [ctypes.c_void_p]
    kernel.LockResource.restype = ctypes.c_void_p
    module = kernel.LoadLibraryExW(str(exe), None, LOAD_LIBRARY_AS_DATAFILE)
    check(bool(module), f"cannot open the resources of {exe.name}")
    try:
        found = kernel.FindResourceW(module, number, RT_ICON)
        check(bool(found), f"{exe.name} has no icon image {number}")
        data = kernel.LockResource(kernel.LoadResource(module, found))
        return ctypes.string_at(data, kernel.SizeofResource(module, found))
    finally:
        kernel.FreeLibrary(module)


def make_zip(project: Path, name: str, work: Path) -> Path:
    out = work / "dist"
    command = [sys.executable, str(ENGINE_DIR / "tools" / "export" / "export.py"), "build", "--project", str(project), "--config", "release",
               "--app", "--play", "--out", str(out)]
    print(f"$ {subprocess.list2cmdline(command)}", flush=True)
    try:
        code = subprocess.run(command, timeout=windows_smoke.EXPORT_TIMEOUT_SECONDS).returncode
    except subprocess.TimeoutExpired as error:
        raise SmokeFailure(f"the export did not end in {windows_smoke.EXPORT_TIMEOUT_SECONDS:g} s") from error
    check(code == 0, f"the export failed with exit code {code}: its report is above")
    return out / package_windows.play_zip_name(name)


def check_layout(package: Path) -> Path:
    exe = package / f"{package.name}.exe"
    marker = (package / package_desktop.MARKER_NAME).read_text(encoding="utf-8").splitlines()
    check(marker == [exe.name, package_desktop.BUNDLE_LINE], f"the marker of the package holds {marker}")
    for name in (exe.name, "vulkan-1.dll", "THIRD_PARTY_NOTICES.txt", "content/engine/config", "content/app/config", "content/app/assets",
                 "content/app/project.xml", "content/platform/config/ApplicationConfig.xml"):
        check((package / name).exists(), f"the package has no {name}")
    platform = (package / "content" / "platform" / "config" / "ApplicationConfig.xml").read_text(encoding="utf-8")
    check('mode="Play"' in platform, "the platform config does not start in the Play mode")
    return exe


def check_executable(exe: Path, name: str, image: bytes | None) -> None:
    """`image` is the one image of the project's own icon, None when the project is not known."""
    version = package_app.engine_version(ENGINE_DIR)
    for string_name, expected in (("FileDescription", name), ("ProductName", name), ("ProductVersion", version)):
        value = windows_smoke.read_version(exe, string_name)
        check(value == expected, f"{exe.name} has the {string_name} {value!r}, not {expected!r}")
    check(windows_smoke.count_icons(exe) >= 1, f"{exe.name} has no icon")
    if image is not None:
        check(icon_resource(exe, 1) == image, f"the icon of {exe.name} is not the project's")


def check_app(archive: Path, work: Path, image: bytes | None) -> None:
    """Checks the zip and plays its app. `image` is None for a project that is not known, whose script keeps no value to wait for."""
    name = archive.name.removesuffix(ZIP_SUFFIX)
    package = windows_smoke.unpack(archive, work, name)
    exe = check_layout(package)
    check_executable(exe, name, image)
    before = windows_smoke.snapshot(package)
    user = work / "user"
    user.mkdir()
    # The script keeps its value in the start of its level, which the line of the run mode does not promise to have run
    kept = None if image is None else lambda: any((user / "saves").rglob("*.save"))
    windows_smoke.play_and_close(exe, user, work, windows_smoke.friend_environment(user), (windows_smoke.RUN_MODE_LINE,), (), ready=kept)
    windows_smoke.check_untouched(package, before, "the run of the app")


def check_made_project(work: Path) -> None:
    # Imported where it is used: it needs plistlib, which a Python without a working pyexpat cannot import, and the script has to
    # reach its skip on a Mac with such a Python
    import app_smoke

    project = app_smoke.make_source_project(work)
    image = icon_image()
    icon = project / data_project.WINDOWS_ICON
    icon.parent.mkdir(parents=True, exist_ok=True)
    icon.write_bytes(ico_file((ICON_SIDE, image)))
    before = app_smoke.files_under(project)
    name = data_project.read_project(project).name
    archive = make_zip(project, name, work)
    check(archive.is_file(), f"there is no {archive}")
    check_app(archive, work, image)
    check(app_smoke.files_under(project) == before, f"making and running the app changed the project {project}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--zip", type=Path, help=f"a <Name>{ZIP_SUFFIX} of a project's app that exists, instead of making one")
    args = parser.parse_args(argv)
    # The name of the made project is outside the code page a Windows pipe would take
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    given = args.zip.expanduser().resolve() if args.zip else None
    if given is not None and not given.name.endswith(ZIP_SUFFIX):
        parser.error(f"--zip takes a <Name>{ZIP_SUFFIX}, whose name is the app's")
    if given is not None and not given.is_file():
        print(f"SKIPPED: there is no {given}")
        return EXIT_SKIPPED

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as temp_dir:
        work = Path(temp_dir).resolve()
        try:
            if (reason := windows_smoke.skip_reason()) is not None:
                raise windows_smoke.Skipped(reason)
            if given is None:
                windows_smoke.find_export_tools()
                check_made_project(work)
            else:
                check_app(given, work, None)
        except windows_smoke.Skipped as reason:
            print(f"SKIPPED: {reason}")
            return EXIT_SKIPPED
        except (SmokeFailure, package_desktop.PackageError, OSError, zipfile.BadZipFile) as error:
            print(f"FAILED: {error}")
            return EXIT_FAILED
    print("PASSED")
    return EXIT_PASSED


if __name__ == "__main__":
    sys.exit(main())
