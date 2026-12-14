"""The agent's file tools over the game folder and the art session (tools/agentchat/CLAUDE.md, "The agent's tools").

`game_docs` reads the game's markdown docs and `view_variant` shows a picture the editor's current art run made. Each function takes `call(method,
params)`, the control call of the tool server, so it is tested without a server or an editor and imports no `mcp`. A model never gets a way to open a
file of its choice: `game_docs` takes a name that must match the allowlist below and a file that is a plain file reached without crossing a link,
and `view_variant` takes a seed and opens only the path the editor reported for it. Every refusal says why and has read nothing.
"""

import os
import re
import stat
import sys
import unicodedata
import zlib
from pathlib import Path
from typing import Any

from agentchat_artgen import Call, KIND_IMAGE, ToolRefused

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "shots"))

import png_ops  # noqa: E402  (also puts the PNG reader on sys.path)
from png_reader import CHANNELS, PngError, read_png  # noqa: E402

# The names `game_docs` serves, relative to the game folder: the documents of the game and, when the game carries the engine, of `engine/`.
DOC_PATH = re.compile(r"(engine/)?(README\.md|CLAUDE\.md|docs/.+\.md|.+/CLAUDE\.md)")
MAX_PATH_CHARS = 256
MAX_DOC_BYTES = 64 * 1024
MAX_LISTED = 300
# A walk that meets more folders than this stops and says so: a game folder holds assets, and the listing must not take seconds
MAX_WALKED_FOLDERS = 4000
# Folders that hold no doc of the game (hidden folders, `.git` among them, are skipped by their name): build output, vendored code
SKIPPED_FOLDERS = frozenset({"build", "external", "node_modules"})
# Names Windows opens as devices whatever their extension
RESERVED_NAMES = frozenset({"con", "prn", "aux", "nul", *(f"com{n}" for n in range(1, 10)), *(f"lpt{n}" for n in range(1, 10))})

MIN_VIEW_SIZE = 64
MAX_VIEW_SIZE = 1024
DEFAULT_VIEW_SIZE = 512
MAX_PICTURE_BYTES = 16 * 1024 * 1024
# The reader of the tools is plain Python: a picture past this takes seconds to decode while the tool server's one control connection is held
MAX_PICTURE_PIXELS = 1536 * 1536
PNG_SUFFIX = ".png"
PNG_HEADER_END = 24  # the signature (8), the IHDR chunk's length and name (8), its width and height (8)
FILE_ATTRIBUTE_REPARSE_POINT = 0x400  # a Windows junction or any other reparse point, which `lstat` does not call a link

NO_ROOT = "the editor reports no game folder: the Generate panel's art session gives it, so the editor needs that panel (it need not be open)"


def _integer(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def _artgen_state(call: Call) -> dict[str, Any]:
    answer = call("artgen_state", {})
    if not isinstance(answer, dict):
        raise ToolRefused("the editor's art session gave no state; is the Generate panel part of this editor?")
    return answer


def _is_link(info: os.stat_result) -> bool:
    return stat.S_ISLNK(info.st_mode) or bool(getattr(info, "st_file_attributes", 0) & FILE_ATTRIBUTE_REPARSE_POINT)


def _game_root(call: Call) -> str:
    """The real path of the game folder, the base every check measures from: a game reached through a link is the same game."""
    root = _artgen_state(call).get("gameRoot")
    if not isinstance(root, str) or not root or not os.path.isabs(root):
        raise ToolRefused(NO_ROOT)
    real = os.path.realpath(root)
    if not os.path.isdir(real):
        raise ToolRefused("the game folder the editor reports is not a folder on this machine")
    return real


def _segment_problem(segment: str) -> str | None:
    if not segment:
        return "an empty part (a leading, trailing or doubled '/')"
    if segment.startswith("."):
        return f"'{segment}' is hidden or a relative part ('.', '..')"
    if segment != segment.rstrip(" .") or segment.split(".")[0].lower() in RESERVED_NAMES:
        return f"'{segment}' is not a name this tool opens"
    return None


def path_problem(path: Any) -> str | None:
    """Why `path` is not a name `game_docs` serves, or None when it is. Looks at the text only: it touches no file."""
    if not isinstance(path, str):
        return "path must be text"
    if len(path) > MAX_PATH_CHARS:
        return f"path is {len(path)} characters, the most is {MAX_PATH_CHARS}"
    if "\\" in path or ":" in path:
        return "path is '/'-separated and relative: no '\\' and no drive letter"
    if any(unicodedata.category(char).startswith("C") for char in path):
        return "path holds a control or invisible character"
    for segment in path.split("/"):
        problem = _segment_problem(segment)
        if problem:
            return f"path has {problem}"
    if not DOC_PATH.fullmatch(path):
        return "path is not a game doc: only README.md, CLAUDE.md, docs/**/*.md and CLAUDE.md of a folder (also under engine/) are served"
    return None


def _listing(root: str) -> tuple[list[str], bool]:
    """The allowed names under `root`, sorted, and whether the list or the walk was cut. Links are never followed, only listed folders are entered."""
    found: list[str] = []
    pending = [""]
    walked = 0
    while pending:
        relative = pending.pop()
        walked += 1
        if walked > MAX_WALKED_FOLDERS:
            return sorted(found)[:MAX_LISTED], True
        try:
            entries = list(os.scandir(os.path.join(root, relative) if relative else root))
        except OSError:
            continue
        for entry in entries:
            name = f"{relative}/{entry.name}" if relative else entry.name
            try:
                if entry.is_dir(follow_symlinks=False):
                    if not entry.name.startswith(".") and entry.name not in SKIPPED_FOLDERS:
                        pending.append(name)
                elif entry.is_file(follow_symlinks=False) and path_problem(name) is None:
                    found.append(name)
            except OSError:
                continue
    found.sort()
    return found[:MAX_LISTED], len(found) > MAX_LISTED


def _open_plain_file(path: str) -> int:
    """Opens `path` for reading and answers the descriptor; refuses a link as the last part and anything that is not a plain file."""
    flags = os.O_RDONLY | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_NONBLOCK", 0) | getattr(os, "O_BINARY", 0)
    try:
        descriptor = os.open(path, flags)
    except OSError as error:
        raise ToolRefused(f"cannot read it: {error.strerror or error}") from error
    info = os.fstat(descriptor)
    if not stat.S_ISREG(info.st_mode) or _is_link(info):
        os.close(descriptor)
        raise ToolRefused("it is not a plain file")
    return descriptor


def _read_at_most(descriptor: int, limit: int) -> bytes:
    with os.fdopen(descriptor, "rb") as stream:
        return stream.read(limit + 1)


def _checked_doc_file(root: str, path: str) -> str:
    """The file of `path` under `root` after every part was looked at with `lstat`: a link anywhere (also in a folder) is a refusal, so the file is inside."""
    current = root
    parts = path.split("/")
    for index, part in enumerate(parts):
        current = os.path.join(current, part)
        try:
            info = os.lstat(current)
        except OSError:
            raise ToolRefused(f"'{path}' does not exist; game_docs with no path lists the docs") from None
        if _is_link(info):
            raise ToolRefused(f"'{path}' goes through a link; links are not followed")
        last = index == len(parts) - 1
        if last and not stat.S_ISREG(info.st_mode):
            raise ToolRefused(f"'{path}' is not a plain file")
        if not last and not stat.S_ISDIR(info.st_mode):
            raise ToolRefused(f"'{path}' does not exist; game_docs with no path lists the docs")
    if os.path.commonpath([root, os.path.realpath(current)]) != root:
        raise ToolRefused(f"'{path}' is outside the game folder")
    return current


def game_docs(call: Call, path: str = "") -> dict[str, Any]:
    """The markdown docs of the game, read only. With no `path` it lists the names; with one it answers that file, cut at `MAX_DOC_BYTES`."""
    if path == "":
        root = _game_root(call)
        names, cut = _listing(root)
        return {"files": names, "truncated": cut}
    problem = path_problem(path)
    if problem:
        raise ToolRefused(problem)
    root = _game_root(call)
    descriptor = _open_plain_file(_checked_doc_file(root, path))
    data = _read_at_most(descriptor, MAX_DOC_BYTES)
    cut = len(data) > MAX_DOC_BYTES
    return {"path": path, "truncated": cut, "text": data[:MAX_DOC_BYTES].decode("utf-8", errors="replace")}


def _checked_png(data: bytes) -> None:
    """Looks at the header and at what the pixel data inflates to before the reader allocates for it: a small file can claim, or inflate to, a huge picture."""
    if len(data) < PNG_HEADER_END or not data.startswith(png_ops.PNG_SIGNATURE) or data[12:16] != b"IHDR":
        raise ToolRefused("it is not a PNG file")
    width = int.from_bytes(data[16:20], "big")
    height = int.from_bytes(data[20:24], "big")
    if width < 1 or height < 1 or width * height > MAX_PICTURE_PIXELS:
        raise ToolRefused(f"the picture is {width}x{height}; the most this tool decodes is {MAX_PICTURE_PIXELS} pixels")
    # The widest row the reader accepts: 4 channels and the filter byte; a picture that inflates to more than that is damaged or hostile
    bound = (width * max(CHANNELS.values()) + 1) * height
    inflated = zlib.decompressobj()
    compressed = bytearray()
    position = len(png_ops.PNG_SIGNATURE)
    while position + 8 <= len(data):
        length = int.from_bytes(data[position : position + 4], "big")
        if data[position + 4 : position + 8] == b"IDAT":
            compressed += data[position + 8 : position + 8 + length]
        position += 12 + length
    try:
        size = len(inflated.decompress(bytes(compressed), bound + 1))
    except zlib.error:
        return  # the reader says it in its own words
    if size > bound:
        raise ToolRefused("the picture's pixel data inflates to more than its header says")


def view_variant(call: Call, seed: int, max_size: int = DEFAULT_VIEW_SIZE) -> tuple[bytes, dict[str, Any]]:
    """The PNG of a variant of the editor's current art run, shrunk to `max_size`, and a description of it. Opens only the path the editor reported."""
    if not _integer(seed):
        raise ToolRefused("seed must be the whole number of a variant of the run")
    if not _integer(max_size) or not MIN_VIEW_SIZE <= max_size <= MAX_VIEW_SIZE:
        raise ToolRefused(f"max_size must be a whole number from {MIN_VIEW_SIZE} to {MAX_VIEW_SIZE}")
    run = _artgen_state(call).get("run")
    variants = [variant for variant in (run.get("variants", []) if isinstance(run, dict) else []) if isinstance(variant, dict)]
    variant = next((variant for variant in variants if variant.get("seed") == seed), None)
    if variant is None:
        raise ToolRefused(f"the current run has no variant with seed {seed}; its seeds are: {', '.join(str(v.get('seed')) for v in variants) or 'none'}")
    if variant.get("kind", KIND_IMAGE) != KIND_IMAGE:
        raise ToolRefused("this variant is a sound; this tool shows pictures")
    reported = variant.get("path")
    if not isinstance(reported, str) or not reported.lower().endswith(PNG_SUFFIX):
        raise ToolRefused("the variant's file is not a .png")
    try:
        info = os.lstat(reported)
    except OSError:
        raise ToolRefused("the variant's file is not there any more") from None
    if _is_link(info) or not stat.S_ISREG(info.st_mode):
        raise ToolRefused("the variant's file is not a plain file")
    if info.st_size > MAX_PICTURE_BYTES:
        raise ToolRefused(f"the variant's file is {info.st_size} bytes, the most is {MAX_PICTURE_BYTES}")
    try:
        data = _read_at_most(_open_plain_file(reported), MAX_PICTURE_BYTES)
    except ToolRefused as refusal:
        raise ToolRefused(f"the variant's file: {refusal}") from None
    if len(data) > MAX_PICTURE_BYTES:
        raise ToolRefused(f"the variant's file is over {MAX_PICTURE_BYTES} bytes")
    _checked_png(data)
    try:
        picture = read_png(data)
    except PngError as error:
        raise ToolRefused(f"the variant's PNG cannot be shown: {error}") from None
    shown = png_ops.fit_within(picture, max_size)
    description = {"seed": seed, "width": picture.width, "height": picture.height, "shownWidth": shown.width, "shownHeight": shown.height}
    return png_ops.encode_png(shown), description
