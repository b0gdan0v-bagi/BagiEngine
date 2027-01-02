"""Assembles a built target into a macOS app bundle and a zip of it, from the manifest its build wrote: the editor's download, or
an app's macOS app. Standard library only.

The layout, the order of the steps and why: tools/export/CLAUDE.md, "The macOS app" and "An app's macOS app". What every package of the
editor has (its content, the cooked shaders, the platform layer) is here too, for package_windows.py. The command line is export.py.
"""

from __future__ import annotations

import html
import shutil
import subprocess
import sys
from collections.abc import Callable
from pathlib import Path, PurePosixPath

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "changelog"))

import app_permissions  # noqa: E402
import changelog  # noqa: E402
import editor_identity  # noqa: E402
import package_desktop  # noqa: E402
import scenes  # noqa: E402
from package_desktop import APP_FOLDER, BUNDLE_LINE, CONTENT_FOLDER, EDITOR_LINE, ENGINE_FOLDER, MARKER_NAME, NOTICES_NAME, Manifest, PackageError, Runner  # noqa: E402

APP_NAME = "BagiEngine"
BUNDLE_NAME = f"{APP_NAME}.app"  # the editor's, unless the app names its own (editor_identity.py)
BUNDLE_ID = "dev.bagiengine.editor"
# The editor apps that have a page on the site: the site checks CFBundleIdentifier against the page's id, and the ids differ so
# that the apps' settings and permissions stay apart. A target not listed gets BUNDLE_ID, never a guessed one.
EDITOR_BUNDLE_IDS = {"BagiDemo": "dev.bagi.demoeditor", "BagiPlayer": "dev.bagi.editor"}
# An app's macOS app is named after its target, in the bundle id too
APP_ID_PREFIX = "dev.bagiengine."
# The content readers use floating std::from_chars, which Apple's libc++ has from this version
MINIMUM_SYSTEM = "26.0"
# The processors a macOS app can be built for, one per app: CMAKE_OSX_ARCHITECTURES and the zip's name take the value as it is
ARCHITECTURES = ("arm64", "x86_64")
DEFAULT_ARCHITECTURE = "arm64"
DOCUMENTS_USAGE = "{name} opens and saves the project folders you choose."
# src/Modules/BECore/FileSystem/PackagedContent.h reads them
PLATFORM_FOLDER = "platform"
# The identity the macOS apps are signed with, the environment variable that names another one, and what codesign takes for none
SIGNING_IDENTITY = "BagiEngine Mac"
SIGNING_IDENTITY_VARIABLE = "BAGIENGINE_MAC_IDENTITY"
AD_HOC = "-"
# The web player an editor's app carries for its Export button: the page, and the application config whose renderers a project's own
# takes on a page (tools/export/web/CLAUDE.md, "The player the editor carries")
WEB_PLAYER_FOLDER = "web-player"
WEB_PLAYER_PAGE_FOLDER = "page"
WEB_PLAYER_PAGE_FILES = ("manifest.json", "index.html")
# The ready Android player the app carries, unpacked, so that the editor reads plain files (src/Widgets/Export/CLAUDE.md)
ANDROID_PLAYER_FOLDER = "android-player"
# The game's templates of new projects lie beside its config/ and assets/ (BECore/FileSystem/ProjectTemplates.h)
TEMPLATES_FOLDER = "templates"
# The presets and workflows the editor lists and orders art with by itself (src/Widgets/ArtGen/Gpu/CLAUDE.md); the scripts beside them,
# the generation service among them, need Python and stay out
ARTGEN_FOLDERS = ("tools/artgen/presets", "tools/artgen/workflows")
# An app made from a project keeps the manifest in its content root, where the program reads its name and start scene
# (BECore/FileSystem/ProjectFolder.h)
PROJECT_MANIFEST = "project.xml"
# A game's root holds its own icon in this folder; the engine's default and the overlay lie in the one beside this file
MACOS_FOLDER = "macos"
ICON_NAME = "AppIcon"
ICON_FILE = f"{ICON_NAME}.icns"
DEFAULT_ICON = Path(__file__).resolve().parent / MACOS_FOLDER / ICON_FILE
# What the platform layer of the editor's app puts over the game's content
PLATFORM_CONFIG = Path(__file__).resolve().parent / MACOS_FOLDER / "config"
APPLICATION_CONFIG_NAME = "ApplicationConfig.xml"
# What an app's macOS app takes of PLATFORM_CONFIG's application config: the rest is the app's own
RENDERER_ATTRIBUTES = ("renderer", "fallbackRenderer")
PLAY_MODE = "Play"
# The editor reads it and asks its address for a newer release (src/Widgets/EditorLayout/AppUpdate/CLAUDE.md)
RELEASE_CONFIG_NAME = "ReleaseConfig.xml"
RELEASE_SCHEMES = ("https://", "file://")
# The product's switch of the editor's layout and first workspace (src/Widgets/EditorLayout/CLAUDE.md)
EDITOR_CONFIG_NAME = "EditorConfig.xml"
CHAT_WORKSPACE = "Chat"
EDITOR_CONFIG_TEXT = f'<?xml version="1.0"?>\n<root workspace="{CHAT_WORKSPACE}"/>\n'
# What every Mac has; every other library of the program travels in the bundle
SYSTEM_PREFIXES = ("/usr/lib/", "/System/Library/")
# Paths the loader resolves from the file that asks
RELATIVE_PREFIXES = ("@executable_path", "@loader_path")

# Writes a ready Android player into a folder (android_player.unpack); the second argument raises to give up
AndroidPlayer = Callable[[Path, Callable[[], None]], None]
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


# The output of `security <arguments>`
Security = Callable[[list[str]], str]


def security_output(arguments: list[str]) -> str:
    try:
        result = subprocess.run(["security", *arguments], capture_output=True, text=True)
    except OSError as error:
        raise PackageError(f"cannot run security: {error}") from error
    if result.returncode != 0:
        raise PackageError(f"security {' '.join(arguments)} failed: {result.stderr.strip()}")
    return result.stdout


def signing_identity(name: str, security: Security = security_output) -> str | None:
    """`name` when the keychain has a code signing identity of exactly that name, else None; for AD_HOC None without looking."""
    if name == AD_HOC:
        return None
    # Without -v, which hides a self-signed certificate that nobody has marked as trusted
    return name if f'"{name}"' in security(["find-identity", "-p", "codesigning"]) else None


def check_release_url(url: str) -> None:
    """Refuses an address the editor would not ask."""
    if not url.startswith(RELEASE_SCHEMES) or not url.isascii() or not url.isprintable() or " " in url:
        raise PackageError(f"the release address must be {' or '.join(RELEASE_SCHEMES)} without spaces: {url!r}")


def check_zip_name(name: str) -> None:
    """Refuses a zip name that is not a bare file name."""
    if not name.endswith(".zip") or name.startswith(".") or "/" in name or "\\" in name:
        raise PackageError(f"the zip name must be a file name ending .zip, without a folder: {name!r}")


def is_bundle_executable(name: str) -> bool:
    """Whether the first line of a marker names the executable of an app bundle in its folder."""
    parts = PurePosixPath(name).parts
    return "/".join(parts) == name and len(parts) == 4 and parts[0].endswith(".app") and parts[1:3] == ("Contents", "MacOS") and parts[3] != ".."


def zip_name(name: str, version: str, architecture: str) -> str:
    return f"{name}-{version}-macos-{architecture}.zip"


def play_zip_name(name: str, architecture: str) -> str:
    # No version: a CI job names the file it hands on beforehand (pipelines.toml)
    return f"{name}-macos-{architecture}.zip"


def play_bundle_id(name: str) -> str:
    return APP_ID_PREFIX + package_desktop.app_slug(name)


def editor_bundle_id(target: str) -> str:
    return EDITOR_BUNDLE_IDS.get(target, BUNDLE_ID)


def play_application_config(manifest: Manifest, overlay_folder: Path = PLATFORM_CONFIG) -> bytes:
    """The application config of an app's own app: the file the app reads, with the renderers of the platform's `overlay_folder`
    (macOS: Metal, Windows: Vulkan and the SDL renderer when it cannot start) and `mode="Play"`."""
    sources = [root / "config" / APPLICATION_CONFIG_NAME for root in (manifest.app_root, manifest.engine_root)]
    source = next((path for path in sources if path.is_file()), None)
    if source is None:
        raise PackageError(f"there is no {sources[0]} and no {sources[1]}")
    return play_config_of(source, overlay_folder)


def play_config_of(source: Path, overlay_folder: Path) -> bytes:
    """The application config `source` with the renderers of `overlay_folder`'s and `mode="Play"`, the rest kept."""
    overlay = scenes.root_attributes((overlay_folder / APPLICATION_CONFIG_NAME).read_bytes())
    values = {name: overlay[name] for name in RENDERER_ATTRIBUTES}
    text = scenes.set_root_attributes(source.read_bytes(), {**values, "mode": PLAY_MODE})
    if text is None:
        raise PackageError(f"{source} has no <root> element")
    return text


def chat_editor_config(manifest: Manifest) -> bytes:
    """`EditorConfig.xml` of the editor's app with `--chat`: the file the program would read, with the Chat workspace and the rest
    kept, since the platform layer replaces it whole."""
    sources = (root / "config" / EDITOR_CONFIG_NAME for root in (manifest.app_root, manifest.engine_root))
    source = next((path for path in sources if path.is_file()), None)
    if source is None:
        return EDITOR_CONFIG_TEXT.encode()
    text = scenes.set_root_attributes(source.read_bytes(), {"workspace": CHAT_WORKSPACE})
    if text is None:
        raise PackageError(f"{source} has no <root> element")
    return text


def app_icon(app_root: Path) -> Path:
    own = app_root / MACOS_FOLDER / ICON_FILE
    return own if own.is_file() else DEFAULT_ICON


def engine_version(engine_root: Path) -> str:
    try:
        return changelog.version_text(changelog.read_version_header(engine_root))
    except changelog.ChangelogError as error:
        raise PackageError(f"cannot read the engine version: {error}") from error


def app_version(manifest: Manifest) -> str:
    """The version of the app the manifest describes, the engine's for a manifest that has none."""
    return manifest.version or engine_version(manifest.engine_root)


def changelog_version(manifest: Manifest) -> str | None:
    """The version of an app that keeps a changelog, None for one that does not."""
    try:
        version = changelog.read_app_version(manifest.app_root)
    except changelog.ChangelogError as error:
        raise PackageError(f"cannot read the app version: {error}") from error
    return changelog.version_text(version) if version else None


def commit_count(root: Path) -> int:
    """The number of commits of HEAD of the repository holding `root`, the rule of the APK's version code
    (tools/mobile/apk_target.py), and of CFBundleVersion: the site orders a page's apps by it and refuses one that is not a whole
    number above its newest, so the dotted engine version cannot stand there. Outside a git checkout it is 1, which the site takes
    only on an empty page."""
    completed = subprocess.run(["git", "-C", str(root), "rev-list", "--count", "HEAD"], capture_output=True, text=True, check=False)
    count = completed.stdout.strip()
    return int(count) if completed.returncode == 0 and count.isdigit() and int(count) > 0 else 1


def _repository(root: Path) -> bytes | None:
    """The top folder of the git repository holding `root`, None outside git."""
    completed = subprocess.run(["git", "-C", str(root), "rev-parse", "--show-toplevel"], capture_output=True, check=False)
    return completed.stdout if completed.returncode == 0 else None


def editor_build(manifest: Manifest, build_number: Callable[[Path], int] = commit_count) -> int:
    """The build of the editor's package: the engine repository's count, plus the count of the app's repository when the app has
    one of its own. So it grows when only the app changed, and stays above the engine's count alone, which published packages
    of an app's editor may carry already."""
    build = build_number(manifest.engine_root)
    app = _repository(manifest.app_root)
    if app is not None and app != _repository(manifest.engine_root):
        build += build_number(manifest.app_root)
    return build


def info_plist(executable: str, version: str, build: int, *, name: str, bundle_id: str, documents_usage: str | None,
               usage: dict[str, str], engine: str | None = None) -> str:
    # Written by hand: plistlib needs pyexpat, which a Homebrew Python can lack (scenes.py)
    values = {
        "CFBundleDevelopmentRegion": "en",
        "CFBundleDisplayName": name,
        "CFBundleExecutable": executable,
        "CFBundleIconFile": ICON_NAME,
        "CFBundleIdentifier": bundle_id,
        "CFBundleInfoDictionaryVersion": "6.0",
        "CFBundleName": name,
        "CFBundlePackageType": "APPL",
        "CFBundleShortVersionString": version,
        "CFBundleVersion": str(build),
        "LSMinimumSystemVersion": MINIMUM_SYSTEM,
    }
    if engine:
        # Beside an app's own version, which hides which engine it was built on
        values["BagiEngineVersion"] = engine
    if documents_usage:
        values["NSDocumentsFolderUsageDescription"] = documents_usage
    # After the line above: the app's own text wins over the engine's for the same key
    values.update(usage)
    entries = "".join(f"  <key>{key}</key>\n  <string>{html.escape(value, quote=False)}</string>\n" for key, value in values.items())
    return ('<?xml version="1.0" encoding="UTF-8"?>\n'
            '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">\n'
            '<plist version="1.0">\n<dict>\n'
            f"{entries}  <key>NSHighResolutionCapable</key>\n  <true/>\n"
            "</dict>\n</plist>\n")


def _web_player_config(engine_root: Path) -> Path:
    return engine_root / "web" / "config" / APPLICATION_CONFIG_NAME


def check_web_player(page: Path, engine_root: Path) -> None:
    """Refuses a web player that lacks what an app has to carry of it."""
    for file in (*(page / name for name in WEB_PLAYER_PAGE_FILES), _web_player_config(engine_root)):
        if not file.is_file():
            raise PackageError(f"there is no {file}: the app cannot carry the web player")


def _copy_web_player(page: Path, engine_root: Path, carried: Path, checkpoint: Callable[[], None]) -> None:
    def copy_file(source: str, target: str) -> None:
        checkpoint()
        shutil.copyfile(source, target)

    shutil.copytree(page, carried / WEB_PLAYER_PAGE_FOLDER, copy_function=copy_file)
    shutil.copyfile(_web_player_config(engine_root), carried / APPLICATION_CONFIG_NAME)


def _assemble(manifest: Manifest, app: Path, version: str, engine: str | None, build: int, play: bool, usage: dict[str, str],
              bundle_id: str | None, web_player: Path | None, android_player: AndroidPlayer | None,
              checkpoint: Callable[[], None]) -> list[Path]:
    """Makes the bundle and returns its binaries, the libraries first and the executable last."""
    binaries_folder = app / "Contents" / "MacOS"
    resources = app / "Contents" / "Resources"
    binaries_folder.mkdir(parents=True)
    resources.mkdir()
    identifier = bundle_id or (play_bundle_id(app.stem) if play else editor_bundle_id(manifest.executable.name))
    plist = info_plist(manifest.executable.name, version, build, name=app.stem, bundle_id=identifier,
                       documents_usage=None if play else DOCUMENTS_USAGE.format(name=app.stem), usage=usage, engine=engine)
    (app / "Contents" / "Info.plist").write_text(plist, encoding="utf-8")
    binaries = []
    for library in manifest.libraries:
        shutil.copy(library.source, binaries_folder / library.name)
        binaries.append(binaries_folder / library.name)
    shutil.copy2(manifest.executable, binaries_folder / manifest.executable.name)
    binaries.append(binaries_folder / manifest.executable.name)
    # The executable reads Resources/content because of the marker beside it
    (resources / MARKER_NAME).write_text(f"{manifest.executable.name}\n{BUNDLE_LINE if play else EDITOR_LINE}\n", encoding="utf-8")
    shutil.copyfile(manifest.notices, resources / NOTICES_NAME)
    shutil.copyfile(app_icon(manifest.app_root), resources / ICON_FILE)
    if play:
        copy_app_content(manifest, resources / CONTENT_FOLDER, checkpoint)
    else:
        copy_editor_content(manifest, resources / CONTENT_FOLDER, checkpoint)
        if web_player:
            _copy_web_player(web_player, manifest.engine_root, resources / WEB_PLAYER_FOLDER, checkpoint)
        if android_player:
            android_player(resources / ANDROID_PLAYER_FOLDER, checkpoint)
    return binaries


def copy_app_content(manifest: Manifest, content: Path, checkpoint: Callable[[], None]) -> None:
    """Copies into `content` what an app's own app takes of the two roots, the manifest of a project among it."""
    for name, root in ((ENGINE_FOLDER, manifest.engine_root), (APP_FOLDER, manifest.app_root)):
        package_desktop.copy_content(root, content / name, checkpoint)
    package_desktop.copy_changelog(manifest.app_root, content / APP_FOLDER)
    project_manifest = manifest.app_root / PROJECT_MANIFEST
    if project_manifest.is_file():
        shutil.copyfile(project_manifest, content / APP_FOLDER / PROJECT_MANIFEST)


def copy_editor_content(manifest: Manifest, content: Path, checkpoint: Callable[[], None]) -> None:
    """Copies the content of the two roots into `content`, the app's templates of new projects and the engine's art starters among it."""
    package_desktop.copy_content(manifest.engine_root, content / ENGINE_FOLDER, checkpoint)
    for folder in ARTGEN_FOLDERS:
        for file in sorted((manifest.engine_root / folder).glob("*.json")):
            checkpoint()
            target = content / ENGINE_FOLDER / folder / file.name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(file, target)
    package_desktop.copy_content(manifest.app_root, content / APP_FOLDER, checkpoint, (*package_desktop.MOUNT_FOLDERS, TEMPLATES_FOLDER))
    package_desktop.copy_changelog(manifest.app_root, content / APP_FOLDER)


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


def _sign(path: Path, runner: Runner, identity: str) -> None:
    """`identity` is a certificate's name or AD_HOC. The last signature of the bundle's own folder seals its resources."""
    # A secure timestamp comes from Apple's server and only a notarised app needs one
    if runner(["codesign", "--force", "--sign", identity, "--timestamp=none", str(path)], path.parent) != 0:
        raise PackageError(f"cannot sign {path} with the identity {identity!r}")


def cook_shaders(executable: Path, content: Path, runner: Runner) -> None:
    """Puts the cooked shaders beside their sources: the machines the app runs on have no shader tools. The configs stay XML."""
    with package_desktop.cooked_layers(executable, content, runner) as layers:
        for config, cooked in layers:
            for file in sorted(cooked.rglob("*.shaderbin")):
                target = config / file.relative_to(cooked)
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(file, target)


def release_config_text(url: str, build: int | None = None) -> str:
    """`ReleaseConfig.xml`: the address the editor asks and, when known, the package's own build, which it compares with the answer's."""
    own = "" if build is None else f' build="{build}"'
    return f'<?xml version="1.0"?>\n<root url="{html.escape(url)}"{own}/>\n'


def write_platform(content: Path, overlay: Path, release_url: str | None, build: int, editor_config: bytes | None = None) -> None:
    """Makes the platform layer of the packaged `content`: the files of `overlay`, with an address the release config, which carries
    `build`, and `editor_config` as its editor config."""
    config = content / PLATFORM_FOLDER / "config"
    shutil.copytree(overlay, config, copy_function=shutil.copyfile)
    if release_url is not None:
        (config / RELEASE_CONFIG_NAME).write_text(release_config_text(release_url, build), encoding="utf-8")
    if editor_config is not None:
        (config / EDITOR_CONFIG_NAME).write_bytes(editor_config)


def package(manifest_file: Path, out_dir: Path, *, project_dir: Path, runner: Runner, otool: Otool = otool_output,
            play: bool = False, release: bool = False, release_url: str | None = None, chat: bool = False, archive_name: str | None = None,
            checkpoint: Callable[[], None] = lambda: None, build_number: Callable[[Path], int] = commit_count,
            identity: str | None = None, manifest: Manifest | None = None, bundle_id: str | None = None,
            sources: tuple[Path, ...] = (), web_player: Path | None = None, android_player: AndroidPlayer | None = None,
            architecture: str = DEFAULT_ARCHITECTURE) -> Path:
    """Makes the app bundle and its zip from the manifest's target and returns `out_dir`, resolved.

    Without `play` it is the editor, `BagiEngine.app` unless the app's macos/editor.json names it, and `release_url` is the address it
    asks for a newer release. With `play` it is the app's own macOS app, named after its executable, and `release` ships cooked
    config. `chat` (the editor's app only) has the editor
    open the Chat workspace (nothing is connected); `archive_name` names the zip instead of the versioned default. `runner` runs the tools and the cook,
    `otool` reads the binaries, `checkpoint` raises to give the export up, `build_number` counts the commits of a root for
    CFBundleVersion: the app root's for an app's own app, `editor_build` for the editor. `identity` names the certificate that
    signs, None signs ad hoc: the keychain is never asked here. `manifest` takes the place of what `manifest_file` says, whose build folder stays protected, `bundle_id` that
    of the id the name gives, and `sources` are folders the output must keep clear of as of a content root. `web_player` (the
    editor's app only) is a packaged page of the player built with no project, which the app carries, and `android_player` (the
    editor's app only) writes the ready Android player it carries. `architecture` is the processor the target was built for, which
    the zip's default name carries. Whatever fails or raises, a package that was in `out_dir` stays
    as it was."""
    if release_url is not None:
        check_release_url(release_url)
    if archive_name is not None:
        check_zip_name(archive_name)
    if chat and play:
        raise PackageError("--chat is the editor's: an app's macOS app only starts the app")
    if web_player and play:
        raise PackageError("the web player is the editor's: an app's macOS app exports nothing")
    if android_player and play:
        raise PackageError("the Android player is the editor's: an app's macOS app exports nothing")
    manifest = manifest or package_desktop.read_manifest(manifest_file)
    if web_player:
        check_web_player(web_player, manifest.engine_root)
    # The editor's app is the engine's product and an app's own macOS app carries the app's version; an app with a changelog names both
    changelog_of_app = changelog_version(manifest)
    version = changelog_of_app or (app_version(manifest) if play else engine_version(manifest.engine_root))
    engine = engine_version(manifest.engine_root) if changelog_of_app else None
    build = build_number(manifest.app_root) if play else editor_build(manifest, build_number)
    # Read before anything is written, so a game without a usable file is refused at once
    play_config = play_application_config(manifest) if play else b""
    chat_config = chat_editor_config(manifest) if chat else None
    # The editor's app of an app too: it runs the app's code, and macOS ends a program that uses a protected device without the text
    usage = app_permissions.read(manifest.app_root).usage
    own = None if play else editor_identity.read(manifest.app_root)
    name = manifest.executable.name if play else own.name if own else APP_NAME
    bundle = f"{name}.app"
    archive = archive_name or (play_zip_name(name, architecture) if play else zip_name(name, version, architecture))
    out = out_dir.resolve()
    signer = identity or AD_HOC
    # The manifest lies in <build folder>/export/
    package_desktop.check_output(out, (manifest.engine_root, manifest.app_root, *sources), project_dir, manifest_file.resolve().parent.parent)
    with package_desktop.partial_package(out) as partial:
        partial.mkdir(parents=True)
        # First: it makes what a killed export leaves behind replaceable
        (partial / MARKER_NAME).write_text(f"{bundle}/Contents/MacOS/{manifest.executable.name}\n", encoding="utf-8")
        app = partial / bundle
        identifier = bundle_id or (own.bundle_id if own else None)
        binaries = _assemble(manifest, app, version, engine, build, play, usage, identifier, web_player, android_player, checkpoint)
        _relocate(binaries, runner, otool)
        # Before the cook: the system kills a program whose binary changed after it was signed
        for binary in binaries:
            _sign(binary, runner, signer)
        content = app / "Contents" / "Resources" / CONTENT_FOLDER
        if play and release:
            package_desktop.cook_content(binaries[-1], content, runner)
        else:
            cook_shaders(binaries[-1], content, runner)
        checkpoint()
        # After the cook, which must read the content without the overlay
        if play:
            overlay = content / PLATFORM_FOLDER / "config"
            overlay.mkdir(parents=True)
            (overlay / APPLICATION_CONFIG_NAME).write_bytes(play_config)
        else:
            write_platform(content, PLATFORM_CONFIG, release_url, build, chat_config)
        _sign(app, runner, signer)
        if runner(["codesign", "--verify", "--deep", "--strict", str(app)], partial) != 0:
            raise PackageError(f"the signature of {bundle} does not verify")
        # For the log: macOS keeps an app's permissions over an update while the new build satisfies this requirement
        if identity and runner(["codesign", "-d", "-r-", str(app)], partial) != 0:
            raise PackageError(f"cannot read the designated requirement of {bundle}")
        # ditto, not a zip library: it keeps the executable bits and the signature
        if runner(["ditto", "-c", "-k", "--keepParent", str(app), str(partial / archive)], partial) != 0:
            raise PackageError("cannot zip the app")
        checkpoint()
    return out
