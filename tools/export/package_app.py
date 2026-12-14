"""Assembles a built game into a macOS app bundle and a zip of it, from the manifest its build wrote. Standard library only.

The layout, the order of the steps and why: tools/export/CLAUDE.md, "The macOS app". What every package of the editor has (its
content, the cooked shaders, the platform layer) is here too, for package_windows.py. The command line is export.py.
"""

from __future__ import annotations

import html
import shutil
import subprocess
import sys
from collections.abc import Callable
from pathlib import Path, PurePosixPath

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "changelog"))

import changelog  # noqa: E402
import package_desktop  # noqa: E402
from package_desktop import CONTENT_FOLDER, ENGINE_FOLDER, GAME_FOLDER, MARKER_NAME, NOTICES_NAME, Manifest, PackageError, Runner  # noqa: E402

APP_NAME = "BagiEngine"
BUNDLE_NAME = f"{APP_NAME}.app"
BUNDLE_ID = "dev.bagiengine.editor"
# The content readers use floating std::from_chars, which Apple's libc++ has from this version
MINIMUM_SYSTEM = "26.0"
ARCHITECTURE = "arm64"
DOCUMENTS_USAGE = "BagiEngine opens and saves the project folders you choose."
# src/Modules/BECore/FileSystem/PackagedContent.h reads them
PLATFORM_FOLDER = "platform"
# The marker's second line: the program keeps its writes out of a package of the editor
EDITOR_LINE = "editor"
# The game's templates of new projects lie beside its config/ and assets/ (BECore/FileSystem/ProjectTemplates.h)
TEMPLATES_FOLDER = "templates"
# What the platform layer of the app puts over the game's content
PLATFORM_CONFIG = Path(__file__).resolve().parent / "macos" / "config"
# The editor reads it and asks its address for a newer release (src/Widgets/EditorLayout/CLAUDE.md)
RELEASE_CONFIG_NAME = "ReleaseConfig.xml"
RELEASE_SCHEMES = ("https://", "file://")
# What every Mac has; every other library of the program travels in the bundle
SYSTEM_PREFIXES = ("/usr/lib/", "/System/Library/")
# Paths the loader resolves from the file that asks
RELATIVE_PREFIXES = ("@executable_path", "@loader_path")

# The output of `otool <arguments>`
Otool = Callable[[list[str]], str]


def otool_output(arguments: list[str]) -> str:
    try:
        result = subprocess.run(["otool", *arguments], capture_output=True, text=True)
    except OSError as error:
        raise PackageError(f"cannot run otool: {error}") from error
    if result.returncode != 0:
        raise PackageError(f"otool {' '.join(arguments)} failed: {result.stderr.strip()}")
    return result.stdout


def check_release_url(url: str) -> None:
    """Refuses an address the editor would not ask."""
    if not url.startswith(RELEASE_SCHEMES) or not url.isascii() or not url.isprintable() or " " in url:
        raise PackageError(f"the release address must be {' or '.join(RELEASE_SCHEMES)} without spaces: {url!r}")


def is_bundle_executable(name: str) -> bool:
    """Whether the first line of a marker names the executable of an app bundle in its folder."""
    parts = PurePosixPath(name).parts
    return "/".join(parts) == name and len(parts) == 4 and parts[0].endswith(".app") and parts[1:3] == ("Contents", "MacOS") and parts[3] != ".."


def zip_name(version: str) -> str:
    return f"{APP_NAME}-{version}-macos-{ARCHITECTURE}.zip"


def engine_version(engine_root: Path) -> str:
    try:
        return changelog.version_text(changelog.read_version_header(engine_root))
    except changelog.ChangelogError as error:
        raise PackageError(f"cannot read the engine version: {error}") from error


def info_plist(executable: str, version: str) -> str:
    # Written by hand: plistlib needs pyexpat, which a Homebrew Python can lack (scenes.py)
    values = {
        "CFBundleDevelopmentRegion": "en",
        "CFBundleDisplayName": APP_NAME,
        "CFBundleExecutable": executable,
        "CFBundleIdentifier": BUNDLE_ID,
        "CFBundleInfoDictionaryVersion": "6.0",
        "CFBundleName": APP_NAME,
        "CFBundlePackageType": "APPL",
        "CFBundleShortVersionString": version,
        "CFBundleVersion": version,
        "LSMinimumSystemVersion": MINIMUM_SYSTEM,
        "NSDocumentsFolderUsageDescription": DOCUMENTS_USAGE,
    }
    entries = "".join(f"  <key>{key}</key>\n  <string>{html.escape(value, quote=False)}</string>\n" for key, value in values.items())
    return ('<?xml version="1.0" encoding="UTF-8"?>\n'
            '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">\n'
            '<plist version="1.0">\n<dict>\n'
            f"{entries}  <key>NSHighResolutionCapable</key>\n  <true/>\n"
            "</dict>\n</plist>\n")


def _assemble(manifest: Manifest, app: Path, version: str, checkpoint: Callable[[], None]) -> list[Path]:
    """Makes the bundle and returns its binaries, the libraries first and the executable last."""
    binaries_folder = app / "Contents" / "MacOS"
    resources = app / "Contents" / "Resources"
    binaries_folder.mkdir(parents=True)
    resources.mkdir()
    (app / "Contents" / "Info.plist").write_text(info_plist(manifest.executable.name, version), encoding="utf-8")
    binaries = []
    for library in manifest.libraries:
        shutil.copy(library.source, binaries_folder / library.name)
        binaries.append(binaries_folder / library.name)
    shutil.copy2(manifest.executable, binaries_folder / manifest.executable.name)
    binaries.append(binaries_folder / manifest.executable.name)
    # The executable reads Resources/content because of the marker beside it
    (resources / MARKER_NAME).write_text(f"{manifest.executable.name}\n{EDITOR_LINE}\n", encoding="utf-8")
    shutil.copyfile(manifest.notices, resources / NOTICES_NAME)
    copy_editor_content(manifest, resources / CONTENT_FOLDER, checkpoint)
    return binaries


def copy_editor_content(manifest: Manifest, content: Path, checkpoint: Callable[[], None]) -> None:
    """Copies the content of the two roots into `content`, the game's templates of new projects among it."""
    package_desktop.copy_content(manifest.engine_root, content / ENGINE_FOLDER, checkpoint)
    package_desktop.copy_content(manifest.game_root, content / GAME_FOLDER, checkpoint, (*package_desktop.MOUNT_FOLDERS, TEMPLATES_FOLDER))


def _dependencies(listing: str) -> list[str]:
    """The libraries of `otool -L`, each once; a fat file lists them per architecture."""
    names = (line.strip().split(" (compatibility")[0] for line in listing.splitlines() if line.startswith("\t"))
    return list(dict.fromkeys(names))


def _rpaths(listing: str) -> list[str]:
    """The LC_RPATH entries of `otool -l`, each once."""
    found = []
    in_rpath = False
    for line in listing.splitlines():
        words = line.split()
        if words[:1] == ["cmd"]:
            in_rpath = words[1:] == ["LC_RPATH"]
        elif in_rpath and words[:1] == ["path"]:
            found.append(line.strip().removeprefix("path ").rsplit(" (offset", 1)[0])
    return list(dict.fromkeys(found))


def _relocate(binaries: list[Path], runner: Runner, otool: Otool) -> None:
    """Takes the folders of the build machine out of the binaries' search paths and checks that the bundle holds what they load."""
    folder = binaries[-1].parent
    shipped = {binary.name for binary in binaries}
    asked_by_search_path = False
    executable_searches_its_folder = False
    for binary in binaries:
        for rpath in _rpaths(otool(["-l", str(binary)])):
            if not rpath.startswith(RELATIVE_PREFIXES):
                if runner(["install_name_tool", "-delete_rpath", rpath, str(binary)], folder) != 0:
                    raise PackageError(f"cannot delete the search path {rpath} of {binary.name}")
            elif binary == binaries[-1] and rpath.rstrip("/") in RELATIVE_PREFIXES:
                executable_searches_its_folder = True
        for dependency in _dependencies(otool(["-L", str(binary)])):
            if dependency.startswith(SYSTEM_PREFIXES):
                continue
            prefix, _, name = dependency.partition("/")
            if prefix not in ("@rpath", *RELATIVE_PREFIXES) or name not in shipped:
                raise PackageError(f"{binary.name} loads {dependency}, which is neither a system library nor in the bundle")
            asked_by_search_path = asked_by_search_path or prefix == "@rpath"
    if asked_by_search_path and not executable_searches_its_folder:
        raise PackageError(f"{binaries[-1].name} has no search path @executable_path, so it would not find its libraries")


def _sign(path: Path, runner: Runner) -> None:
    """Ad-hoc: no identity. The last signature of the bundle's own folder seals its resources."""
    if runner(["codesign", "--force", "--sign", "-", str(path)], path.parent) != 0:
        raise PackageError(f"cannot sign {path}")


def cook_shaders(executable: Path, content: Path, runner: Runner) -> None:
    """Puts the cooked shaders beside their sources: the machines the app runs on have no shader tools. The configs stay XML."""
    with package_desktop.cooked_layers(executable, content, runner) as layers:
        for config, cooked in layers:
            for file in sorted(cooked.rglob("*.shaderbin")):
                target = config / file.relative_to(cooked)
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(file, target)


def release_config_text(url: str) -> str:
    return f'<?xml version="1.0"?>\n<root url="{html.escape(url)}"/>\n'


def write_platform(content: Path, overlay: Path, release_url: str | None) -> None:
    """Makes the platform layer of the packaged `content`: the files of `overlay` and, with an address, the release config."""
    config = content / PLATFORM_FOLDER / "config"
    shutil.copytree(overlay, config, copy_function=shutil.copyfile)
    if release_url is not None:
        (config / RELEASE_CONFIG_NAME).write_text(release_config_text(release_url), encoding="utf-8")


def package(manifest_file: Path, out_dir: Path, *, project_dir: Path, runner: Runner, otool: Otool = otool_output,
            release_url: str | None = None, checkpoint: Callable[[], None] = lambda: None) -> Path:
    """Makes `<out_dir>/BagiEngine.app` and its zip from the manifest's target and returns that folder, resolved.

    `runner` runs the tools and the cook, `otool` reads the binaries, `checkpoint` raises to give the export up. Whatever fails
    or raises, a package that was in `out_dir` stays as it was."""
    if release_url is not None:
        check_release_url(release_url)
    manifest = package_desktop.read_manifest(manifest_file)
    version = engine_version(manifest.engine_root)
    out = out_dir.resolve()
    # The manifest lies in <build folder>/export/
    package_desktop.check_output(out, (manifest.engine_root, manifest.game_root), project_dir, manifest_file.resolve().parent.parent)
    with package_desktop.partial_package(out) as partial:
        partial.mkdir(parents=True)
        # First: it makes what a killed export leaves behind replaceable
        (partial / MARKER_NAME).write_text(f"{BUNDLE_NAME}/Contents/MacOS/{manifest.executable.name}\n", encoding="utf-8")
        app = partial / BUNDLE_NAME
        binaries = _assemble(manifest, app, version, checkpoint)
        _relocate(binaries, runner, otool)
        # Before the cook: the system kills a program whose binary changed after it was signed
        for binary in binaries:
            _sign(binary, runner)
        content = app / "Contents" / "Resources" / CONTENT_FOLDER
        cook_shaders(binaries[-1], content, runner)
        checkpoint()
        # After the cook, which must read the content without the overlay
        write_platform(content, PLATFORM_CONFIG, release_url)
        _sign(app, runner)
        if runner(["codesign", "--verify", "--deep", "--strict", str(app)], partial) != 0:
            raise PackageError(f"the signature of {BUNDLE_NAME} does not verify")
        # ditto, not a zip library: it keeps the executable bits and the signature
        if runner(["ditto", "-c", "-k", "--keepParent", str(app), str(partial / zip_name(version))], partial) != 0:
            raise PackageError("cannot zip the app")
        checkpoint()
    return out
