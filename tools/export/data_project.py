"""A project folder of data (tools/player/CLAUDE.md) made into an app of its own, for macOS or Windows: BagiPlayer under the
project's name, over the project's content. Standard library only. The project is read, never written. Its web page is
web_project.py's and its APK android_project.py's, over the same reading, staging and check.

Reading the project and naming the app has nothing of a system in it: every system's export follows these rules, and so does an
exporter written in C++. The command line is export.py; the rules: tools/export/CLAUDE.md, "A project's app".
"""

from __future__ import annotations

import dataclasses
import re
import shutil
import tempfile
from collections.abc import Callable
from pathlib import Path

import app_permissions
import package_app
import package_desktop
import package_windows
import pe_imports
import pe_resources
import scenes
from package_desktop import PackageError, Runner

# The program an app is made of (tools/player/CMakeLists.txt)
PLAYER_TARGET = "BagiPlayer"
# Its content root below the engine
PLAYER_ROOT = Path("tools") / "player"
MANIFEST_ELEMENT = "project"
SCENE_CONFIG = Path("config") / scenes.XML_NAME
# The program name is the file name of the bundle, the executable, the zip and the per-user folder
FORBIDDEN_CHARACTERS = '/\\:*?"<>|'
# ASCII alone, so that another language reads the rule the same way
WHITE_SPACE = " \t\n\v\f\r"
MAX_NAME_LENGTH = 64
# The per-user folders of the player, the editor and the shader cache, the editor's bundle and zip name, and the folder of the person's
# Android signing key (android_signing.py)
RESERVED_NAMES = ("player", "editor", "shader-cache", "bagiengine", "android-signing")
# macOS would take an app with one of these ids for the editor or the player itself
TAKEN_BUNDLE_IDS = (package_app.BUNDLE_ID, package_app.play_bundle_id(PLAYER_TARGET))
FNV_OFFSET = 0x811C9DC5
FNV_PRIME = 0x01000193
TEMP_PREFIX = "bagi-export-project-"
# Windows takes a file of one of these names, whatever follows its first dot, for the device
WINDOWS_DEVICE_NAMES = ("CON", "PRN", "AUX", "NUL", *(f"{port}{number}" for port in ("COM", "LPT") for number in range(1, 10)))
# A project's own icon of its Windows app, where an app of the engine keeps it (cmake/BagiWindowsResource.cmake)
WINDOWS_ICON = Path("windows") / "AppIcon.ico"
# The shaders of a content root and of a cook, which has one folder per layer (src/Modules/BECore/Cook/CLAUDE.md)
SHADER_FOLDER = Path("config") / "shaders"
SHADER_SOURCE_SUFFIXES = (".slang", ".slangh")
SHADER_SUFFIX = ".shader"
COOKED_SHADER_SUFFIX = ".shaderbin"
LAYER_FOLDER = re.compile(r"layer([0-9]+)")


@dataclasses.dataclass(frozen=True)
class Project:
    folder: Path  # resolved
    name: str  # the program name
    start_scene: str
    title: str  # the manifest's name as written


def program_name(name: str) -> str:
    """The manifest's `name` as a file name; PackageError when nothing usable is left."""
    spaced = "".join(" " if character in WHITE_SPACE else character for character in name)
    # The C0 and C1 control characters and DEL
    kept = "".join(character for character in spaced if character not in FORBIDDEN_CHARACTERS and not (ord(character) < 0x20 or 0x7F <= ord(character) < 0xA0))
    single = " ".join(word for word in kept.split(" ") if word)
    result = single.strip(" .")[:MAX_NAME_LENGTH].strip(" .")
    if not result:
        raise PackageError(f"the project's name {name!r} leaves no file name: give it letters or digits in {package_app.PROJECT_MANIFEST}")
    if result.lower() in RESERVED_NAMES:
        raise PackageError(f"an app cannot be named {result!r}, which the engine's own programs use: rename the project in {package_app.PROJECT_MANIFEST}")
    if bundle_id(result) in TAKEN_BUNDLE_IDS:
        raise PackageError(f"an app cannot be named {result!r}: its bundle id {bundle_id(result)} is that of one of the engine's programs; "
                           f"rename the project in {package_app.PROJECT_MANIFEST}")
    return result


def _fnv1a32(data: bytes) -> int:
    value = FNV_OFFSET
    for byte in data:
        value = ((value ^ byte) * FNV_PRIME) & 0xFFFFFFFF
    return value


def bundle_id(name: str) -> str:
    """The bundle id of the app of the program name `name`."""
    identifier = package_app.APP_ID_PREFIX + package_desktop.app_slug(name)
    # The slug drops every letter outside ASCII, so two such names would share one id
    return identifier if name.isascii() else f"{identifier}{_fnv1a32(name.encode('utf-8')):08x}"


def read_project(folder: Path) -> Project:
    """What the project at `folder` is made into. PackageError, or scenes.SceneError for a SceneConfig.xml that does not parse, when
    it can be none."""
    folder = folder.resolve()
    manifest = folder / package_app.PROJECT_MANIFEST
    config = folder / SCENE_CONFIG
    try:
        if not manifest.is_file():
            raise PackageError(f"{folder} is no project: it has no {manifest.name}")
        attributes = scenes.element_attributes(manifest.read_bytes(), MANIFEST_ELEMENT)
        if attributes is None:
            raise PackageError(f"{manifest}: the root element must be <{MANIFEST_ELEMENT}>")
        name, start_scene = attributes.get("name", ""), attributes.get("startScene", "")
        if not name or not start_scene:
            raise PackageError(f"{manifest}: <{MANIFEST_ELEMENT}> needs the attributes name and startScene, neither empty")
        if not config.is_file():
            raise PackageError(f"{folder} has no {SCENE_CONFIG.as_posix()}, so it has no scene to start on")
        present = scenes.scene_names(config.read_bytes())
    except OSError as error:
        raise PackageError(f"cannot read the project {folder}: {error}") from error
    if start_scene not in present:
        raise PackageError(f"{manifest}: startScene {start_scene!r} is no scene of {SCENE_CONFIG.as_posix()}, "
                           f"which has {', '.join(present) or 'none'}")
    app_permissions.read(folder)  # refused here, where the message names the project's own file
    return Project(folder, program_name(name), start_scene, name)


def check_output(project: Project, out: Path, engine_dir: Path, build_dir: Path) -> None:
    """Refuses an output folder before anything is built; `out` is resolved."""
    package_desktop.check_output(out, (engine_dir, engine_dir / PLAYER_ROOT, project.folder), project.folder, build_dir)


def _windows_icon(project: Project) -> bytes | None:
    """The project's own icon for its Windows app, None without one; PackageError for a file that is no icon."""
    file = project.folder / WINDOWS_ICON
    if not file.is_file():
        return None
    try:
        icon = file.read_bytes()
        pe_resources.icon_images(icon)
    except (OSError, ValueError) as error:
        raise PackageError(f"{file}: {error}") from error
    return icon


def check_windows_name(project: Project) -> None:
    """Refuses a project whose name Windows cannot give a file, so no export on Windows can write its package."""
    device = project.name.split(".")[0].rstrip(" ").upper()
    if device in WINDOWS_DEVICE_NAMES:
        raise PackageError(f"Windows keeps the name {device} for a device, so no file can be named {project.name!r}: "
                           f"rename the project in {package_app.PROJECT_MANIFEST}")


def check_windows(project: Project) -> None:
    """Refuses before anything is built what only the Windows app of `project` cannot take."""
    check_windows_name(project)
    _windows_icon(project)


def stage(project: Project, staged: Path, checkpoint: Callable[[], None]) -> None:
    """Copies into `staged` (not there yet) what of the project an app takes."""
    package_desktop.copy_content(project.folder, staged, checkpoint)
    icon = Path(package_app.MACOS_FOLDER) / package_app.ICON_FILE
    for file in (Path(package_app.PROJECT_MANIFEST), icon, Path(app_permissions.FILE_NAME)):
        if (project.folder / file).is_file():
            (staged / file).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(project.folder / file, staged / file)


def check_with_player(executable: Path, staged: Path, cooked: Path, runner: Runner) -> None:
    """Has the built player open the copy `staged` as it opens a project: it reads the manifest strictly, refuses newer content and
    migrates older content, with the types of the program that will run it. It cooks the copy into `cooked`, shaders included."""
    code = runner([str(executable), f"--project={staged}", f"--cook={cooked}", "--cook-verify"], cooked.parent)
    if code != 0:
        raise PackageError(f"the player refused the project with exit code {code}: its report is above")


@dataclasses.dataclass(frozen=True)
class CookedShaders:
    """The shaders of the cook check_with_player made of a staged copy."""

    folders: list[Path]  # one per content layer, the lowest first: the engine's first, the project's last
    own: list[Path]  # the binaries of the project's own descriptors
    # A source of the project takes the place of one of the engine's, so the engine's shaders differ from those of a cook without it
    replaced: bool


def cooked_shaders(staged: Path, cooked: Path, engine_dir: Path) -> CookedShaders:
    """What an export takes out of `cooked`, the cook of the player opened on `staged`. PackageError for a shader of the project with no
    binary there."""
    own = staged / SHADER_FOLDER
    layers = sorted((int(match[1]), folder) for folder in cooked.glob("layer*") if (match := LAYER_FOLDER.fullmatch(folder.name)))
    folders = [folder / SHADER_FOLDER for _, folder in layers]
    # The project's layer is the last: its descriptors are cooked there
    last = folders[-1] if folders else cooked
    binaries = []
    for descriptor in sorted(own.glob(f"*{SHADER_SUFFIX}")):
        if descriptor.name.startswith("."):
            continue  # no content
        binary = last / (descriptor.stem + COOKED_SHADER_SUFFIX)
        if not binary.is_file():
            raise PackageError(f"the project's shader {(SHADER_FOLDER / descriptor.name).as_posix()} has no cooked {binary.name}: "
                               "the report of the player's cook is above")
        binaries.append(binary)
    replaced = any((engine_dir / SHADER_FOLDER / source.name).is_file()
                   for suffix in SHADER_SOURCE_SUFFIXES for source in own.glob(f"*{suffix}"))
    return CookedShaders(folders, binaries, replaced)


def shader_binaries(folders: list[Path]) -> list[Path]:
    """The cooked shaders of `folders`, one of a name: that of the later folder."""
    binaries = {binary.name: binary for folder in folders for binary in folder.glob(f"*{COOKED_SHADER_SUFFIX}")}
    return [binaries[name] for name in sorted(binaries)]


def package(project: Project, manifest_file: Path, out_dir: Path, *, release: bool, runner: Runner,
            otool: package_app.Otool = package_app.otool_output, checkpoint: Callable[[], None] = lambda: None,
            identity: str | None = None, archive_name: str | None = None,
            build_number: Callable[[Path], int] = package_app.commit_count,
            architecture: str = package_app.DEFAULT_ARCHITECTURE) -> Path:
    """Makes the macOS app of `project` out of the built player whose manifest is `manifest_file`, and returns `out_dir`, resolved.
    The other arguments are package_app.package's."""
    built = package_desktop.read_manifest(manifest_file)
    try:
        with tempfile.TemporaryDirectory(prefix=TEMP_PREFIX) as temp:
            work = Path(temp)
            staged = work / "content"
            stage(project, staged, checkpoint)
            check_with_player(built.executable, staged, work / "cooked", runner)
            executable = work / "program" / project.name
            executable.parent.mkdir()
            shutil.copy2(built.executable, executable)
            return package_app.package(manifest_file, out_dir, project_dir=project.folder, runner=runner, otool=otool, play=True,
                                       release=release, checkpoint=checkpoint, identity=identity, archive_name=archive_name,
                                       build_number=lambda _root: build_number(project.folder),
                                       manifest=dataclasses.replace(built, executable=executable, app_root=staged),
                                       bundle_id=bundle_id(project.name), sources=(project.folder, built.app_root),
                                       architecture=architecture)
    except OSError as error:
        raise PackageError(f"cannot make the app of {project.folder}: {error}") from error


def package_windows_app(project: Project, manifest_file: Path, out_dir: Path, *, release: bool, runner: Runner,
                        imports: package_windows.Imports = pe_imports.imported_libraries,
                        checkpoint: Callable[[], None] = lambda: None) -> Path:
    """Makes the Windows app of `project` out of the built player whose manifest is `manifest_file`, and returns `out_dir`, resolved.
    The other arguments are package_windows.package's."""
    built = package_desktop.read_manifest(manifest_file)
    try:
        with tempfile.TemporaryDirectory(prefix=TEMP_PREFIX) as temp:
            work = Path(temp)
            staged = work / "content"
            stage(project, staged, checkpoint)
            check_with_player(built.executable, staged, work / "cooked", runner)
            executable = work / "program" / f"{project.name}.exe"
            executable.parent.mkdir()
            shutil.copy2(built.executable, executable)
            # The build gave the copy the player's name and the engine's icon
            pe_resources.brand(executable, name=project.name, version=package_app.engine_version(built.engine_root),
                               icon=_windows_icon(project))
            return package_windows.package(manifest_file, out_dir, project_dir=project.folder, runner=runner, imports=imports,
                                           checkpoint=checkpoint, play=True, release=release,
                                           manifest=dataclasses.replace(built, executable=executable, app_root=staged),
                                           build_folder=built.executable.parent, sources=(project.folder, built.app_root))
    except OSError as error:
        raise PackageError(f"cannot make the app of {project.folder}: {error}") from error
