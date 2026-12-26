"""The APK of a project folder (tools/player/CLAUDE.md): what it takes from the project and how it is packed. Standard library only. The
project is read, never written. The command line is export.py; the steps and the layout: tools/export/android/CLAUDE.md.

The project's own settings are in its `android/` folder, all of them optional.

`android/app.json`, a JSON object with these keys and no other:

    package      the Android package name; default the bundle id of the project's macOS app, dev.bagiengine.<name>. A phone takes an
                 APK of another package for another app
    label        the name under the icon; default the manifest's `name` as written
    orientation  "landscape" (the default), "portrait" or "all" (turns with the device)
    versionCode  a whole number from 1 to 2099999999, which a phone never takes lower than the installed one; default the number of
                 commits of the project folder's repository, 1 outside git
    versionName  the version a person sees; default the engine's

`android/icon.png`: the launcher icon, a square PNG; without it SDL's.

The permissions and features of the manifest come from the project's `permissions.json` (app_permissions.py).
"""

from __future__ import annotations

import dataclasses
import os
import shutil
import sys
import tempfile
from collections.abc import Callable
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE_DIR / "tools" / "mobile"))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "web"))

import android_apk  # noqa: E402
import android_notices  # noqa: E402
import app_permissions  # noqa: E402
import data_project  # noqa: E402
import package as web_packager  # noqa: E402
import package_app  # noqa: E402
import package_desktop  # noqa: E402
from package_desktop import PackageError  # noqa: E402

SETTINGS_FILE = Path("android") / "app.json"
ICON_FILE = Path("android") / "icon.png"
KEYS = ("package", "label", "orientation", "versionCode", "versionName")
DEFAULT_ORIENTATION = "landscape"
# Below the greatest version code of Google Play, so an app can still go to the store later
VERSION_CODE_LIMIT = 2_100_000_000
APK_SUFFIX = ".apk"
# The APK while it is packed, under a name every build tool takes, whatever the project is called
PACKED_APK = "app" + APK_SUFFIX
TEMP_PREFIX = "bagi-export-apk-"
# Where cmake/android/BagiAndroidToolchain.cmake looks for the NDK, before ndk/<version> of the SDK
NDK_VARIABLES = ("ANDROID_NDK_ROOT", "ANDROID_NDK_HOME")
NDK_TOOLCHAIN = Path("build") / "cmake" / "android.toolchain.cmake"


@dataclasses.dataclass(frozen=True)
class AndroidSettings:
    package: str
    label: str
    orientation: str
    version_code: int
    version_name: str
    icon: Path | None  # None: SDL's


def _text(data: dict, key: str, path: Path) -> str | None:
    if key not in data:
        return None
    value = data[key]
    if not isinstance(value, str) or not value.strip() or not app_permissions.xml_text(value):
        raise PackageError(f"{path}: {key} must be a text on one line, not {value!r}")
    return value


def _package(data: dict, path: Path) -> str | None:
    value = _text(data, "package", path)
    if value is not None and not android_apk.PACKAGE_PATTERN.fullmatch(value):
        raise PackageError(f"{path}: package {value!r} is no Android package name (two or more dot-separated names of letters, digits "
                           f"and _, each starting with a letter)")
    return value


def _orientation(data: dict, path: Path) -> str:
    value = data.get("orientation", DEFAULT_ORIENTATION)
    if not isinstance(value, str) or value not in android_apk.ORIENTATIONS:
        raise PackageError(f"{path}: orientation must be one of {', '.join(android_apk.ORIENTATIONS)}, not {value!r}")
    return value


def _version_code(data: dict, path: Path) -> int | None:
    if "versionCode" not in data:
        return None
    value = data["versionCode"]
    # bool is an int in Python
    if type(value) is not int or not 0 < value < VERSION_CODE_LIMIT:
        raise PackageError(f"{path}: versionCode must be a whole number from 1 to {VERSION_CODE_LIMIT - 1}, not {value!r}")
    return value


def _icon(folder: Path) -> Path | None:
    path = folder / ICON_FILE
    if not path.exists():
        return None
    try:
        size = web_packager.png_size(path.read_bytes())
    except OSError as error:
        raise PackageError(f"cannot read {path}: {error}") from error
    if size is None:
        raise PackageError(f"{path} is no PNG")
    if size[0] != size[1]:
        raise PackageError(f"{path} must be square, not {size[0]}x{size[1]}")
    return path


def read(project: data_project.Project, engine_dir: Path) -> AndroidSettings:
    """The settings of the APK of `project`; PackageError names the file and what is wrong in it, and ApkError a permission or feature
    the engine's manifest has already."""
    android_apk.check_declarations(app_permissions.read(project.folder))
    path = project.folder / SETTINGS_FILE
    data = app_permissions.json_object(app_permissions.read_json(path, {}), str(path), KEYS)
    package = _package(data, path)
    label = _text(data, "label", path)
    orientation = _orientation(data, path)
    version_code = _version_code(data, path)
    version_name = _text(data, "versionName", path)
    return AndroidSettings(
        package=package or data_project.bundle_id(project.name),
        label=label or project.title,
        orientation=orientation,
        version_code=version_code or package_app.commit_count(project.folder),
        version_name=version_name or package_app.engine_version(engine_dir),
        icon=_icon(project.folder),
    )


def find_tools() -> tuple[android_apk.Tools, str]:
    """The tools of the SDK and the JDK, and its `java`: asked for before anything is built, the NDK of the build with them.
    android_apk.MissingTool names what to install."""
    needed = "an APK needs the Android SDK, its NDK and a JDK (Android Studio brings them, the NDK through its SDK Manager)"
    try:
        tools, java = android_apk.find_tools(None), android_apk.find_java_tool("java")
    except android_apk.MissingTool as error:
        raise android_apk.MissingTool(f"{needed}: {error}") from error
    folders = [Path(os.environ[name]) for name in NDK_VARIABLES if os.environ.get(name)] + sorted(tools.sdk.glob("ndk/*"))
    if not any((folder / NDK_TOOLCHAIN).is_file() for folder in folders):
        raise android_apk.MissingTool(f"{needed}: no NDK, set {NDK_VARIABLES[0]} or install one into {tools.sdk}")
    return tools, java


def compose_shaders(staged: Path, cooked: Path, engine_dir: Path, out: Path) -> Path:
    """Makes in `out` the cook the packer reads (android_apk.AppBuild.shader_dir), two layers as the APK has, from `cooked`, the cook
    of the player opened on `staged`, which has a layer of the player's own between them."""
    shaders = data_project.cooked_shaders(staged, cooked, engine_dir)
    engine = shaders.folders if shaders.replaced else shaders.folders[:1]
    for layer, binaries in enumerate((data_project.shader_binaries(engine), shaders.own)):
        folder = out / f"layer{layer}" / data_project.SHADER_FOLDER
        folder.mkdir(parents=True)
        for binary in binaries:
            shutil.copyfile(binary, folder / binary.name)
    return out


def package(project: data_project.Project, settings: AndroidSettings, build: android_apk.AppBuild, staged: Path, cooked: Path,
            out_dir: Path, *, release: bool, tools: android_apk.Tools, key: android_apk.KeyFiles, build_dir: Path, engine_dir: Path,
            runner: android_apk.Runner | None = None, checkpoint: Callable[[], None] = lambda: None,
            log: Callable[[str], None] = print) -> Path:
    """Makes in `out_dir` the APK of `project` and returns that folder, resolved.

    `build` is the description of the Android build of the player, `staged` the copy of the project (data_project.stage) the desktop
    player has migrated, `cooked` the folder of the cook it made of that copy, `build_dir` the build folder of `build`. `runner` runs
    the tools. `checkpoint` raises to give the export up. Whatever fails or raises, a package that was in `out_dir` stays as it was."""
    out = out_dir.resolve()
    data_project.check_output(project, out, engine_dir, build_dir)
    name = project.name + APK_SUFFIX
    try:
        with tempfile.TemporaryDirectory(prefix=TEMP_PREFIX) as temp:
            work = Path(temp)
            app = dataclasses.replace(build, app_root=staged, shader_dir=compose_shaders(staged, cooked, engine_dir, work / "shaders"))
            options = android_apk.ApkOptions(
                out=work / PACKED_APK, package=settings.package, label=settings.label, version_code=settings.version_code,
                version_name=settings.version_name, orientation=settings.orientation, strip=True, debuggable=not release,
                icon=settings.icon, size_warning=False)
            android_apk.build_apk(app, options, tools, key, runner=runner,
                                  log=lambda line: log(line.replace(str(options.out), str(out / name))))
            problems = android_notices.verify(options.out)
            if problems:
                raise PackageError("; ".join(problems).replace(str(options.out), name))
            with package_desktop.partial_package(out) as partial:
                partial.mkdir(parents=True)
                # First: it makes what a killed export leaves behind replaceable
                (partial / package_desktop.MARKER_NAME).write_text(name + "\n", encoding="utf-8")
                shutil.copyfile(options.out, partial / name)
                checkpoint()
    except OSError as error:
        raise PackageError(f"cannot make the APK of {project.folder}: {error}") from error
    return out
