"""Assembles a built editor, or with `play` an app's own app, into a folder for a Windows PC and a zip of it, from the manifest its
build wrote. Standard library only.

The layout, the order of the steps and why: tools/export/CLAUDE.md, "The Windows package" and "An app's Windows package". The command
line is export.py.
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
# A clean Windows has none of these: they come with a compiler or its redistributable (msvcrt.dll and msvcp_win.dll are the system's own)
COMPILER_RUNTIME = re.compile(
    r"vcruntime|msvcp\d|msvcr\d|concrt|vccorlib|vcomp|ucrtbased\.dll|clang_rt|libc\+\+|libunwind|libgcc|libstdc\+\+|libwinpthread",
    re.IGNORECASE)
# Not a part of Windows either: a GPU driver installs one, which a machine may not have
VULKAN_LOADER = "vulkan-1.dll"

# The DLL names a binary imports
Imports = Callable[[Path], list[str]]


def zip_name(version: str) -> str:
    return f"{APP_FOLDER}-{version}-windows-{ARCHITECTURE}.zip"


def play_zip_name(target: str) -> str:
    # No version: a CI job names the file it hands on beforehand (pipelines.toml)
    return f"{target}-windows-{ARCHITECTURE}.zip"


def is_app_executable(name: str) -> bool:
    """Whether the first line of a marker names the executable of this package in its folder, `<folder>/<folder>[.exe]`: the
    editor's or an app's own app, each started as its own config says."""
    folder, separator, executable = name.partition("/")
    # Nothing that leaves the package folder: a named folder, not . or .., no backslash (a separator on Windows), no colon (a drive)
    return (bool(separator and folder) and folder not in (".", "..") and "\\" not in name and ":" not in name
            and executable in (folder, f"{folder}.exe"))


def _assemble(manifest: Manifest, folder: Path, executable_name: str, line: str | None) -> list[Path]:
    """Makes `folder` with the program, the marker with the second `line` (none: the executable's line only), and returns its binaries, the executable first."""
    folder.mkdir()
    executable = folder / executable_name
    shutil.copy2(manifest.executable, executable)
    binaries = [executable]
    for library in manifest.libraries:
        shutil.copy(library.source, folder / library.name)
        binaries.append(folder / library.name)
    # The executable reads content/ because of the marker beside it
    (folder / MARKER_NAME).write_text(executable.name + "\n" + (line + "\n" if line else ""), encoding="utf-8")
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
            build_number: Callable[[Path], int] = package_app.commit_count, play: bool = False, release: bool = False,
            manifest: Manifest | None = None, build_folder: Path | None = None, sources: tuple[Path, ...] = ()) -> Path:
    """Makes `<out_dir>/BagiEngine/` and its zip from the manifest's target and returns `out_dir`, resolved.

    With `play` it is the app's own app instead: `<out_dir>/<target>/` and `<target>-windows-x64.zip`, and `release` ships cooked config.
    `runner` runs the cook, `imports` reads the binaries, `checkpoint` raises to give the export up, `build_number` counts the
    commits of a root for the editor's build (package_app.editor_build). `manifest` takes the place of what `manifest_file` says,
    whose build folder stays protected; `build_folder` is where the build's executable lies when the manifest's is a copy of it; `sources` are folders the
    output must keep clear of as of a content root. Whatever fails or raises, a package that was in `out_dir` stays as it was."""
    if release_url is not None:
        package_app.check_release_url(release_url)
        if play:
            raise PackageError("--release-url is the editor's: an app's own app asks for no newer release")
    manifest = manifest or package_desktop.read_manifest(manifest_file)
    # Read before anything is written, so an app without a usable file is refused at once
    play_config = package_app.play_application_config(manifest, PLATFORM_CONFIG) if play else b""
    suffix = manifest.executable.suffix
    app_folder = manifest.executable.stem if play else APP_FOLDER
    archive = (play_zip_name(app_folder) if play else
               zip_name(package_app.changelog_version(manifest) or package_app.engine_version(manifest.engine_root)))
    out = out_dir.resolve()
    # The manifest lies in <build folder>/export/
    package_desktop.check_output(out, (manifest.engine_root, manifest.app_root, *sources), project_dir, manifest_file.resolve().parent.parent)
    with package_desktop.partial_package(out) as partial:
        partial.mkdir(parents=True)
        # First: it makes what a killed export leaves behind replaceable
        (partial / MARKER_NAME).write_text(f"{app_folder}/{app_folder}{suffix}\n", encoding="utf-8")
        folder = partial / app_folder
        # The suffix of the build's own file: none where the layout is made from a build of another system
        # A debug app package keeps its writes in its folder, as package_desktop's does
        line = package_desktop.EDITOR_LINE if not play else package_desktop.BUNDLE_LINE if release else None
        binaries = _assemble(manifest, folder, f"{app_folder}{suffix}", line)
        _check_imports(binaries, build_folder or manifest.executable.parent, imports)
        content = folder / CONTENT_FOLDER
        if play:
            package_app.copy_app_content(manifest, content, checkpoint)
            # A release ships the cooked config, a debug one the XML and the cooked shaders
            if release:
                package_desktop.cook_content(binaries[0], content, runner)
            else:
                package_app.cook_shaders(binaries[0], content, runner)
        else:
            package_app.copy_editor_content(manifest, content, checkpoint)
            package_app.cook_shaders(binaries[0], content, runner)
        checkpoint()
        # After the cook, which must read the content without the overlay
        if play:
            overlay = content / package_app.PLATFORM_FOLDER / "config"
            overlay.mkdir(parents=True)
            (overlay / package_app.APPLICATION_CONFIG_NAME).write_bytes(play_config)
        else:
            package_app.write_platform(content, PLATFORM_CONFIG, release_url, package_app.editor_build(manifest, build_number))
        _zip(folder, partial / archive, checkpoint)
    return out
