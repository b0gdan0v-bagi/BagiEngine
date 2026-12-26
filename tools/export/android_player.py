"""The ready Android player of a checkout: one file with everything an APK of a project folder needs but the project, so that the APK
can be made with no SDK, NDK or JDK. `write` makes it on a machine that has the three; `read` and `unpack` take it back. The layout:
tools/export/android/CLAUDE.md. Standard library only."""

from __future__ import annotations

import dataclasses
import json
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile
from collections.abc import Callable
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE_DIR / "tools" / "mobile"))

import android_apk  # noqa: E402
import android_notices  # noqa: E402
import package_app  # noqa: E402
from package_desktop import PARTIAL_SUFFIX, PackageError  # noqa: E402

# Another number for a change of the layout that a reader of the old one would get wrong
FORMAT = 1
INFO_ENTRY = "player.json"
APK_FOLDER = "apk"
ENGINE_FOLDER = "engine"
SHADER_FOLDER = "shaders"
FOLDERS = (APK_FOLDER, ENGINE_FOLDER, SHADER_FOLDER)
NAME = "BagiAndroidPlayer"
# The manifest is linked with these: whoever makes a project's APK writes the project's values over them
PLACEHOLDER_PACKAGE = "dev.bagiengine.placeholder"
PLACEHOLDER_LABEL = "Player"
PLACEHOLDER_ORIENTATION = "landscape"
CURE = "make it anew with `export.py android-player`"
TEMP_PREFIX = "bagi-export-player-"


@dataclasses.dataclass(frozen=True)
class Player:
    """A player file that `read` accepted."""
    path: Path
    target: str
    abi: str
    min_sdk: int


def default_path(engine_dir: Path) -> Path:
    return engine_dir / "dist" / f"{NAME}-{package_app.engine_version(engine_dir)}.zip"


def engine_commit(engine_dir: Path) -> str:
    """The commit of HEAD of the engine, empty outside git. Uncommitted changes are not seen."""
    try:
        result = subprocess.run(["git", "-C", str(engine_dir), "rev-parse", "HEAD"], capture_output=True, text=True, check=False)
    except FileNotFoundError:
        return ""
    return result.stdout.strip() if result.returncode == 0 else ""


def _info(path: Path) -> dict | None:
    """What a player file says of itself, of any format or version; None for what is no player file."""
    try:
        with zipfile.ZipFile(path) as archive:
            data = json.loads(archive.read(INFO_ENTRY))
    except (OSError, KeyError, ValueError, zipfile.BadZipFile):
        return None
    return data if isinstance(data, dict) and "format" in data else None


def check_out(out: Path) -> None:
    """Refuses to put a player where it would replace anything but a player."""
    if out.exists() and _info(out) is None:
        raise PackageError(f"{out} exists and is no Android player: choose another --out")


# --- writing -----------------------------------------------------------------------------------------------


def _content(build: android_apk.AppBuild) -> dict[str, Path]:
    """The engine's files of an APK by their names in the player: an engine root and the engine's cooked shaders. `build` has no
    project, so the bundle it names is the engine's alone."""
    engine = f"{android_apk.CONTENT_FOLDER}/{android_apk.ENGINE_FOLDER}/"
    platform = f"{android_apk.CONTENT_FOLDER}/{android_apk.PLATFORM_FOLDER}/"
    cooked = f"{engine}config/{android_apk.SHADER_FOLDER}/"
    files = {}
    for name, file in android_apk.bundle_sources(build).items():
        if name.startswith(cooked) and name.endswith(android_apk.SHADER_COOKED_SUFFIX):
            files[f"{SHADER_FOLDER}/{file.name}"] = file
        elif name.startswith(platform):
            # Back to where the packer reads the phone's settings in an engine root
            files[f"{ENGINE_FOLDER}/mobile/{name.removeprefix(platform)}"] = file
        else:
            files[f"{ENGINE_FOLDER}/{name.removeprefix(engine)}"] = file
    return files


def _write_zip(path: Path, info: dict, parts: android_apk.LinkedParts, abi: str, content: dict[str, Path],
               checkpoint: Callable[[], None]) -> None:
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, strict_timestamps=False) as archive:
        archive.writestr(INFO_ENTRY, json.dumps(info, indent=2) + "\n")
        with zipfile.ZipFile(parts.linked) as linked:
            for name in linked.namelist():
                checkpoint()
                archive.writestr(f"{APK_FOLDER}/{name}", linked.read(name))
        files = {f"{APK_FOLDER}/classes.dex": parts.dex,
                 **{f"{APK_FOLDER}/lib/{abi}/{library.name}": library for library in parts.libraries}, **content}
        for name in sorted(files):
            checkpoint()
            archive.write(files[name], name)


def write(out: Path, build: android_apk.AppBuild, cooked: Path, *, tools: android_apk.Tools, engine_dir: Path,
          runner: android_apk.Runner | None = None, checkpoint: Callable[[], None] = lambda: None,
          log: Callable[[str], None] = print) -> Path:
    """Makes the player file `out` and returns it.

    `build` is the description of the release Android build of the player, `cooked` the folder of the desktop cook of it. `runner` runs
    the tools. `checkpoint` raises to give up. Whatever fails or raises, a file that was at `out` stays as it was."""
    check_out(out)
    android_apk.check_built(build)
    version = package_app.engine_version(engine_dir)
    info = {"format": FORMAT, "version": version, "commit": engine_commit(engine_dir), "target": build.target, "abi": build.abi,
            "minSdk": build.min_sdk}
    partial = out.with_name(out.name + PARTIAL_SUFFIX)
    try:
        with tempfile.TemporaryDirectory(prefix=TEMP_PREFIX) as temp:
            work = Path(temp)
            app_root, assets, link = work / "app", work / "assets", work / "link"
            for folder in (app_root, assets, link):
                folder.mkdir()
            app = dataclasses.replace(build, app_root=app_root, shader_dir=cooked)
            # Before the tools: a hole in the cook is refused at once
            content = _content(app)
            shutil.copyfile(build.notices, assets / android_apk.NOTICES_NAME)
            manifest = android_apk.manifest_text(package=PLACEHOLDER_PACKAGE, library=build.target,
                                                 orientation=PLACEHOLDER_ORIENTATION)
            options = android_apk.ApkOptions(out=link / "player.apk", package=PLACEHOLDER_PACKAGE, label=PLACEHOLDER_LABEL,
                                             version_code=1, version_name=version, orientation=PLACEHOLDER_ORIENTATION, strip=True)
            parts = android_apk.link_parts(app, options, manifest, assets, link, tools, runner, log)
            problems = android_notices.verify(parts.linked)
            if problems:
                raise PackageError("; ".join(problems).replace(str(parts.linked), str(build.notices)))
            out.parent.mkdir(parents=True, exist_ok=True)
            _write_zip(partial, info, parts, build.abi, content, checkpoint)
            checkpoint()
            os.replace(partial, out)
    except OSError as error:
        raise PackageError(f"cannot write the Android player {out}: {error}") from error
    finally:
        if partial.is_file():
            partial.unlink()
    return out


# --- reading -----------------------------------------------------------------------------------------------


def _stays_inside(name: str) -> bool:
    """Whether a name of the zip stays in the folder it is unpacked into, on Windows too."""
    return not any(mark in name for mark in "\\:\0") and all(part not in ("", ".", "..") for part in name.split("/"))


def read(path: Path, engine_dir: Path) -> Player:
    """The player in `path`, made from the engine of `engine_dir`; PackageError says what is wrong with it and how to make another.
    Nothing is written."""
    if not path.is_file():
        raise PackageError(f"there is no Android player {path}: {CURE}")
    data = _info(path)
    if data is None:
        raise PackageError(f"{path} is no Android player: {CURE}")
    if data["format"] != FORMAT:
        raise PackageError(f"{path} has the format {data['format']!r}, this export reads {FORMAT}: {CURE}")
    for key, expected, what in (("version", package_app.engine_version(engine_dir), "engine version"),
                                ("commit", engine_commit(engine_dir), "engine commit")):
        if data.get(key) != expected:
            raise PackageError(f"{path} is of the {what} {data.get(key) or 'none'}, this engine of {expected or 'none'}: {CURE}")
    try:
        player = Player(path=path, target=str(data["target"]), abi=str(data["abi"]), min_sdk=int(data["minSdk"]))
        with zipfile.ZipFile(path) as archive:
            names = archive.namelist()
    except (OSError, KeyError, TypeError, ValueError, zipfile.BadZipFile) as error:
        raise PackageError(f"{path} is no Android player ({error}): {CURE}") from error
    for name in names:
        if not _stays_inside(name):
            raise PackageError(f"{path} holds a file named {name!r}, which would leave its folder: {CURE}")
    return player


def unpack(player: Player, folder: Path, checkpoint: Callable[[], None] = lambda: None) -> None:
    """Writes the player into `folder`: what it says of itself (INFO_ENTRY), and the APK's parts, the engine root and the engine's
    shaders, each in its own subfolder."""
    try:
        with zipfile.ZipFile(player.path) as archive:
            for name in archive.namelist():
                if name != INFO_ENTRY and name.split("/")[0] not in FOLDERS:
                    continue
                checkpoint()
                target = folder / name
                target.parent.mkdir(parents=True, exist_ok=True)
                with archive.open(name) as source, target.open("wb") as file:
                    shutil.copyfileobj(source, file)
    except (OSError, zipfile.BadZipFile) as error:
        raise PackageError(f"cannot unpack the Android player {player.path}: {error}") from error
