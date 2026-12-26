"""The web page of a project folder of data (tools/player/CLAUDE.md): the player page that is built with no project, and the staged,
migrated project in a pack beside it, which web/project_pack.js reads before the program starts. Standard library only (brotli
optional). The project is read, never written.

The rules: tools/export/web/CLAUDE.md. The command line is export.py.
"""

from __future__ import annotations

import html
import json
import re
import shutil
import sys
import tempfile
import zipfile
from collections.abc import Callable
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE_DIR / "tools" / "web"))

import data_project  # noqa: E402
import package as web_packager  # noqa: E402
import package_app  # noqa: E402
import package_desktop  # noqa: E402
import streamed_split  # noqa: E402
from package_desktop import PackageError  # noqa: E402

# The pack as web/project_pack.js reads it
PACK_FORMAT = 1
PACK_INDEX_NAME = "project.json"
PACK_DATA_NAME = "project.data"
# BE_WEB_PROJECT_ROOT and BE_WEB_STREAMED_INDEX of cmake/BagiWeb.cmake
PACK_ROOT = "/bagi/project"
PACK_STREAMED_INDEX = "/bagi/streamed/index.xml"

# The engine's web overlay, and the app's settings of its web app manifest
WEB_FOLDER = "web"
APP_FILE = Path(WEB_FOLDER) / "app.json"
SHADER_FOLDER = Path("config") / "shaders"
APPLICATION_CONFIG = Path("config") / package_app.APPLICATION_CONFIG_NAME
# The page compiles no shader: it takes what a desktop build cooked
SHADER_SOURCE_SUFFIXES = (".slang", ".slangh")
SHADER_SUFFIX = ".shader"
COOKED_SHADER_SUFFIX = ".shaderbin"
# One folder of a cook per content layer, the lowest first (src/Modules/BECore/Cook/CLAUDE.md)
LAYER_FOLDER = re.compile(r"layer([0-9]+)")
TITLE_ELEMENT = re.compile(r"<title>.*?</title>", re.DOTALL)
ZIP_SUFFIX = "-web.zip"
TEMP_PREFIX = "bagi-export-web-"


def check_output(project: data_project.Project, out: Path, engine_dir: Path, build_dir: Path) -> None:
    """Refuses an output folder before anything is built; `out` is resolved."""
    # The web overlay is a content root of a page too
    roots = (engine_dir, engine_dir / WEB_FOLDER, engine_dir / data_project.PLAYER_ROOT, project.folder)
    package_desktop.check_output(out, roots, project.folder, build_dir)


def _left_out(relative: Path) -> bool:
    """Whether the file at `relative` of the staged copy stays out of project.data."""
    name = relative.name
    return (any(part.startswith(".") for part in relative.parts) or name in package_desktop.SKIPPED_NAMES
            or name.endswith(package_desktop.SKIPPED_SUFFIXES + SHADER_SOURCE_SUFFIXES)
            # Published beside the page, which fetches it when it needs it
            or relative.parts[1:2] == (streamed_split.STREAMED_FOLDER,))


def _cooked_shaders(staged: Path, cooked: Path, engine_dir: Path) -> list[Path]:
    """The .shaderbin files the pack takes out of `cooked`, the cook of the player opened on `staged`."""
    own = staged / SHADER_FOLDER
    layers = sorted((int(match[1]), folder) for folder in cooked.glob("layer*") if (match := LAYER_FOLDER.fullmatch(folder.name)))
    # The project's layer is the last: its descriptors are cooked there
    last = layers[-1][1] / SHADER_FOLDER if layers else cooked
    for descriptor in sorted(own.glob(f"*{SHADER_SUFFIX}")):
        if descriptor.name.startswith("."):
            continue  # no content
        binary = last / (descriptor.stem + COOKED_SHADER_SUFFIX)
        if not binary.is_file():
            raise PackageError(f"the project's shader {(SHADER_FOLDER / descriptor.name).as_posix()} has no cooked {binary.name}: "
                               "the report of the player's cook is above")
    replaced = [source for suffix in SHADER_SOURCE_SUFFIXES for source in own.glob(f"*{suffix}")
                if (engine_dir / SHADER_FOLDER / source.name).is_file()]
    # A source that replaces one of the engine's changes the engine's shaders too, which the page holds as they were: all of them go
    taken = layers if replaced else layers[-1:]
    binaries = {}
    for _, layer in taken:
        for binary in (layer / SHADER_FOLDER).glob(f"*{COOKED_SHADER_SUFFIX}"):
            binaries[binary.name] = binary
    return [binaries[name] for name in sorted(binaries)]


def _pack_files(staged: Path, cooked: Path, engine_dir: Path) -> list[tuple[str, Path | bytes]]:
    """(virtual path, the file or its bytes) of everything of the project that project.data holds."""
    found = [staged / package_app.PROJECT_MANIFEST]
    for folder in package_desktop.MOUNT_FOLDERS:
        found += sorted(file for file in (staged / folder).rglob("*") if file.is_file())
    files: dict[str, Path | bytes] = {}
    for file in found:
        relative = file.relative_to(staged)
        if not _left_out(relative):
            files[relative.as_posix()] = file
    config = files.get(APPLICATION_CONFIG.as_posix())
    if config:
        # The project's file wins over the page's web overlay, so it takes the overlay's renderers
        files[APPLICATION_CONFIG.as_posix()] = package_app.play_config_of(config, engine_dir / WEB_FOLDER / "config")
    for binary in _cooked_shaders(staged, cooked, engine_dir):
        files[(SHADER_FOLDER / binary.name).as_posix()] = binary
    return [(f"{PACK_ROOT}/{path}", source) for path, source in files.items()]


def _publish_streamed(project: data_project.Project, staged: Path, work: Path) -> tuple[Path, bytes | None]:
    """Splits the streamed/ folders of the project into `work`: the folder of the files to publish beside the page, and the index of
    them for the pack, None when there is no streamed file. A scene that names one is refused."""
    folders = [streamed_split.Folder(PACK_ROOT, name, staged / name, staged / name, True) for name in package_desktop.MOUNT_FOLDERS]
    excludes = [f"*{suffix}" for suffix in package_desktop.SKIPPED_SUFFIXES + SHADER_SOURCE_SUFFIXES]
    excludes += [f"*/{name}" for name in package_desktop.SKIPPED_NAMES]
    published = work / streamed_split.PUBLISHED_FOLDER
    try:
        count = streamed_split.split(folders, published, excludes)
    except streamed_split.SplitError as error:
        # The copy is gone when this is read: the message names the project's own files
        raise PackageError(str(error).replace(str(staged), str(project.folder))) from error
    index = published / streamed_split.INDEX_NAME
    text = index.read_bytes()
    index.unlink()  # The page reads it from the pack
    return published, text if count else None


def _write_pack(folder: Path, title: str, files: list[tuple[str, Path | bytes]], checkpoint: Callable[[], None]) -> None:
    listed = []
    with (folder / PACK_DATA_NAME).open("wb") as data:
        for path, source in files:
            checkpoint()
            start = data.tell()
            if isinstance(source, bytes):
                data.write(source)
            else:
                with source.open("rb") as stream:
                    shutil.copyfileobj(stream, data)
            listed.append({"path": path, "size": data.tell() - start})
    index = {"format": PACK_FORMAT, "name": title, "files": listed}
    (folder / PACK_INDEX_NAME).write_text(json.dumps(index) + "\n", encoding="utf-8")


def _set_title(index: Path, title: str) -> None:
    text, count = TITLE_ELEMENT.subn(lambda _match: f"<title>{html.escape(title, quote=False)}</title>",
                                     index.read_text(encoding="utf-8"), count=1)
    if not count:
        raise PackageError(f"{index.name} of the player page has no <title>")
    index.write_text(text, encoding="utf-8")


def _file_entry(path: Path) -> dict:
    return {"size": path.stat().st_size, "sha256": web_packager.sha256_of(path)}


def _fill(folder: Path, project: data_project.Project, settings: dict, pack: list[tuple[str, Path | bytes]], published: Path | None,
          checkpoint: Callable[[], None], brotli_module) -> None:
    """Turns `folder`, a copy of the player page, into the project's page, its manifest.json included."""
    manifest_path = folder / web_packager.MANIFEST_NAME
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    files = {name: entry for name, entry in manifest["files"].items() if not name.startswith(f"{web_packager.ICONS_FOLDER}/")}
    changed = web_packager.write_web_app(folder, settings)
    _write_pack(folder, project.title, pack, checkpoint)
    changed += [PACK_INDEX_NAME, PACK_DATA_NAME]
    if published:
        if (folder / streamed_split.PUBLISHED_FOLDER).exists():
            raise PackageError("the player page has streamed files of its own, and the project's cannot be published beside them")
        shutil.copytree(published, folder / streamed_split.PUBLISHED_FOLDER, copy_function=shutil.copyfile)
        changed += sorted(file.relative_to(folder).as_posix() for file in (folder / streamed_split.PUBLISHED_FOLDER).rglob("*")
                          if file.is_file())
    for name in changed:
        files[name] = _file_entry(folder / name)

    index = folder / web_packager.INDEX_NAME
    _set_title(index, settings["name"])
    # Its compressed copies are served in its place, so they are made again
    files[web_packager.INDEX_NAME] = {**_file_entry(index), **web_packager.write_compressed_copies(index, brotli_module)}
    manifest["files"] = files
    web_packager.write_manifest(folder, manifest)


def _zip(folder: Path, name: str, checkpoint: Callable[[], None]) -> None:
    """The page as one file to hand over, `index.html` at its root."""
    target = folder / name
    left_out = (target, folder / package_desktop.MARKER_NAME)
    files = sorted(file for file in folder.rglob("*") if file.is_file() and file not in left_out)
    with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED) as archive:
        for file in files:
            checkpoint()
            archive.write(file, file.relative_to(folder).as_posix())


def package(project: data_project.Project, page: Path, staged: Path, cooked: Path, out_dir: Path, *, build_dir: Path,
            engine_dir: Path = ENGINE_DIR, checkpoint: Callable[[], None] = lambda: None, brotli_module="auto") -> Path:
    """Makes in `out_dir` the page of `project` and returns that folder, resolved.

    `page` is what package.py made of the player page with no project, `staged` the copy of the project (data_project.stage) the
    player has migrated, `cooked` the folder of the cook it made of that copy, `build_dir` the build folder of the page.
    `checkpoint` is called between the copies and raises to give the export up. Whatever fails or raises, a package that was in
    `out_dir` stays as it was."""
    out = out_dir.resolve()
    check_output(project, out, engine_dir, build_dir)
    if not (page / web_packager.MANIFEST_NAME).is_file():
        raise PackageError(f"{page} is no packaged page: it has no {web_packager.MANIFEST_NAME}")
    if brotli_module == "auto":
        brotli_module = web_packager.load_brotli()
    try:
        app_file = project.folder / APP_FILE
        settings = web_packager.read_app_file(app_file if app_file.is_file() else None, project.title)
        with tempfile.TemporaryDirectory(prefix=TEMP_PREFIX) as temp:
            published, streamed_index = _publish_streamed(project, staged, Path(temp))
            pack = _pack_files(staged, cooked, engine_dir)
            if streamed_index:
                pack.append((PACK_STREAMED_INDEX, streamed_index))
            with package_desktop.partial_package(out) as partial:
                partial.mkdir(parents=True)
                # First: it makes what a killed export leaves behind replaceable
                (partial / package_desktop.MARKER_NAME).write_text(web_packager.INDEX_NAME + "\n", encoding="utf-8")
                shutil.copytree(page, partial, dirs_exist_ok=True, copy_function=shutil.copyfile)
                _fill(partial, project, settings, pack, published if streamed_index else None, checkpoint, brotli_module)
                _zip(partial, project.name + ZIP_SUFFIX, checkpoint)
                checkpoint()
    except web_packager.PackageError as error:
        raise PackageError(str(error)) from error
    except (OSError, ValueError, KeyError) as error:
        raise PackageError(f"cannot make the web page of {project.folder}: {error}") from error
    return out
