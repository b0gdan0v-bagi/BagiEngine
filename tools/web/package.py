"""Turns the output of an Emscripten build into a folder a static server can serve. Standard library only (brotli optional).

    python tools/web/package.py build/web-release/bin dist
    python tools/web/package.py build/web-release/bin dist --app BagiStress
    python tools/web/package.py build/web-release-single-thread/bin dist-single --single-thread
    python tools/web/package.py build/web-release/bin dist --web-app web/app.json
    python tools/web/package.py build/web-release/bin dist --commit engine=0123abc --commit game=4567def

The build folder holds <app>.html, <app>.js, <app>.wasm and, when the app has content, <app>.data (cmake/BagiWeb.cmake). A threaded
build has no more files: emcc 4.0.23 starts its Web Workers from <app>.js itself (no <app>.worker.js). The
output folder gets the page as index.html, the other files under their own names (the page and the script load them by those names),
a gzip copy and, when the `brotli` module can be imported, a brotli copy of every .html, .js, .wasm and .data next to the original
(name.gz, name.br; serve.py picks them by Accept-Encoding) and manifest.json with `threads` (true for a threaded build, the default; false
with --single-thread: serve.py sends the cross-origin isolation headers only to a threaded page) and the size and the SHA-256 of every
file. `--commit NAME=SHA` (repeatable) adds `commits` ({name: sha}) to it, the commits the build was made from, so a reader can
tell an outdated page; without the option the key is absent. A build with the editor has the marker <app>.editor beside the page
(cmake/BagiWeb.cmake): its manifest says `"editor": true` (no key otherwise; serve.py and build_and_deploy.py then ask for access
control), and a folder whose manifest says the other kind of page is refused.
The build's <app>.notices.txt (cmake/BagiNotices.cmake), when there is
one, is published as third-party-notices.txt (the page links it; no .gz / .br copy) and a copy of an earlier run is deleted when the
build has none. A file of
an earlier run that this run does not make (another app's, a .data the app no longer has) is deleted from the output folder, so the
folder holds what the manifest lists and nothing else of the kinds named here; other files in it are left alone.

The files a page fetches by itself (<app>.streamed/ of the build folder, tools/web/streamed_split.py) are published in streamed/, which is
this tool's own: emptied on each run, absent when the build has none. Its XML and .glb files get the compressed copies too.

The web app manifest is written too: manifest.webmanifest (never manifest.json, which is the package manifest above), with `display:
fullscreen`, and the folder icons/ with the PNGs it lists plus icons/apple-touch-icon.png (the largest of them; iOS scales it, and the page
links it as the picture of its browser tab too). They come
from the app's file `--web-app web/app.json`, all keys optional: `name`, `short_name`, `orientation` (any | landscape | portrait),
`background_color`, `theme_color` (#rrggbb) and `icons` (a list of {"src": a PNG path relative to the file, "sizes", "purpose"}). Without
the file, or without icons in it, the defaults are the app's name, the color #101114 and two generated flat-color PNGs (192 and 512): a
page with no icons is not installable on Chrome. icons/ is deleted and written again on each run. These files are listed in manifest.json
(size and SHA-256) and have no .gz / .br copy.

`--no-compressed` makes no .gz / .br copy of any file, and manifest.json then has no `gzip` / `brotli` sizes.

A build that sends telemetry (a BAGI_TELEMETRY_URL_<app> in its CMakeCache.txt), packaged with `--commit`, has its symbol map
<app>.html.symbols kept on this machine for reading crash stacks (tools/telemetry/CLAUDE.md, "Symbols"), never in the package.
"""

import argparse
import gzip
import hashlib
import importlib
import json
import re
import shutil
import struct
import sys
import zlib
from pathlib import Path

from serve import EDITOR_MARKER_SUFFIX

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "telemetry"))

INDEX_NAME = "index.html"
MANIFEST_NAME = "manifest.json"
PAGE_SUFFIX = ".html"
COMMIT_NAME_PATTERN = re.compile(r"[a-z][a-z0-9-]*")
COMMIT_SHA_PATTERN = re.compile(r"[0-9a-f]{7,64}")
# The files of a build next to the page: the script and the module are always there, the package only when the game has content
REQUIRED_SUFFIXES = (".js", ".wasm")
OPTIONAL_SUFFIXES = (".data",)
# The licence notices of the engine and the game (cmake/BagiNotices.cmake writes <game>.notices.txt); the page links the published name
NOTICES_BUILD_SUFFIX = ".notices.txt"
NOTICES_NAME = "third-party-notices.txt"
# emcc writes it beside the page of a link with --emit-symbol-map
SYMBOL_MAP_SUFFIX = ".symbols"
# What is worth compressing: the text of the page and the script, and the two large binaries (the wasm and the content package)
COMPRESSED_SUFFIXES = (".html", ".js", ".wasm", ".data")
# The files a page fetches when it needs them (cmake/BagiWeb.cmake writes <game>.streamed/); of those only the text and the models are
# worth compressing, pictures and sounds are compressed already
STREAMED_BUILD_SUFFIX = ".streamed"
STREAMED_FOLDER = "streamed"
STREAMED_COMPRESSED_SUFFIXES = (".xml", ".glb")
GZIP_LEVEL = 9
BROTLI_QUALITY = 11
HASH_CHUNK = 1 << 20

# The web app manifest and its icons (the page links them; the name is never manifest.json, that is the package manifest)
WEB_MANIFEST_NAME = "manifest.webmanifest"
ICONS_FOLDER = "icons"
APPLE_TOUCH_ICON_NAME = "apple-touch-icon.png"
ORIENTATIONS = ("any", "landscape", "portrait")
DEFAULT_ORIENTATION = "any"
DEFAULT_COLOR = "#101114"
COLOR_PATTERN = re.compile(r"#[0-9a-fA-F]{6}")
# The sizes Chrome asks of an installable page
GENERATED_ICON_SIZES = (192, 512)
GENERATED_ICON_PURPOSE = "any maskable"
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
PNG_IHDR_END = 24
PNG_COMPRESSION_LEVEL = 9


class PackageError(Exception):
    """The build output is not what package() needs; the message says what is missing."""


def load_brotli():
    """The `brotli` module, or None when it is not installed (the .br copies are then left out)."""
    try:
        return importlib.import_module("brotli")
    except ImportError:
        return None


def find_page(build_dir: Path, app: str | None) -> Path:
    """The <app>.html of the build; without `app` the folder must hold exactly one page."""
    if app:
        page = build_dir / f"{app}{PAGE_SUFFIX}"
        if not page.is_file():
            raise PackageError(f"{page} not found: build the app for the web first")
        return page
    pages = sorted(build_dir.glob(f"*{PAGE_SUFFIX}"))
    if not pages:
        raise PackageError(f"no *{PAGE_SUFFIX} in {build_dir}: build the app for the web first")
    if len(pages) > 1:
        names = ", ".join(page.name for page in pages)
        raise PackageError(f"{build_dir} holds several pages ({names}): name the app with --app")
    return pages[0]


def sha256_of(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        while chunk := stream.read(HASH_CHUNK):
            digest.update(chunk)
    return digest.hexdigest()


def holds_editor_page(manifest_path: Path) -> bool:
    """Whether the package manifest at `manifest_path` says `editor`; one that cannot be read does not."""
    try:
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return False
    return isinstance(manifest, dict) and bool(manifest.get("editor"))


def write_manifest(out_dir: Path, manifest: dict) -> None:
    (out_dir / MANIFEST_NAME).write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")


def write_compressed_copies(path: Path, brotli_module) -> dict:
    """Writes name.gz (and name.br) next to `path`; returns {"gzip": size, "brotli": size} of the copies made.

    A copy left by an earlier package run is removed first, so a run without brotli never leaves a stale .br beside a new file."""
    data = path.read_bytes()
    gzip_path = path.with_name(path.name + ".gz")
    brotli_path = path.with_name(path.name + ".br")
    brotli_path.unlink(missing_ok=True)
    sizes = {}
    # mtime=0 keeps the bytes of the copy the same for the same input
    gzip_path.write_bytes(gzip.compress(data, compresslevel=GZIP_LEVEL, mtime=0))
    sizes["gzip"] = gzip_path.stat().st_size
    if brotli_module is not None:
        brotli_path.write_bytes(brotli_module.compress(data, quality=BROTLI_QUALITY))
        sizes["brotli"] = brotli_path.stat().st_size
    return sizes


def remove_compressed_copies(path: Path) -> None:
    """Deletes the copies an earlier run left beside `path`: serve.py would send one in place of the file."""
    for suffix in (".gz", ".br"):
        path.with_name(path.name + suffix).unlink(missing_ok=True)


def remove_stale_files(out_dir: Path, kept: set) -> None:
    """Deletes the files of `out_dir` that an earlier run could have made and this one does not: a page, script, module or package
    (and their .gz / .br copies) whose name is not in `kept`. Anything else in the folder is not ours and stays."""
    owned = {PAGE_SUFFIX, *REQUIRED_SUFFIXES, *OPTIONAL_SUFFIXES}
    if NOTICES_NAME not in kept:
        (out_dir / NOTICES_NAME).unlink(missing_ok=True)
    for path in out_dir.iterdir():
        original = path.name.removesuffix(".gz").removesuffix(".br")
        if path.is_file() and original not in kept and Path(original).suffix in owned:
            path.unlink()


def streamed_sources(build_dir: Path, stem: str) -> list[tuple[Path, str]]:
    """(source, name in the output folder) of every file of <stem>.streamed/ in the build folder; none when there is no such folder."""
    folder = build_dir / f"{stem}{STREAMED_BUILD_SUFFIX}"
    return [(source, f"{STREAMED_FOLDER}/{source.relative_to(folder).as_posix()}")
            for source in sorted(folder.rglob("*")) if source.is_file()]


def png_chunk(kind: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


def flat_color_png(size: int, color: str) -> bytes:
    """A square RGB PNG of one color (`#rrggbb`). Pure and deterministic: the same arguments give the same bytes."""
    red, green, blue = (int(color[index:index + 2], 16) for index in (1, 3, 5))
    row = b"\x00" + bytes((red, green, blue)) * size
    header = struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0)
    return (PNG_SIGNATURE + png_chunk(b"IHDR", header) + png_chunk(b"IDAT", zlib.compress(row * size, PNG_COMPRESSION_LEVEL))
            + png_chunk(b"IEND", b""))


def png_size(data: bytes) -> tuple[int, int] | None:
    """(width, height) from the IHDR of a PNG, None when `data` does not start like one."""
    if len(data) < PNG_IHDR_END or not data.startswith(PNG_SIGNATURE) or data[12:16] != b"IHDR":
        return None
    width, height = struct.unpack(">II", data[16:PNG_IHDR_END])
    return (width, height) if width > 0 and height > 0 else None


def read_text_member(app: dict, key: str, app_file: Path) -> str | None:
    value = app.get(key)
    if value is None:
        return None
    if not isinstance(value, str) or not value.strip():
        raise PackageError(f"{app_file}: `{key}` must be a non-empty string")
    return value


def read_color(app: dict, key: str, app_file: Path) -> str | None:
    value = app.get(key)
    if value is None:
        return None
    if not isinstance(value, str) or not COLOR_PATTERN.fullmatch(value):
        raise PackageError(f"{app_file}: `{key}` must be a color like #101114, not {value!r}")
    return value


def read_icon(entry, app_file: Path) -> dict:
    """One icon of app.json checked against the disk: {"source": Path, "name": basename, "sizes": "WxH", "purpose": str | None, "area": int}."""
    if not isinstance(entry, dict) or not isinstance(entry.get("src"), str) or not entry["src"]:
        raise PackageError(f"{app_file}: every icon needs a `src` string")
    folder = app_file.parent.resolve()
    source = (folder / entry["src"]).resolve()
    if source != folder and folder not in source.parents:
        raise PackageError(f"{app_file}: icon {entry['src']} is outside the folder of the file")
    if not source.is_file():
        raise PackageError(f"{app_file}: icon {entry['src']} not found")
    size = png_size(source.read_bytes())
    if size is None:
        raise PackageError(f"{app_file}: icon {entry['src']} is not a PNG")
    sizes = entry.get("sizes", f"{size[0]}x{size[1]}")
    purpose = entry.get("purpose")
    if not isinstance(sizes, str) or not sizes or (purpose is not None and not isinstance(purpose, str)):
        raise PackageError(f"{app_file}: icon {entry['src']}: `sizes` and `purpose` must be strings")
    return {"source": source, "name": source.name, "sizes": sizes, "purpose": purpose, "area": size[0] * size[1]}


def read_app_file(app_file: Path | None, default_name: str) -> dict:
    """The settings of the web app manifest: the keys of `app_file` (None: no file) over the defaults. Every error is a PackageError.

    The result has name, short_name, orientation, background_color, theme_color and icons (the list of read_icon(); empty when the file lists none)."""
    app = {}
    if app_file is not None:
        try:
            app = json.loads(app_file.read_text(encoding="utf-8"))
        except OSError as error:
            raise PackageError(f"cannot read {app_file}: {error}") from error
        except ValueError as error:
            raise PackageError(f"{app_file} is not valid JSON: {error}") from error
        if not isinstance(app, dict):
            raise PackageError(f"{app_file} must hold a JSON object")
    shown = app_file or Path("app.json")
    name = read_text_member(app, "name", shown) or default_name
    orientation = app.get("orientation", DEFAULT_ORIENTATION)
    if orientation not in ORIENTATIONS:
        raise PackageError(f"{shown}: `orientation` must be one of {', '.join(ORIENTATIONS)}, not {orientation!r}")
    icons = app.get("icons", [])
    if not isinstance(icons, list):
        raise PackageError(f"{shown}: `icons` must be a list")
    icons = [read_icon(entry, shown) for entry in icons]
    names = [icon["name"] for icon in icons]
    for icon_name in names:
        if names.count(icon_name) > 1 or icon_name == APPLE_TOUCH_ICON_NAME:
            raise PackageError(f"{shown}: the icon file name {icon_name} is used twice or is reserved: icons are copied by their file name")
    return {
        "name": name,
        "short_name": read_text_member(app, "short_name", shown) or name,
        "orientation": orientation,
        "background_color": read_color(app, "background_color", shown) or DEFAULT_COLOR,
        "theme_color": read_color(app, "theme_color", shown) or DEFAULT_COLOR,
        "icons": icons,
    }


def write_web_app(out_dir: Path, settings: dict) -> list[str]:
    """Writes manifest.webmanifest and icons/ (cleaned first) into `out_dir`; returns the names (relative, with /) of the files written."""
    icons_dir = out_dir / ICONS_FOLDER
    if icons_dir.exists():
        shutil.rmtree(icons_dir)
    icons_dir.mkdir()
    icons = settings["icons"]
    written = []
    listed = []
    if icons:
        for icon in icons:
            shutil.copyfile(icon["source"], icons_dir / icon["name"])
            written.append(f"{ICONS_FOLDER}/{icon['name']}")
            listed.append({"src": f"{ICONS_FOLDER}/{icon['name']}", "sizes": icon["sizes"], "type": "image/png",
                           **({"purpose": icon["purpose"]} if icon["purpose"] else {})})
        largest = max(icons, key=lambda icon: icon["area"])
        shutil.copyfile(largest["source"], icons_dir / APPLE_TOUCH_ICON_NAME)
    else:
        for size in GENERATED_ICON_SIZES:
            name = f"icon-{size}.png"
            (icons_dir / name).write_bytes(flat_color_png(size, settings["theme_color"]))
            written.append(f"{ICONS_FOLDER}/{name}")
            listed.append({"src": f"{ICONS_FOLDER}/{name}", "sizes": f"{size}x{size}", "type": "image/png", "purpose": GENERATED_ICON_PURPOSE})
        (icons_dir / APPLE_TOUCH_ICON_NAME).write_bytes(flat_color_png(max(GENERATED_ICON_SIZES), settings["theme_color"]))
    written.append(f"{ICONS_FOLDER}/{APPLE_TOUCH_ICON_NAME}")
    web_manifest = {
        "name": settings["name"],
        "short_name": settings["short_name"],
        "id": "./",
        "start_url": "./",
        "scope": "./",
        "display": "fullscreen",
        "display_override": ["fullscreen", "standalone"],
        "orientation": settings["orientation"],
        "background_color": settings["background_color"],
        "theme_color": settings["theme_color"],
        "icons": listed,
    }
    (out_dir / WEB_MANIFEST_NAME).write_text(json.dumps(web_manifest, indent=2) + "\n", encoding="utf-8")
    return [WEB_MANIFEST_NAME, *written]


def check_commits(commits: dict[str, str] | None) -> dict[str, str]:
    """The `commits` of the manifest, checked before anything is written: names like `engine`, hex digests of 7 to 64 characters."""
    checked = {}
    for name, sha in (commits or {}).items():
        if not COMMIT_NAME_PATTERN.fullmatch(name):
            raise PackageError(f"--commit {name}={sha}: the name must be lower case letters, digits and '-', starting with a letter")
        if not COMMIT_SHA_PATTERN.fullmatch(sha):
            raise PackageError(f"--commit {name}={sha}: the commit must be 7 to 64 lower case hex digits")
        checked[name] = sha
    return checked


def parse_commit_arguments(values: list[str]) -> dict[str, str]:
    """`NAME=SHA` strings of the command line as a dict; a name given twice is an error."""
    commits = {}
    for value in values:
        name, separator, sha = value.partition("=")
        if not separator:
            raise PackageError(f"--commit {value}: expected NAME=SHA")
        if name in commits:
            raise PackageError(f"--commit {name} is given twice")
        commits[name] = sha
    return commits


def sends_telemetry(build_dir: Path, app: str) -> bool:
    """Whether the CMake cache of `build_dir`, or of the folder above it (`build_dir` is its bin/), names a receiver for `app`."""
    entry = re.compile(rf"^BAGI_TELEMETRY_URL_{re.escape(app)}:[A-Z]+=\S", re.MULTILINE)
    for folder in (build_dir, build_dir.parent):
        cache = folder / "CMakeCache.txt"
        if cache.is_file():
            return entry.search(cache.read_text(encoding="utf-8", errors="replace")) is not None
    return False


def keep_symbols(page: Path, commits: dict[str, str]) -> None:
    """Keeps the symbol map of a page that sends telemetry, under the commits its crash records will name. A failure warns:
    the package is good without it."""
    symbols_map = page.with_name(f"{page.name}{SYMBOL_MAP_SUFFIX}")
    try:
        if not commits or not symbols_map.is_file() or not sends_telemetry(page.parent, page.stem):
            return
        import telemetry_symbols
        entry = telemetry_symbols.keep_web(symbols_map, page.stem, commits, telemetry_symbols.store_folder())
        if entry:
            print(f"package.py: symbols kept in {entry}")
    except (ImportError, OSError, RuntimeError, ValueError) as error:
        print(f"package.py: warning: the symbols were not kept, so crash reports of this page will not be readable: {error}",
              file=sys.stderr)


def package(build_dir: Path, out_dir: Path, app: str | None = None, brotli_module="auto", threads: bool = True,
            app_file: Path | None = None, commits: dict[str, str] | None = None, compressed: bool = True) -> dict:
    """Copies the build output into `out_dir` and returns the manifest (also written as manifest.json).

    `brotli_module` is the module used for the .br copies: "auto" imports `brotli` when it is installed, None leaves them out.
    `threads` says whether the build is threaded (the manifest's `threads`, which serve.py reads to decide on the isolation headers).
    `app_file` is the app's web/app.json for the web app manifest and the icons (None: the defaults, generated icons).
    `commits` ({name: sha}) is written as the manifest's `commits`; None or empty leaves the key out, so an old manifest is unchanged.
    Without `compressed` no file has a .gz / .br copy.
    A build with the editor marker gets `"editor": true`; PackageError when `out_dir` holds a package of the other kind."""
    commits = check_commits(commits)
    if not build_dir.is_dir():
        raise PackageError(f"{build_dir} is not a folder")
    if brotli_module == "auto":
        brotli_module = load_brotli()
    page = find_page(build_dir, app)
    stem = page.stem
    # Read before anything is written, so a bad app file leaves the output folder as it was
    settings = read_app_file(app_file, stem)

    # (source, name in the output folder)
    sources = [(page, INDEX_NAME)]
    for suffix in REQUIRED_SUFFIXES:
        source = build_dir / f"{stem}{suffix}"
        if not source.is_file():
            raise PackageError(f"{source} not found: the build output is incomplete")
        sources.append((source, source.name))
    for suffix in OPTIONAL_SUFFIXES:
        source = build_dir / f"{stem}{suffix}"
        if source.is_file():
            sources.append((source, source.name))
        elif source.name.encode() in (build_dir / f"{stem}.js").read_bytes():
            # emcc writes the name of the package into the script that loads it: a script that names a package which is not
            # there is a build that lost it, and the page would stop at the first request
            raise PackageError(f"{source} not found, but {stem}.js loads it: the build output is incomplete")

    notices = build_dir / f"{stem}{NOTICES_BUILD_SUFFIX}"
    if notices.is_file():
        sources.append((notices, NOTICES_NAME))

    # The output folder is cleaned of the files of earlier runs, so it must not be the build folder (it would delete the page) or hold it
    build_resolved, out_resolved = build_dir.resolve(), out_dir.resolve()
    if out_resolved == build_resolved or out_resolved in build_resolved.parents or build_resolved in out_resolved.parents:
        raise PackageError(f"{out_dir} and the build folder {build_dir} are the same folder or one is inside the other: write the package to a folder of its own")
    editor = (build_dir / f"{stem}{EDITOR_MARKER_SUFFIX}").is_file()
    previous = out_dir / MANIFEST_NAME
    if previous.is_file() and holds_editor_page(previous) != editor:
        kinds = {True: "an editor page", False: "a page without the editor"}
        raise PackageError(f"{out_dir} holds {kinds[not editor]} and this build is {kinds[editor]}: each kind has a folder of its own "
                           "(delete the folder to reuse it)")
    out_dir.mkdir(parents=True, exist_ok=True)
    if editor:
        # Before the first file of the page: a run that stops halfway must not leave a folder serve.py takes for an open page
        write_manifest(out_dir, {"game": stem, "editor": True})
    remove_stale_files(out_dir, {name for _, name in sources})
    if (out_dir / STREAMED_FOLDER).is_dir():
        shutil.rmtree(out_dir / STREAMED_FOLDER)
    files = {}
    streamed = streamed_sources(build_dir, stem)
    for source, name in sources + streamed:
        target = out_dir / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
        entry = {"size": target.stat().st_size, "sha256": sha256_of(target)}
        suffixes = STREAMED_COMPRESSED_SUFFIXES if name.startswith(f"{STREAMED_FOLDER}/") else COMPRESSED_SUFFIXES
        if not compressed:
            remove_compressed_copies(target)
        elif target.suffix in suffixes:
            entry.update(write_compressed_copies(target, brotli_module))
        files[name] = entry
    for name in write_web_app(out_dir, settings):
        target = out_dir / name
        files[name] = {"size": target.stat().st_size, "sha256": sha256_of(target)}

    manifest = {"game": stem, "threads": threads, "files": files}
    if commits:
        manifest["commits"] = commits
    if editor:
        manifest["editor"] = True
    write_manifest(out_dir, manifest)
    keep_symbols(page, commits)
    return manifest


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Package the output of a web build into a folder for serve.py.")
    parser.add_argument("build_dir", type=Path, help="folder with <app>.html, .js, .wasm and .data (build/web-release/bin)")
    parser.add_argument("out_dir", type=Path, help="folder to write (dist)")
    parser.add_argument("--app", help="name of the app (e.g. BagiStress); needed only when the build folder holds several pages")
    parser.add_argument("--single-thread", action="store_true",
                        help="the build is the single-thread page (web-*-single-thread): the manifest says threads: false and serve.py sends no COOP / COEP for it")
    parser.add_argument("--web-app", type=Path, metavar="FILE",
                        help="the app's web/app.json: name, short_name, orientation, colors and icons of the web app manifest (optional)")
    parser.add_argument("--no-compressed", action="store_true",
                        help="make no .gz / .br copies, for a page that travels inside something that is compressed itself")
    parser.add_argument("--commit", action="append", default=[], metavar="NAME=SHA",
                        help="a commit the build was made from (repeatable, e.g. engine=<sha>): written as `commits` into manifest.json")
    args = parser.parse_args(argv)
    try:
        manifest = package(args.build_dir, args.out_dir, args.app, threads=not args.single_thread, app_file=args.web_app,
                           commits=parse_commit_arguments(args.commit), compressed=not args.no_compressed)
    except PackageError as error:
        print(f"package.py: {error}", file=sys.stderr)
        return 1
    total = sum(entry["size"] for entry in manifest["files"].values())
    kind = "threaded" if manifest["threads"] else "single-thread"
    if manifest.get("editor"):
        kind += ", editor"
    print(f"package.py: {manifest['game']} ({kind}): {len(manifest['files'])} files, {total} bytes, written to {args.out_dir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
