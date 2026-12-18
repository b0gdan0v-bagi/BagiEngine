"""Assembles a built editor into a folder for a Windows PC and a zip of it, from the manifest its build wrote. Standard library only.

The layout, the order of the steps and why: tools/export/CLAUDE.md, "The Windows package". The command line is export.py.
"""

from __future__ import annotations

import re
import shutil
import zipfile
from collections.abc import Callable
from pathlib import Path

import package_app
import package_desktop
import pe_imports
from package_desktop import CONTENT_FOLDER, MARKER_NAME, NOTICES_NAME, Manifest, PackageError, Runner

APP_FOLDER = package_app.APP_NAME
ARCHITECTURE = "x64"
# What the platform layer of the package puts over the game's content
PLATFORM_CONFIG = Path(__file__).resolve().parent / "windows" / "config"
# A clean Windows has none of these: they come with a compiler or its redistributable (msvcrt.dll is the system's own)
COMPILER_RUNTIME = re.compile(
    r"vcruntime|msvcp|msvcr\d|concrt|vccorlib|vcomp|ucrtbased\.dll|clang_rt|libc\+\+|libunwind|libgcc|libstdc\+\+|libwinpthread",
    re.IGNORECASE)
# Not a part of Windows either: a GPU driver installs one, which a machine may not have
VULKAN_LOADER = "vulkan-1.dll"

# The DLL names a binary imports
Imports = Callable[[Path], list[str]]


def zip_name(version: str) -> str:
    return f"{APP_FOLDER}-{version}-windows-{ARCHITECTURE}.zip"


def is_app_executable(name: str) -> bool:
    """Whether the first line of a marker names the executable of this package in its folder."""
    return name in (f"{APP_FOLDER}/{APP_FOLDER}", f"{APP_FOLDER}/{APP_FOLDER}.exe")


def _assemble(manifest: Manifest, folder: Path) -> list[Path]:
    """Makes `folder` with the program and returns its binaries, the executable first."""
    folder.mkdir()
    # The suffix of the build's own file: none where the layout is made from a build of another system
    executable = folder / f"{APP_FOLDER}{manifest.executable.suffix}"
    shutil.copy2(manifest.executable, executable)
    binaries = [executable]
    for library in manifest.libraries:
        shutil.copy(library.source, folder / library.name)
        binaries.append(folder / library.name)
    # The executable reads content/ because of the marker beside it
    (folder / MARKER_NAME).write_text(f"{executable.name}\n{package_app.EDITOR_LINE}\n", encoding="utf-8")
    shutil.copyfile(manifest.notices, folder / NOTICES_NAME)
    return binaries


def _check_imports(binaries: list[Path], build_folder: Path, imports: Imports) -> None:
    """Refuses a binary that would not load on a machine that has Windows and this package only. `build_folder` is where the
    build's executable lies: a library found there is the build's own and no part of Windows."""
    shipped = {binary.name.lower() for binary in binaries}
    built = {path.name.lower() for path in build_folder.iterdir() if path.is_file()}
    for binary in binaries:
        for name in imports(binary):
            if COMPILER_RUNTIME.match(name):
                raise PackageError(f"{binary.name} imports {name}, a compiler runtime that a clean Windows lacks: "
                                   "the build must link it statically")
            lower = name.lower()
            if lower not in shipped and (lower in built or lower == VULKAN_LOADER):
                raise PackageError(f"{binary.name} imports {name}, which is no part of Windows and is not in the package")


def _zip(folder: Path, archive: Path, checkpoint: Callable[[], None]) -> None:
    """Writes the files of `folder` into `archive`, below the folder's own name, in the order of their names."""
    files = sorted((path.relative_to(folder.parent).as_posix(), path) for path in folder.rglob("*") if path.is_file())
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as packed:
        for name, path in files:
            checkpoint()
            packed.write(path, name)


def package(manifest_file: Path, out_dir: Path, *, project_dir: Path, runner: Runner,
            imports: Imports = pe_imports.imported_libraries, release_url: str | None = None,
            checkpoint: Callable[[], None] = lambda: None,
            build_number: Callable[[Path], int] = package_app.commit_count) -> Path:
    """Makes `<out_dir>/BagiEngine/` and its zip from the manifest's target and returns `out_dir`, resolved.

    `runner` runs the cook, `imports` reads the binaries, `checkpoint` raises to give the export up, `build_number` gives the
    package's build from the engine's repository. Whatever fails or raises, a package that was in `out_dir` stays as it was."""
    if release_url is not None:
        package_app.check_release_url(release_url)
    manifest = package_desktop.read_manifest(manifest_file)
    version = package_app.engine_version(manifest.engine_root)
    out = out_dir.resolve()
    # The manifest lies in <build folder>/export/
    package_desktop.check_output(out, (manifest.engine_root, manifest.game_root), project_dir, manifest_file.resolve().parent.parent)
    with package_desktop.partial_package(out) as partial:
        partial.mkdir(parents=True)
        # First: it makes what a killed export leaves behind replaceable
        (partial / MARKER_NAME).write_text(f"{APP_FOLDER}/{APP_FOLDER}{manifest.executable.suffix}\n", encoding="utf-8")
        folder = partial / APP_FOLDER
        binaries = _assemble(manifest, folder)
        _check_imports(binaries, manifest.executable.parent, imports)
        content = folder / CONTENT_FOLDER
        package_app.copy_editor_content(manifest, content, checkpoint)
        package_app.cook_shaders(binaries[0], content, runner)
        checkpoint()
        # After the cook, which must read the content without the overlay
        package_app.write_platform(content, PLATFORM_CONFIG, release_url, build_number(manifest.engine_root))
        _zip(folder, partial / zip_name(version), checkpoint)
    return out
