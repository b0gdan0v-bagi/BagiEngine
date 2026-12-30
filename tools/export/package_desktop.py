"""Assembles a built desktop app into a folder that runs by itself, from the manifest its build wrote. Standard library only.

The layout, the manifest and the safety rules: tools/export/CLAUDE.md. The command line is export.py.
"""

from __future__ import annotations

import contextlib
import json
import os
import re
import shutil
import sys
import tempfile
from collections.abc import Callable, Iterator, Sequence
from dataclasses import dataclass
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "changelog"))

import scenes  # noqa: E402
from changelog import APP_VERSION_FILE, CHANGELOG_FILE  # noqa: E402

# The names src/Modules/BECore/FileSystem/PackagedContent.h reads
MARKER_NAME = "bagi-package.txt"
CONTENT_FOLDER = "content"
ENGINE_FOLDER = "engine"
APP_FOLDER = "app"
# The marker's second line: the program keeps its writes out of a package of the editor, and out of a release package of an app (an app's
# macOS app, a Windows package, a plain folder), which writes to the user folder of its own
EDITOR_LINE = "editor"
BUNDLE_LINE = "app"

MOUNT_FOLDERS = ("config", "assets")
NOTICES_NAME = "THIRD_PARTY_NOTICES.txt"
# What the editor and the art pipeline keep beside the content and no game reads
SKIPPED_NAMES = ("imgui.ini",)
SKIPPED_SUFFIXES = (".artgen.json", ".blendsource.json")
# What an app that keeps a changelog ships of it, below its root (tools/changelog/CLAUDE.md); the first is the switch
CHANGELOG_VERSION_FILE = APP_VERSION_FILE.as_posix()
# What a name of an app cannot have, which is the file name of its bundle, executable, zip and per-user folder, and how long it may be
FORBIDDEN_CHARACTERS = '/\\:*?"<>|'
MAX_NAME_LENGTH = 64
# The folders beside the output: the package while it is made, and the old one while the new one takes its place
PARTIAL_SUFFIX = ".partial"
PREVIOUS_SUFFIX = ".previous"
COOK_TEMP_PREFIX = "bagi-export-cook-"

# Runs a command in a folder and returns its exit code
Runner = Callable[[list[str], Path], int]


class PackageError(Exception):
    """The package cannot be made; the message says why."""


@dataclass(frozen=True)
class Library:
    source: Path
    name: str  # the file name the executable loads it by


@dataclass(frozen=True)
class Manifest:
    executable: Path
    engine_root: Path
    app_root: Path
    notices: Path
    libraries: tuple[Library, ...]
    # The app's version (be_add_app_executable VERSION); None in the manifest of a build from before the key
    version: str | None = None


def read_manifest(path: Path) -> Manifest:
    """The manifest of a built target (cmake/BagiExport.cmake), every file it names checked to be there."""
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
        manifest = Manifest(
            executable=Path(data["executable"]),
            engine_root=Path(data["engineRoot"]),
            app_root=Path(data["appRoot"]),
            notices=Path(data["notices"]),
            libraries=tuple(Library(Path(entry["source"]), entry["name"]) for entry in data["libraries"]),
            version=data.get("version"),
        )
    except FileNotFoundError as error:
        raise PackageError(f"no export manifest {path}: the target is not an app executable of a Ninja build") from error
    except (OSError, ValueError, KeyError, TypeError) as error:
        raise PackageError(f"cannot read the export manifest {path}: {error!r}") from error
    for file in (manifest.executable, manifest.notices, *(library.source for library in manifest.libraries)):
        if not file.is_file():
            raise PackageError(f"{file} is missing: build the target first")
    return manifest


def manifest_app_root(path: Path) -> Path:
    """The app's content root the manifest names, which a configure writes: unlike read_manifest it asks for nothing built."""
    try:
        return Path(json.loads(path.read_text(encoding="utf-8"))["appRoot"])
    except (OSError, ValueError, KeyError, TypeError) as error:
        raise PackageError(f"cannot read the export manifest {path}: {error!r}") from error


def _same_file(first: Path, second: Path) -> bool:
    try:
        return os.path.samefile(first, second)
    except OSError:
        return False


def is_within(path: Path, folder: Path) -> bool:
    """Whether `path` is `folder` or lies below it, also under another spelling of it (a link, another letter case)."""
    folder = folder.resolve()
    # As written finds a link that lies in the folder, resolved one that leads into it from outside
    resolved = path.resolve()
    return any(candidate == folder or _same_file(candidate, folder) for candidate in (path, *path.parents, resolved, *resolved.parents))


def _check_replaceable(folder: Path) -> None:
    """A folder the export may delete: missing, empty, or a package (it has the marker)."""
    if folder.is_symlink():
        raise PackageError(f"{folder} is a link: choose a folder")
    if not folder.exists():
        return
    if not folder.is_dir():
        raise PackageError(f"{folder} exists and is not a folder")
    if not (folder / MARKER_NAME).is_file() and any(folder.iterdir()):
        raise PackageError(f"{folder} is not empty and is no package (no {MARKER_NAME}): choose an empty or a new folder")


def _sibling(folder: Path, suffix: str) -> Path:
    return folder.with_name(folder.name + suffix)


def app_slug(target: str) -> str:
    """The last part of the default id of an app: the Android package and the macOS bundle take it, each behind its own prefix."""
    slug = re.sub(r"[^a-z0-9]", "", target.lower())
    slug = slug.removeprefix("bagi") or slug
    if not slug or not slug[0].isalpha():
        slug = "game" + slug
    return slug


def replaced_folders(out: Path) -> tuple[Path, Path, Path]:
    """The folders an export into `out` may delete with everything below them: `out` and the two partial_package works in."""
    return out, _sibling(out, PARTIAL_SUFFIX), _sibling(out, PREVIOUS_SUFFIX)


def check_output(out: Path, content_roots: Sequence[Path], project_dir: Path, build_dir: Path) -> None:
    """Refuses an output folder whose replacement could delete something of the owner's, or that a build or the app would read.

    `out` is resolved. Nothing is written."""
    for protected in (project_dir, *content_roots):
        if is_within(protected.resolve(), out):
            raise PackageError(f"{out} is or contains {protected}: choose a folder of its own")
    for content in (root / mount for root in content_roots for mount in MOUNT_FOLDERS):
        if is_within(out, content):
            raise PackageError(f"{out} is inside the content folder {content}")
    if is_within(out, build_dir):
        raise PackageError(f"{out} is inside the build folder {build_dir}")
    for folder in replaced_folders(out):
        _check_replaceable(folder)


def _skipped(_folder: str, names: list[str]) -> list[str]:
    return [name for name in names if name.startswith(".") or name in SKIPPED_NAMES or name.endswith(SKIPPED_SUFFIXES)]


def copy_content(root: Path, packaged: Path, checkpoint: Callable[[], None], folders: Sequence[str] = MOUNT_FOLDERS) -> None:
    """Makes `packaged` and copies into it the `folders` of the content root `root`, without what no app reads."""
    def copy_file(source: str, target: str) -> None:
        checkpoint()
        shutil.copyfile(source, target)

    packaged.mkdir(parents=True)
    for folder in folders:
        if (root / folder).is_dir():
            shutil.copytree(root / folder, packaged / folder, ignore=_skipped, copy_function=copy_file)


def copy_changelog(app_root: Path, packaged: Path) -> None:
    """Copies the changelog of the app at `app_root` into its packaged content `packaged`; nothing for an app without one."""
    if not (app_root / CHANGELOG_VERSION_FILE).is_file():
        return
    for name in (CHANGELOG_VERSION_FILE, CHANGELOG_FILE):
        if (app_root / name).is_file():
            (packaged / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(app_root / name, packaged / name)


def _assemble(manifest: Manifest, folder: Path, release: bool, checkpoint: Callable[[], None]) -> None:
    folder.mkdir(parents=True)
    # First: it makes what a killed export leaves behind replaceable, and the cook reads the packaged content because of it. A debug package
    # keeps writing into its own folder, as the developer who runs it expects
    marker = manifest.executable.name + "\n" + (BUNDLE_LINE + "\n" if release else "")
    (folder / MARKER_NAME).write_text(marker, encoding="utf-8")
    shutil.copy2(manifest.executable, folder / manifest.executable.name)
    for library in manifest.libraries:
        shutil.copy(library.source, folder / library.name)
    shutil.copyfile(manifest.notices, folder / NOTICES_NAME)
    for name, root in ((ENGINE_FOLDER, manifest.engine_root), (APP_FOLDER, manifest.app_root)):
        copy_content(root, folder / CONTENT_FOLDER / name, checkpoint)
    copy_changelog(manifest.app_root, folder / CONTENT_FOLDER / APP_FOLDER)


@contextlib.contextmanager
def cooked_layers(executable: Path, content: Path, runner: Runner) -> Iterator[list[tuple[Path, Path]]]:
    """Has the packaged `executable` cook the packaged `content` and gives, per layer, its config/ and the cooked folder of it.
    The cooked folders are gone when the block ends."""
    # The cook numbers the layers it sees, lowest first: a root without config/ is none
    configs = [content / name / "config" for name in (ENGINE_FOLDER, APP_FOLDER)]
    configs = [config for config in configs if config.is_dir()]
    with tempfile.TemporaryDirectory(prefix=COOK_TEMP_PREFIX) as cooked_root:
        # In the temp folder: the cook of a game leaves a log file in its working directory, which is no part of a package
        code = runner([str(executable), f"--cook={cooked_root}", "--cook-verify"], Path(cooked_root))
        if code != 0:
            raise PackageError(f"the cook failed with exit code {code}: its report is above")
        layers = [(config, Path(cooked_root) / f"layer{layer}" / "config") for layer, config in enumerate(configs)]
        for _, cooked in layers:
            if not cooked.is_dir():
                raise PackageError(f"the cook wrote no {cooked}")
        yield layers


def cook_content(executable: Path, content: Path, runner: Runner) -> None:
    """Replaces each config/ of the packaged `content` with what the packaged `executable` cooks from it."""
    with cooked_layers(executable, content, runner) as layers:
        for config, cooked in layers:
            shutil.rmtree(config)
            config.mkdir()
            # Copied, not moved: the folders the engine makes are closed to other users of the machine, a package's are not
            for file in sorted(path for path in cooked.rglob("*") if path.is_file()):
                target = config / file.relative_to(cooked)
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(file, target)


def _replace(partial: Path, out: Path) -> None:
    previous = _sibling(out, PREVIOUS_SUFFIX)
    if previous.exists():
        shutil.rmtree(previous)
    if out.exists():
        out.rename(previous)
    try:
        partial.rename(out)
    except OSError:
        if previous.exists():
            previous.rename(out)
        raise
    # The new package is in place: a file of the old one that cannot be removed does not fail the export
    shutil.rmtree(previous, ignore_errors=True)


@contextlib.contextmanager
def partial_package(out: Path) -> Iterator[Path]:
    """Gives the folder (not there yet) to make a package in, and puts it in the place of `out` when the block ends well.
    Whatever fails or raises, a package that was in `out` stays as it was. `out` has passed check_output."""
    partial = _sibling(out, PARTIAL_SUFFIX)
    try:
        if partial.exists():
            shutil.rmtree(partial)
        yield partial
        _replace(partial, out)
    except OSError as error:
        raise PackageError(f"cannot write the package: {error}") from error
    finally:
        shutil.rmtree(partial, ignore_errors=True)  # not there after a success


def package(manifest_file: Path, out_dir: Path, *, release: bool, project_dir: Path, runner: Runner,
            checkpoint: Callable[[], None] = lambda: None, excluded_scenes: Sequence[str] = ()) -> Path:
    """Makes the package of the manifest's target in `out_dir` and returns that folder, resolved.

    `release` cooks the config through `runner`. `checkpoint` is called between the copies and raises to give the export up.
    `excluded_scenes` are removed from the packaged content before the cook (scenes.py, whose SceneError passes through).
    Whatever fails or raises, a package that was in `out_dir` stays as it was."""
    manifest = read_manifest(manifest_file)
    out = out_dir.resolve()
    # The manifest lies in <build folder>/export/
    check_output(out, (manifest.engine_root, manifest.app_root), project_dir, manifest_file.resolve().parent.parent)
    with partial_package(out) as partial:
        _assemble(manifest, partial, release, checkpoint)
        if excluded_scenes:
            layers = [partial / CONTENT_FOLDER / name / "config" for name in (ENGINE_FOLDER, APP_FOLDER)]
            scenes.exclude_scenes(layers, excluded_scenes)
        if release:
            cook_content(partial / manifest.executable.name, partial / CONTENT_FOLDER, runner)
        checkpoint()
    return out
