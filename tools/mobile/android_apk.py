#!/usr/bin/env python3
"""An APK of an app from an android-* build, and a run of it on a device or an emulator (tools/mobile/CLAUDE.md).

    android_apk.py build --manifest build/android-debug/android/BagiDemo.json [--out <apk>] [--package dev.bagi.demo] ...
    android_apk.py run   --apk <apk> [--device <serial>] [--seconds 20] [--screenshot <png>]

`build` reads the description CMake writes for the app (cmake/BagiAndroid.cmake) and packs, with the build tools of the Android SDK
and no Gradle: the app's library and SDL's, SDL's Java activity with the engine's (mobile/android/) and the app's own classes, the content
as the bundle that src/main.cpp unpacks (BECore/FileSystem/BundledContent.h) and the third-party notices. The manifest takes the
permissions and features of the app's permissions.json. It signs with the debug key unless a key is named; the passwords of a named key
are read from environment variables, never from an argument. Standard library only.

`run` installs the APK with adb, starts it, reads logcat until the engine logs the start of the app (or an error, or the time is up),
and takes a screenshot. Exit codes: 0 ok, 1 a failure (named), 2 a bad argument, 77 no SDK tool or no device.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile
from dataclasses import dataclass
from pathlib import Path
from typing import Callable, Iterable, Sequence

ENGINE_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE_ROOT / "tools" / "export"))
import app_permissions  # noqa: E402
from package_desktop import SKIPPED_NAMES, SKIPPED_SUFFIXES, PackageError, app_slug  # noqa: E402  (the skip and id rules of the desktop export, one for both)

# The names src/main.cpp and BECore read: BundleLayout (BundledContent.h) and PackageLayout (PackagedContent.h)
BUNDLE_FOLDER = "bagi"
INDEX_FILE = "bagi-files.txt"
MARKER_FILE = "bagi-package.txt"
CONTENT_FOLDER = "content"
ENGINE_FOLDER = "engine"
APP_FOLDER = "app"
PLATFORM_FOLDER = "platform"
MOUNT_FOLDERS = ("config", "assets")
# The app root's file beside the mount folders: an app root that is a project folder names itself and its start scene there
PROJECT_FILE = "project.xml"
# A phone has no shader tool: a desktop cook's `layer<k>/config/shaders/<Name>.shaderbin` stands for a descriptor's sources
SHADER_FOLDER = "shaders"
SHADER_SOURCE_SUFFIXES = (".slang", ".slangh")
SHADER_DESCRIPTOR_SUFFIX = ".shader"
SHADER_COOKED_SUFFIX = ".shaderbin"
NOTICES_NAME = "THIRD_PARTY_NOTICES.txt"

# The Java side of SDL comes from its own Android project template, the engine's activity on top
SDL_JAVA = ENGINE_ROOT / "external" / "SDL" / "android-project" / "app" / "src" / "main" / "java"
SDL_RES = ENGINE_ROOT / "external" / "SDL" / "android-project" / "app" / "src" / "main" / "res"
ENGINE_ANDROID = ENGINE_ROOT / "mobile" / "android"
ENGINE_MOBILE_CONFIG = ENGINE_ROOT / "mobile" / "config"

ORIENTATIONS = {"landscape": "sensorLandscape", "portrait": "sensorPortrait", "all": "fullSensor"}
TARGET_SDK = 35
JAVA_RELEASE = "11"
# Android 15 and later run on 16 KB pages: the uncompressed libraries of the APK are aligned to that (zipalign -P), and NDK r28+
# links them so
PAGE_ALIGN_KB = "16"
# The engine's site takes an APK of at most this size per app page (BagiEngineSite service/settings.py, DEFAULT_APP_MAX_MB)
MAX_APK_BYTES = 64 * 1024 * 1024

EXIT_OK = 0
EXIT_FAIL = 1
EXIT_USAGE = 2
EXIT_SKIP = 77

Runner = Callable[[Sequence[str]], subprocess.CompletedProcess]


class ApkError(Exception):
    """A failure the script names in one line."""


class MissingTool(ApkError):
    """An SDK tool, the JDK or a device is not there (exit 77)."""


@dataclass(frozen=True)
class AppBuild:
    target: str
    abi: str
    min_sdk: int
    build_type: str
    engine_root: Path
    app_root: Path
    notices: Path
    libraries: tuple[Path, ...]
    # The folder of a desktop cook (<desktop build>/cooked/<Target>); None in a description from before the field
    shader_dir: Path | None = None
    # The build has the editor panels (BE_WITH_EDITOR)
    editor: bool = False


def read_build(path: Path) -> AppBuild:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise ApkError(f"{path}: cannot read the build description: {error}") from error
    if data.get("format") != 1:
        raise ApkError(f"{path}: format {data.get('format')!r} is not 1")
    try:
        return AppBuild(
            target=str(data["target"]),
            abi=str(data["abi"]),
            min_sdk=int(data["minSdk"]),
            build_type=str(data["buildType"]),
            engine_root=Path(data["engineRoot"]),
            app_root=Path(data["appRoot"]),
            notices=Path(data["notices"]),
            libraries=tuple(Path(item) for item in data["libraries"]),
            shader_dir=Path(data["shaderDir"]) if data.get("shaderDir") else None,
            editor=bool(data.get("editor", False)),
        )
    except (KeyError, TypeError, ValueError) as error:
        raise ApkError(f"{path}: a field is missing or wrong: {error}") from error


# ----------------------------------------------------------------------------- the content bundle


def _skipped(name: str) -> bool:
    return name.startswith(".") or name in SKIPPED_NAMES or name.endswith(SKIPPED_SUFFIXES)


def _files_below(folder: Path) -> Iterable[Path]:
    for current, folders, files in os.walk(folder):
        folders[:] = sorted(name for name in folders if not _skipped(name))
        for name in sorted(files):
            if not _skipped(name):
                yield Path(current) / name


def _shader_descriptors(root: Path) -> list[str]:
    folder = root / "config" / SHADER_FOLDER
    return sorted(file.stem for file in folder.glob("*" + SHADER_DESCRIPTOR_SUFFIX)) if folder.is_dir() else []


def _cooked_shaders(build: AppBuild, roots: list[tuple[str, Path]]) -> dict[str, Path]:
    """The `.shaderbin` files of the desktop cook, by their path below the bundle folder. `roots` are the layers that have a config/,
    lowest first: the cook numbers its layers the same way. The engine's folder is required, the app's only when it has descriptors."""
    descriptors = {name: _shader_descriptors(root) for name, root in roots}
    cook = f"cmake --build <desktop preset> --target {build.target}Cook"
    if build.shader_dir is None:
        if any(descriptors.values()):
            raise ApkError(f"the shaders of {build.target} are descriptors and the build has no cooked shaders: run `{cook}` and configure the "
                           f"Android build with -DENGINE_ANDROID_SHADER_DIR=<desktop build>/cooked/{build.target}")
        return {}
    sources: dict[str, Path] = {}
    for layer, (name, _) in enumerate(roots):
        folder = build.shader_dir / f"layer{layer}" / "config" / SHADER_FOLDER
        if not folder.is_dir():
            if name == ENGINE_FOLDER or descriptors[name]:
                raise ApkError(f"{folder} does not exist: {build.shader_dir} is no cook of {build.target}; run `{cook}`")
            continue
        missing = [stem for stem in descriptors[name] if not (folder / (stem + SHADER_COOKED_SUFFIX)).is_file()]
        if missing:
            raise ApkError(f"the cook {build.shader_dir} has no {SHADER_COOKED_SUFFIX} of the {name} shaders {', '.join(missing)}: run `{cook}`")
        for file in sorted(folder.glob("*" + SHADER_COOKED_SUFFIX)):
            sources[f"{CONTENT_FOLDER}/{name}/config/{SHADER_FOLDER}/{file.name}"] = file
    return sources


def bundle_sources(build: AppBuild) -> dict[str, Path]:
    """Every file of the bundle by its path below the bundle folder; a later layer of the platform overlay wins over an earlier one."""
    sources: dict[str, Path] = {}
    all_roots = ((ENGINE_FOLDER, build.engine_root), (APP_FOLDER, build.app_root))
    for name, root in all_roots:
        for mount in MOUNT_FOLDERS:
            folder = root / mount
            if folder.is_dir():
                for file in _files_below(folder):
                    relative = file.relative_to(folder).as_posix()
                    if mount == "config" and relative.startswith(SHADER_FOLDER + "/") and relative.endswith(SHADER_SOURCE_SUFFIXES):
                        continue
                    sources[f"{CONTENT_FOLDER}/{name}/{mount}/{relative}"] = file
    project = build.app_root / PROJECT_FILE
    if project.is_file():
        sources[f"{CONTENT_FOLDER}/{APP_FOLDER}/{PROJECT_FILE}"] = project
    sources.update(_cooked_shaders(build, [(name, root) for name, root in all_roots if (root / "config").is_dir()]))
    # The phone's settings: the engine's mobile/config, then the game's own mobile/config over it, file by file
    for overlay in (build.engine_root / "mobile" / "config", build.app_root / "mobile" / "config"):
        if overlay.is_dir():
            for file in _files_below(overlay):
                sources[f"{CONTENT_FOLDER}/{PLATFORM_FOLDER}/config/{file.relative_to(overlay).as_posix()}"] = file
    return sources


def write_bundle(build: AppBuild, folder: Path) -> str:
    """Writes the bundle into @p folder (made empty first) and returns its stamp: a hash of every path and every file's bytes."""
    if folder.exists():
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    sources = bundle_sources(build)
    (folder / MARKER_FILE).write_bytes((build.target + "\n").encode("utf-8"))  # bytes: write_text ends a line with \r\n on Windows
    names = [MARKER_FILE]
    digest = hashlib.sha256()
    for relative in sorted(sources):
        target = folder / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(sources[relative], target)
        names.append(relative)
    for relative in names:
        digest.update(relative.encode("utf-8") + b"\0")
        digest.update(hashlib.sha256((folder / relative).read_bytes()).digest())
    stamp = digest.hexdigest()
    (folder / INDEX_FILE).write_bytes(("\n".join([stamp, *names]) + "\n").encode("utf-8"))
    return stamp


# ----------------------------------------------------------------------------- the SDK


def find_sdk(explicit: str | None) -> Path:
    candidates = [explicit, os.environ.get("ANDROID_HOME"), os.environ.get("ANDROID_SDK_ROOT")]
    if sys.platform == "darwin":
        candidates.append(str(Path.home() / "Library" / "Android" / "sdk"))
    elif os.name == "nt":
        candidates.append(str(Path(os.environ.get("LOCALAPPDATA", "")) / "Android" / "Sdk"))
    else:
        candidates.append(str(Path.home() / "Android" / "Sdk"))
    for candidate in candidates:
        if candidate and (Path(candidate) / "platform-tools").is_dir():
            return Path(candidate)
    raise MissingTool("no Android SDK: set ANDROID_HOME (the folder with platform-tools/ and build-tools/)")


def _version_key(name: str) -> tuple[int, ...]:
    return tuple(int(part) for part in re.findall(r"\d+", name))


def newest(folder: Path, pattern: str) -> Path:
    found = sorted((path for path in folder.glob(pattern) if path.is_dir()), key=lambda path: _version_key(path.name))
    if not found:
        raise MissingTool(f"nothing matches {folder / pattern}: install it with sdkmanager")
    return found[-1]


ANDROID_STUDIO_JDK = Path("/Applications/Android Studio.app/Contents/jbr/Contents/Home")


def find_java_tool(name: str) -> str:
    home = os.environ.get("JAVA_HOME")
    candidates = [Path(home) / "bin" / name] if home else []
    if sys.platform == "darwin":
        candidates.append(ANDROID_STUDIO_JDK / "bin" / name)
    for candidate in candidates:
        if candidate.is_file():
            # d8 and apksigner are scripts that look for java themselves: JAVA_HOME of this JDK lets them find it
            os.environ.setdefault("JAVA_HOME", str(candidate.parents[1]))
            return str(candidate)
    found = shutil.which(name)
    if found is None:
        raise MissingTool(f"no {name}: set JAVA_HOME to a JDK (Android Studio's own is found on macOS)")
    return found


@dataclass(frozen=True)
class Tools:
    sdk: Path
    build_tools: Path
    android_jar: Path
    javac: str
    keytool: str

    def tool(self, name: str) -> str:
        path = self.build_tools / (name + (".bat" if os.name == "nt" and name in ("d8", "apksigner") else ""))
        if not path.exists():
            raise MissingTool(f"no {path}")
        return str(path)

    def adb(self) -> str:
        path = self.sdk / "platform-tools" / ("adb.exe" if os.name == "nt" else "adb")
        if not path.exists():
            raise MissingTool(f"no {path}")
        return str(path)


def find_tools(sdk: str | None) -> Tools:
    root = find_sdk(sdk)
    platform = newest(root / "platforms", "android-*")
    jar = platform / "android.jar"
    if not jar.is_file():
        raise MissingTool(f"no {jar}")
    return Tools(sdk=root, build_tools=newest(root / "build-tools", "*"), android_jar=jar, javac=find_java_tool("javac"),
                 keytool=find_java_tool("keytool"))


def run_tool(command: Sequence[str], runner: Runner | None = None) -> subprocess.CompletedProcess:
    result = (runner or _run)(command)
    if result.returncode != 0:
        output = (result.stdout or "") + (result.stderr or "")
        raise ApkError(f"{Path(command[0]).name} failed ({result.returncode}): {output.strip()[-2000:]}")
    return result


def _run(command: Sequence[str]) -> subprocess.CompletedProcess:
    return subprocess.run(list(command), capture_output=True, text=True, encoding="utf-8", errors="replace", check=False)


# ----------------------------------------------------------------------------- the APK


@dataclass(frozen=True)
class Signing:
    keystore: Path
    alias: str
    store_password: str
    key_password: str


@dataclass(frozen=True)
class KeyFiles:
    """A key that apksigner takes with no password: unencrypted PKCS#8 DER and its certificate (tools/export/android_signing.py)."""
    key: Path
    certificate: Path


def debug_signing(tools: Tools, runner: Runner | None = None) -> Signing:
    """The SDK's own debug key (~/.android/debug.keystore), made the way Android Studio makes it when there is none."""
    keystore = Path.home() / ".android" / "debug.keystore"
    if not keystore.is_file():
        keystore.parent.mkdir(parents=True, exist_ok=True)
        run_tool([tools.keytool, "-genkeypair", "-keystore", str(keystore), "-storepass", "android", "-alias", "androiddebugkey",
                  "-keypass", "android", "-keyalg", "RSA", "-keysize", "2048", "-validity", "10000", "-dname",
                  "CN=Android Debug,O=Android,C=US"], runner)
    return Signing(keystore, "androiddebugkey", "android", "android")


def named_signing(keystore: str, alias: str, store_env: str, key_env: str | None) -> Signing:
    store_password = os.environ.get(store_env)
    if not store_password:
        raise ApkError(f"the key {keystore}: the environment variable {store_env} with its password is not set")
    key_password = os.environ.get(key_env) if key_env else store_password
    if not key_password:
        raise ApkError(f"the key {keystore}: the environment variable {key_env} with the password of the key is not set")
    if not Path(keystore).is_file():
        raise ApkError(f"the key {keystore} does not exist")
    return Signing(Path(keystore), alias, store_password, key_password)


def default_package(target: str) -> str:
    return f"dev.bagi.{app_slug(target)}"


@dataclass(frozen=True)
class ApkNames:
    package: str
    label: str
    orientation: str
    file: str


def default_names(target: str, editor: bool) -> ApkNames:
    """What an APK gets when the command names nothing. An editor build has a package, a label and a file of its own, so it installs
    beside the player APK of the app, and it is turned to whichever way the person works."""
    if editor:
        return ApkNames(f"{default_package(target)}.editor", f"{target} Editor", "all", f"{target}Editor.apk")
    return ApkNames(default_package(target), target, "landscape", f"{target}.apk")


PACKAGE_PATTERN = re.compile(r"^[a-zA-Z][a-zA-Z0-9_]*(\.[a-zA-Z][a-zA-Z0-9_]*)+$")


# A feature or permission the template declares by name; the kind is the first group
_DECLARED_ELEMENT = re.compile(r'<uses-(feature|permission)\s+android:name="([^"]+)"')


def _app_elements(declarations: app_permissions.Declarations, template: str) -> str:
    """The app's lines of the manifest, each after a line break; refuses a name the template already has, since which of the two
    conditions would hold is anyone's guess."""
    taken = set(_DECLARED_ELEMENT.findall(template))
    for kind, entries in (("feature", declarations.features), ("permission", declarations.permissions)):
        for entry in entries:
            if (kind, entry.name) in taken:
                raise ApkError(f"{entry.name} is already declared by the engine's manifest (mobile/android/AndroidManifest.xml.in): "
                               f"take it out of {app_permissions.FILE_NAME}")
    lines = [f'<uses-feature android:name="{feature.name}" android:required="{"true" if feature.required else "false"}" />'
             for feature in declarations.features]
    for permission in declarations.permissions:
        limit = "" if permission.max_sdk is None else f' android:maxSdkVersion="{permission.max_sdk}"'
        flags = ' android:usesPermissionFlags="neverForLocation"' if permission.never_for_location else ""
        lines.append(f'<uses-permission android:name="{permission.name}"{limit}{flags} />')
    return "".join(f"\n    {line}" for line in lines)


def check_declarations(declarations: app_permissions.Declarations) -> None:
    """Refuses what no APK can declare beside the engine's manifest, for a caller that asks before its build."""
    _app_elements(declarations, (ENGINE_ANDROID / "AndroidManifest.xml.in").read_text(encoding="utf-8"))


def manifest_text(*, package: str, library: str, orientation: str, editor: bool = False,
                  declarations: app_permissions.Declarations = app_permissions.Declarations()) -> str:
    if not PACKAGE_PATTERN.match(package):
        raise ApkError(f"'{package}' is not an Android package name (two or more dot-separated names)")
    if orientation not in ORIENTATIONS:
        raise ApkError(f"orientation '{orientation}': one of {', '.join(ORIENTATIONS)}")
    text = (ENGINE_ANDROID / "AndroidManifest.xml.in").read_text(encoding="utf-8")
    values = {"@PACKAGE@": package, "@LIBRARY@": library, "@ORIENTATION@": ORIENTATIONS[orientation],
              "@EDITOR@": "true" if editor else "false", "@APP_ELEMENTS@": _app_elements(declarations, text)}
    for name, value in values.items():
        text = text.replace(name, value)
    return text


def _resource_string(text: str) -> str:
    """`text` as the value of a <string> resource that aapt2 keeps as it is."""
    text = text.replace("\\", "\\\\")
    text = text.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace("'", "\\'").replace('"', '\\"')
    # A string that starts with one of these is a reference to another resource
    return "\\" + text if text.startswith(("@", "?")) else text


def write_resources(folder: Path, label: str, icon: Path | None = None) -> None:
    """SDL's template resources (its theme, and its icon unless @p icon is given) with the app's name as the label. One PNG serves every
    screen density: Android scales it."""
    shutil.copytree(SDL_RES, folder, dirs_exist_ok=True)
    if icon is not None:
        for template in folder.glob("mipmap-*/ic_launcher.png"):
            shutil.copyfile(icon, template)
    (folder / "values" / "strings.xml").write_text(
        f'<?xml version="1.0" encoding="utf-8"?>\n<resources>\n    <string name="app_name">{_resource_string(label)}</string>\n</resources>\n',
        encoding="utf-8")


def _java_sources(app_root: Path) -> list[str]:
    sources = [path for root in (SDL_JAVA, ENGINE_ANDROID / "java") for path in root.rglob("*.java")]
    own = app_root / "mobile" / "android" / "java"
    # The engine's own apps may have the engine's root as theirs: javac refuses a class it is given twice
    if own.is_dir() and not own.samefile(ENGINE_ANDROID / "java"):
        sources += [path for path in _files_below(own) if path.suffix == ".java"]
    return sorted(str(path) for path in sources)


def compile_java(tools: Tools, work: Path, min_sdk: int, app_root: Path, runner: Runner | None = None) -> Path:
    classes = work / "classes"
    dex = work / "dex"
    for folder in (classes, dex):
        if folder.exists():
            shutil.rmtree(folder)
        folder.mkdir(parents=True)
    run_tool([tools.javac, "--release", JAVA_RELEASE, "-nowarn", "-encoding", "UTF-8", "-classpath", str(tools.android_jar), "-d",
              str(classes), *_java_sources(app_root)], runner)
    class_files = sorted(str(path) for path in classes.rglob("*.class"))
    run_tool([tools.tool("d8"), "--release", "--min-api", str(min_sdk), "--lib", str(tools.android_jar), "--output", str(dex),
              *class_files], runner)
    return dex / "classes.dex"


@dataclass(frozen=True)
class ApkOptions:
    out: Path
    package: str
    label: str
    version_code: int
    version_name: str
    orientation: str
    strip: bool
    debuggable: bool = False  # aapt2 --debug-mode: `adb shell run-as` reads the app's storage (the pull command)
    icon: Path | None = None  # A PNG in place of SDL's launcher icon
    size_warning: bool = True  # Off for an APK that does not go to the site, whose limit the warning is about


def check_built(build: AppBuild) -> None:
    """The files the build of the app leaves for its APK are there."""
    for library in build.libraries:
        if not library.is_file():
            raise ApkError(f"{library} is not built: cmake --build --preset <android preset> --target {build.target}")
    if not build.notices.is_file():
        raise ApkError(f"{build.notices} is not built (the third-party notices of {build.target})")


@dataclass(frozen=True)
class LinkedParts:
    """What an APK is made of before the alignment and the signature."""
    linked: Path  # aapt2's APK: the binary manifest, the resources and the assets
    dex: Path
    libraries: tuple[Path, ...]  # stripped when the options say so


def link_parts(build: AppBuild, options: ApkOptions, manifest_source: str, assets: Path, work: Path, tools: Tools,
               runner: Runner | None = None, log: Callable[[str], None] = print) -> LinkedParts:
    """Compiles the Java, links the resources with the manifest and `assets` and brings the libraries, all into `work`."""
    log("java: SDL's activity, the engine's and the app's own")
    dex = compile_java(tools, work, build.min_sdk, build.app_root, runner)

    manifest = work / "AndroidManifest.xml"
    manifest.write_text(manifest_source, encoding="utf-8")
    resources = work / "res"
    write_resources(resources, options.label, options.icon)
    compiled = work / "res.zip"
    run_tool([tools.tool("aapt2"), "compile", "--dir", str(resources), "-o", str(compiled)], runner)
    linked = work / "linked.apk"
    run_tool([tools.tool("aapt2"), "link", "-o", str(linked), "-I", str(tools.android_jar), "--manifest", str(manifest),
              "--min-sdk-version", str(build.min_sdk), "--target-sdk-version", str(TARGET_SDK), "--version-code",
              str(options.version_code), "--version-name", options.version_name, *(["--debug-mode"] if options.debuggable else []), "-A",
              str(assets), str(compiled)], runner)

    libraries = work / "lib"
    libraries.mkdir()
    for library in build.libraries:
        target = libraries / library.name
        if options.strip:
            run_tool([str(_ndk_strip(build)), "--strip-unneeded", "-o", str(target), str(library)], runner)
        else:
            shutil.copyfile(library, target)
    return LinkedParts(linked, dex, tuple(sorted(libraries.iterdir())))


def build_apk(build: AppBuild, options: ApkOptions, tools: Tools, signing: Signing | KeyFiles, runner: Runner | None = None,
              log: Callable[[str], None] = print) -> Path:
    check_built(build)
    if options.version_code < 1:
        raise ApkError("the version code must be 1 or more")
    if options.icon is not None and not options.icon.is_file():
        raise ApkError(f"the icon {options.icon} does not exist")
    # Before the work folder and the tools: a wrong permissions.json is refused at once
    try:
        declarations = app_permissions.read(build.app_root)
    except PackageError as error:
        raise ApkError(str(error)) from error
    manifest_source = manifest_text(package=options.package, library=build.target, orientation=options.orientation,
                                    editor=build.editor, declarations=declarations)

    work = options.out.parent / f"{options.out.stem}.work"
    if work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True)

    log(f"bundle: {build.engine_root} + {build.app_root}")
    assets = work / "assets"
    stamp = write_bundle(build, assets / BUNDLE_FOLDER)
    shutil.copyfile(build.notices, assets / NOTICES_NAME)

    parts = link_parts(build, options, manifest_source, assets, work, tools, runner, log)

    unaligned = work / "unaligned.apk"
    shutil.copyfile(parts.linked, unaligned)
    with zipfile.ZipFile(unaligned, "a") as archive:
        archive.write(parts.dex, "classes.dex", compress_type=zipfile.ZIP_DEFLATED)
        # Stored, not deflated: extractNativeLibs is false, so the system maps them straight from the APK
        for library in parts.libraries:
            archive.write(library, f"lib/{build.abi}/{library.name}", compress_type=zipfile.ZIP_STORED)

    aligned = work / "aligned.apk"
    run_tool([tools.tool("zipalign"), "-f", "-P", PAGE_ALIGN_KB, "4", str(unaligned), str(aligned)], runner)

    options.out.parent.mkdir(parents=True, exist_ok=True)
    if isinstance(signing, KeyFiles):
        key_arguments, signer = ["--key", str(signing.key), "--cert", str(signing.certificate)], runner
    else:
        key_arguments = ["--ks", str(signing.keystore), "--ks-key-alias", signing.alias, "--ks-pass", "env:BAGI_APK_STORE_PASS",
                         "--key-pass", "env:BAGI_APK_KEY_PASS"]
        signer = _with_passwords(runner, signing)
    run_tool([tools.tool("apksigner"), "sign", *key_arguments, "--out", str(options.out), str(aligned)], signer)
    size = options.out.stat().st_size
    log(f"apk: {options.out} ({size / 1024 / 1024:.1f} MB, content {stamp[:12]}, {options.package} {options.version_name} "
        f"({options.version_code}))")
    if options.size_warning and size > MAX_APK_BYTES:
        log(f"warning: {size} bytes is more than the {MAX_APK_BYTES} the site takes; a release build with --strip is smaller")
    print(f"BUILD_VERSION={options.version_code}")
    return options.out


def _with_passwords(runner: Runner | None, signing: Signing) -> Runner:
    """apksigner reads the passwords from the environment (env:), so they are never on a command line another process can read."""
    if runner is not None:
        return runner

    def run(command: Sequence[str]) -> subprocess.CompletedProcess:
        environment = dict(os.environ, BAGI_APK_STORE_PASS=signing.store_password, BAGI_APK_KEY_PASS=signing.key_password)
        return subprocess.run(list(command), capture_output=True, text=True, encoding="utf-8", errors="replace", check=False, env=environment)

    return run


def _ndk_strip(build: AppBuild) -> Path:
    cache = build.libraries[0].parents[1] / "CMakeCache.txt"
    ndk = ""
    if cache.is_file():
        match = re.search(r"^ANDROID_NDK_ROOT:PATH=(.*)$", cache.read_text(encoding="utf-8", errors="replace"), re.MULTILINE)
        ndk = match.group(1) if match else ""
    found = sorted(Path(ndk).glob("toolchains/llvm/prebuilt/*/bin/llvm-strip*")) if ndk else []
    if not found:
        raise MissingTool(f"no llvm-strip of the NDK (ANDROID_NDK_ROOT in {cache})")
    return found[0]


# ----------------------------------------------------------------------------- run on a device

LIFECYCLE_STEP_SECONDS = 15
START_LINE = re.compile(r"Run mode: \w+")
# logcat's brief format: "<priority>/<tag>(<pid>): <message>"; an engine line at Error or Fatal, a Java crash, a library the loader
# could not find, or a start-up failure of src/main.cpp (logged through SDL before the loggers exist)
FAILURE_LINE = re.compile(r"^[EF]/Bagi\b|FATAL EXCEPTION|dlopen failed|UnsatisfiedLinkError|The app's (storage|content)")


def judge_log(lines: Iterable[str]) -> tuple[bool, list[str]]:
    """Whether the start line came, and the lines that name a failure."""
    started = False
    failures: list[str] = []
    for line in lines:
        if START_LINE.search(line):
            started = True
        if FAILURE_LINE.search(line):
            failures.append(line.strip())
    return started, failures


def apk_package(tools: Tools, apk: Path, runner: Runner | None = None) -> str:
    output = run_tool([tools.tool("aapt2"), "dump", "packagename", str(apk)], runner).stdout.strip()
    if not output:
        raise ApkError(f"{apk}: no package name")
    return output.splitlines()[-1].strip()


def pick_device(tools: Tools, explicit: str | None, runner: Runner | None = None) -> str:
    lines = run_tool([tools.adb(), "devices"], runner).stdout.splitlines()[1:]
    devices = [line.split()[0] for line in lines if line.strip().endswith("device")]
    if explicit:
        if explicit not in devices:
            raise MissingTool(f"device {explicit} is not connected (adb devices: {', '.join(devices) or 'none'})")
        return explicit
    if not devices:
        raise MissingTool("no device or emulator: start one (tools/mobile/CLAUDE.md, 'Emulator') or plug a phone in")
    return devices[0]


def _logcat(adb: Sequence[str]) -> list[str]:
    return run_tool([*adb, "logcat", "-d", "-v", "brief", "-s", "Bagi:V", "SDL:V", "AndroidRuntime:E", "linker:E", "DEBUG:V"]).stdout.splitlines()


def start_command(adb: Sequence[str], package: str, engine_args: Sequence[str] = ()) -> list[str]:
    """`am start` of the app's activity; a debuggable build hands @p engine_args to the engine (BagiActivity.getArguments)."""
    command = [*adb, "shell", "am", "start", "-n", f"{package}/dev.bagi.engine.BagiActivity"]
    if engine_args:
        command += ["--esa", ARGUMENTS_EXTRA, ",".join(engine_args)]
    return command


def run_on_device(tools: Tools, apk: Path, device: str | None, seconds: float, screenshot: Path | None,
                  log: Callable[[str], None] = print, lifecycle: bool = False, lose_gl_context: bool = False) -> int:
    serial = pick_device(tools, device)
    adb = [tools.adb(), "-s", serial]
    package = apk_package(tools, apk)
    log(f"device {serial}: install {apk.name} ({package})")
    run_tool([*adb, "install", "-r", "-d", str(apk)])  # -d: a check of an older build over a newer one
    run_tool([*adb, "shell", "am", "force-stop", package])
    run_tool([*adb, "logcat", "-c"])
    run_tool(start_command(adb, package, [f"{LOSE_CONTEXT_FLAG}={LOSE_CONTEXT_FRAMES}"] if lose_gl_context else []))
    deadline = time.monotonic() + seconds
    started, failures = False, []
    while time.monotonic() < deadline:
        time.sleep(1)
        started, failures = judge_log(_logcat(adb))
        if failures or started:
            break
    if started and not failures:
        time.sleep(2)  # the first frames after the start line
        started, failures = judge_log(_logcat(adb))
    if lose_gl_context and started and not failures:
        missing = _wait_for(adb, [CONTEXT_REMADE_LINE], LIFECYCLE_STEP_SECONDS)
        if missing:
            log("lost GL context: missing or failed:\n  " + "\n  ".join(missing[:20]))
            return EXIT_FAIL
        time.sleep(2)  # frames in the new context
        started, failures = judge_log(_logcat(adb))
    if screenshot is not None:
        screenshot.parent.mkdir(parents=True, exist_ok=True)
        with screenshot.open("wb") as file:
            subprocess.run([*adb, "exec-out", "screencap", "-p"], stdout=file, check=False)
        log(f"screenshot: {screenshot}")
    # pidof exits 1 when the process is gone: that is an answer, not a failure of the tool
    alive = _run([*adb, "shell", "pidof", package]).stdout.strip()
    if failures:
        log("failure lines:\n  " + "\n  ".join(failures[:20]))
        return EXIT_FAIL
    if not started:
        log(f"no start line ('Run mode: ...') in {seconds:.0f} s")
        return EXIT_FAIL
    if not alive:
        log("the app started and then ended")
        return EXIT_FAIL
    if lifecycle:
        return check_lifecycle(adb, package, log)
    if lose_gl_context:
        log("ok: the app lost its GL context, made it again and runs")
        return EXIT_OK
    log("ok: the app started and runs")
    return EXIT_OK


BACKGROUND_LINE = "Lifecycle: entering the background"
FOREGROUND_LINE = "Lifecycle: back in the foreground"
QUIT_LINE = "Lifecycle: Back with no handler"
EDITOR_LINE = "Run mode: Editor"
ACTIVITY_END_LINE = "onDestroy()"  # SDL's activity logs it under the tag SDL
ARGUMENTS_EXTRA = "dev.bagi.args"  # BagiActivity.java
LOSE_CONTEXT_FLAG = "--webgl-lose-context"  # WebGlRendererBackend
LOSE_CONTEXT_FRAMES = 120
CONTEXT_REMADE_LINE = "the system took the GL context; made"


def lifecycle_verdict(lines: Iterable[str], expected: Sequence[str]) -> list[str]:
    """The expected lifecycle lines missing from the log, in their order, and the failure lines; empty is a pass."""
    text = list(lines)
    missing = [line for line in expected if not any(line in entry for entry in text)]
    return missing + judge_log(text)[1]


def _wait_for(adb: Sequence[str], expected: Sequence[str], seconds: float) -> list[str]:
    deadline = time.monotonic() + seconds
    problems = list(expected)
    while time.monotonic() < deadline:
        time.sleep(1)
        problems = lifecycle_verdict(_logcat(adb), expected)
        if not problems:
            break
    return problems


def check_lifecycle(adb: Sequence[str], package: str, log: Callable[[str], None] = print) -> int:
    """Home, then the app again, then Back: the engine logs each step (AppLifecycle), the process lives through Home and the activity
    ends at Back."""
    run_tool([*adb, "shell", "input", "keyevent", "KEYCODE_HOME"])
    problems = _wait_for(adb, [BACKGROUND_LINE], LIFECYCLE_STEP_SECONDS)
    if not problems and not _run([*adb, "shell", "pidof", package]).stdout.strip():
        problems = ["the app ended in the background"]
    if not problems:
        run_tool(start_command(adb, package))
        problems = _wait_for(adb, [BACKGROUND_LINE, FOREGROUND_LINE], LIFECYCLE_STEP_SECONDS)
    if not problems:
        time.sleep(1)  # a frame after the return
        # An editor starts with its notice about the kept edits open: the first Back closes that popup, the next one quits
        presses = 2 if any(EDITOR_LINE in line for line in _logcat(adb)) else 1
        for _ in range(presses):
            run_tool([*adb, "shell", "input", "keyevent", "KEYCODE_BACK"])
            time.sleep(1)  # the popup is gone in the next frame
        problems = _wait_for(adb, [BACKGROUND_LINE, FOREGROUND_LINE, QUIT_LINE], LIFECYCLE_STEP_SECONDS)
    if not problems:
        # The activity ends; Android may keep the process cached, so the process is no answer (a later start makes a new one)
        problems = _wait_for(adb, [BACKGROUND_LINE, FOREGROUND_LINE, QUIT_LINE, ACTIVITY_END_LINE], LIFECYCLE_STEP_SECONDS)
    if problems:
        log("lifecycle: missing or failed:\n  " + "\n  ".join(problems[:20]))
        return EXIT_FAIL
    log("ok: Home, the return and Back (the activity ended) are logged")
    return EXIT_OK


def pull_file(tools: Tools, package: str, name: str, out: Path, device: str | None, log: Callable[[str], None] = print) -> int:
    """A file of the app's storage (the working folder: `engine.log`, `profiler-trace.json`); the APK must be debuggable."""
    if "/" in name or name.startswith("."):
        raise ApkError(f"'{name}': a file name of the app's storage, no folder")
    serial = pick_device(tools, device)
    # Bytes, not text: a trace or a log is written as it came. run-as starts in the app's data folder; SDL's internal storage is files/
    result = subprocess.run([tools.adb(), "-s", serial, "exec-out", "run-as", package, "cat", f"files/{name}"], capture_output=True, check=False)
    if result.returncode != 0:
        raise ApkError(f"cannot read files/{name} of {package} (an APK built with --debuggable?): {result.stderr.decode(errors='replace').strip()}")
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(result.stdout)
    log(f"pulled {name}: {out} ({out.stat().st_size} bytes)")
    return EXIT_OK


# ----------------------------------------------------------------------------- command line


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    commands = parser.add_subparsers(dest="command", required=True)

    build = commands.add_parser("build", help="pack an APK from an android-* build")
    build.add_argument("--manifest", required=True, type=Path, help="<build dir>/android/<App>.json")
    build.add_argument("--out", type=Path, help="the APK (default <build dir>/apk/<App>.apk, <App>Editor.apk for a build with the editor)")
    build.add_argument("--package", help="the Android package name (default dev.bagi.<app>, with .editor for a build with the editor)")
    build.add_argument("--label", help="the name under the icon (default the target, <target> Editor for a build with the editor)")
    build.add_argument("--version-code", type=int, default=1)
    build.add_argument("--version-name", default="0.1")
    build.add_argument("--orientation", choices=sorted(ORIENTATIONS), help="default landscape, all for a build with the editor")
    build.add_argument("--debuggable", action="store_true", help="let `adb shell run-as` read the app's storage (the pull command)")
    build.add_argument("--keep-symbols", action="store_true",
                       help="pack the libraries unstripped (a debug library of the engine is over 100 MB; a debugger reads the build folder's copy)")
    build.add_argument("--keystore", help="sign with this key instead of the debug key")
    build.add_argument("--key-alias")
    build.add_argument("--store-pass-env", default="BAGI_KEYSTORE_PASSWORD", help="the variable that holds the keystore's password")
    build.add_argument("--key-pass-env", help="the variable that holds the key's password (default: the keystore's)")
    build.add_argument("--sdk", help="the Android SDK (default ANDROID_HOME or the usual folder)")

    run = commands.add_parser("run", help="install, start and check an APK on a device or an emulator")
    run.add_argument("--apk", required=True, type=Path)
    run.add_argument("--device", help="the adb serial (default the first device)")
    run.add_argument("--seconds", type=float, default=30)
    run.add_argument("--screenshot", type=Path)
    run.add_argument("--lifecycle", action="store_true", help="then Home, the app again and Back, each checked in the engine's log")
    run.add_argument("--lose-gl-context", action="store_true",
                     help="the GLES 3.0 backend loses its context after a few frames, as Android may (a debuggable APK); checks it is made again")
    run.add_argument("--sdk")

    pull = commands.add_parser("pull", help="copy a file of the app's storage (a debuggable APK)")
    pull.add_argument("--package", required=True)
    pull.add_argument("--file", required=True, help="a name in the app's storage: engine.log, profiler-trace.json")
    pull.add_argument("--out", required=True, type=Path)
    pull.add_argument("--device")
    pull.add_argument("--sdk")

    args = parser.parse_args(argv)
    try:
        tools = find_tools(args.sdk)
        if args.command == "build":
            app = read_build(args.manifest)
            if args.keystore and not args.key_alias:
                parser.error("--keystore needs --key-alias")
            signing = (named_signing(args.keystore, args.key_alias, args.store_pass_env, args.key_pass_env) if args.keystore
                       else debug_signing(tools))
            names = default_names(app.target, app.editor)
            out = args.out or args.manifest.parents[1] / "apk" / names.file
            options = ApkOptions(out=out.resolve(), package=args.package or names.package, label=args.label or names.label,
                                 version_code=args.version_code, version_name=args.version_name, orientation=args.orientation or names.orientation,
                                 strip=not args.keep_symbols, debuggable=args.debuggable or app.build_type == "Debug")
            build_apk(app, options, tools, signing)
            return EXIT_OK
        if args.command == "pull":
            return pull_file(tools, args.package, args.file, args.out, args.device)
        return run_on_device(tools, args.apk, args.device, args.seconds, args.screenshot, lifecycle=args.lifecycle, lose_gl_context=args.lose_gl_context)
    except MissingTool as error:
        print(f"skip: {error}", file=sys.stderr)
        return EXIT_SKIP
    except ApkError as error:
        print(f"error: {error}", file=sys.stderr)
        return EXIT_FAIL


if __name__ == "__main__":
    sys.exit(main())
