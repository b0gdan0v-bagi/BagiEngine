"""The package of the edits made in a browser editor: a zip of `manifest.json` and `files/<path>`. Standard library only.

The contract (every key, every limit and why) is tools/webedit/CLAUDE.md. `read_package` checks everything the file says before it
returns, and the caller writes nothing until it has the whole `Package`: the zip is input nobody trusts. `write_package` is the
deterministic writer the tests build zips with and the reference the browser's writer follows.
"""

import hashlib
import json
import os
import re
import stat
import tempfile
import zipfile
import zlib
from collections.abc import Iterable, Mapping
from dataclasses import dataclass, field
from pathlib import Path

FORMAT_VERSION = 1
MANIFEST_NAME = "manifest.json"
FILES_FOLDER = "files/"
# The first name of a path: the mount points of the engine's content (FileSystem/CLAUDE.md)
ROOT_FOLDERS = ("config", "assets")
COMMIT_NAMES = ("engine", "game")

# The limits are module constants so that a test can lower them
MAX_MANIFEST_BYTES = 4 * 1024 * 1024
MAX_FILES = 5000
MAX_FILE_BYTES = 64 * 1024 * 1024
MAX_TOTAL_BYTES = 256 * 1024 * 1024
# Folder entries and the manifest on top of the files; a zip with more entries than this is not one of ours
MAX_ENTRY_SLACK = 5000
MAX_PAGE_CHARS = 1000
MAX_CONTENT_VERSION = 2**31 - 1

# Fixed so that the same edits give the same bytes
ZIP_TIME = (1980, 1, 1, 0, 0, 0)
ZIP_CREATOR_UNIX = 3
FILE_MODE = 0o100644
ACCEPTED_METHODS = (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED)
ENCRYPTED_FLAG = 0x1

GAME_PATTERN = re.compile(r"[A-Za-z0-9_]+")
COMMIT_SHA_PATTERN = re.compile(r"[0-9a-f]{7,64}")
SHA256_PATTERN = re.compile(r"[0-9a-f]{64}")
MANIFEST_KEYS = {"format", "game", "page", "commits", "contentVersion", "files", "deleted"}
REQUIRED_KEYS = MANIFEST_KEYS - {"page", "commits"}


class PackageError(Exception):
    """The package is not one this tool accepts; the message names the entry or the key."""


@dataclass(frozen=True)
class ManifestFile:
    size: int
    sha256: str


@dataclass(frozen=True)
class Manifest:
    game: str
    content_version: int
    files: dict[str, ManifestFile]
    deleted: tuple[str, ...] = ()
    commits: dict[str, str] = field(default_factory=dict)
    page: str | None = None


@dataclass(frozen=True)
class Package:
    manifest: Manifest
    files: dict[str, bytes]


# ---- paths --------------------------------------------------------------------------------------------------------------------


def check_path(path: object) -> str:
    """`path` when it is a content path: the rule of IsConfinedVirtualPath (FileSystem/CLAUDE.md) with the Windows extras (a
    checkout may live there), a first name `config` or `assets` and at least one more name. PackageError otherwise."""
    if not isinstance(path, str):
        raise PackageError(f"path {path!r}: not a text")
    if not path:
        raise PackageError("path '': empty")
    if any(ord(character) < 0x20 or ord(character) == 0x7F for character in path):
        raise PackageError(f"path {path!r}: has a control character")
    if "\\" in path:
        raise PackageError(f"path {path!r}: has a backslash")
    if ":" in path:
        raise PackageError(f"path {path!r}: has a colon")
    names = path.split("/")
    for name in names:
        if not name:
            raise PackageError(f"path {path!r}: has an empty name")
        # A trailing dot or space is dropped by Windows, so `a.` would be the file `a`
        if name.strip(". ") == "" or name[-1] in ". ":
            raise PackageError(f"path {path!r}: the name {name!r} is dots or spaces or ends with one")
    if names[0] not in ROOT_FOLDERS:
        raise PackageError(f"path {path!r}: must start with one of {', '.join(ROOT_FOLDERS)}")
    if len(names) < 2:
        raise PackageError(f"path {path!r}: names a folder, not a file")
    return path


def check_distinct_paths(paths: Iterable[str]) -> None:
    """No two paths equal case-folded (a Windows checkout would merge them), none a folder of another."""
    seen: dict[str, str] = {}
    parents: dict[str, str] = {}
    for path in paths:
        key = path.casefold()
        if key in seen:
            raise PackageError(f"path {path!r}: the same as {seen[key]!r} when case is ignored")
        seen[key] = path
        names = key.split("/")
        for count in range(1, len(names)):
            parents.setdefault("/".join(names[:count]), path)
    for path in paths:
        key = path.casefold()
        if key in parents:
            raise PackageError(f"path {path!r}: a folder of {parents[key]!r}")


# ---- the manifest -------------------------------------------------------------------------------------------------------------


def _is_int(value: object) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def _object_without_duplicates(pairs: list[tuple[str, object]]) -> dict:
    result = {}
    for key, value in pairs:
        if key in result:
            raise PackageError(f"manifest.json: the key {key!r} is given twice")
        result[key] = value
    return result


def _refuse_constant(name: str) -> None:
    raise PackageError(f"manifest.json: {name} is not a JSON value")


def _check_text(value: object, key: str) -> str:
    if not isinstance(value, str):
        raise PackageError(f"manifest.json: {key} must be a text")
    return value


def parse_manifest(data: bytes) -> Manifest:
    """The manifest of the bytes of `manifest.json`, every key and type checked."""
    if len(data) > MAX_MANIFEST_BYTES:
        raise PackageError(f"manifest.json: larger than {MAX_MANIFEST_BYTES} bytes")
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError as error:
        raise PackageError(f"manifest.json: not UTF-8 ({error})") from None
    try:
        raw = json.loads(text, object_pairs_hook=_object_without_duplicates, parse_constant=_refuse_constant)
    except (ValueError, RecursionError) as error:
        raise PackageError(f"manifest.json: not valid JSON ({error})") from None
    if not isinstance(raw, dict):
        raise PackageError("manifest.json: must be an object")
    for key in raw:
        if key not in MANIFEST_KEYS:
            raise PackageError(f"manifest.json: unknown key {key!r}")
    for key in sorted(REQUIRED_KEYS):
        if key not in raw:
            raise PackageError(f"manifest.json: the key {key!r} is missing")

    if not _is_int(raw["format"]) or raw["format"] != FORMAT_VERSION:
        raise PackageError(f"manifest.json: format must be {FORMAT_VERSION}, it is {raw['format']!r}")
    game = _check_text(raw["game"], "game")
    if not GAME_PATTERN.fullmatch(game):
        raise PackageError(f"manifest.json: game {game!r} must be letters, digits and '_'")
    version = raw["contentVersion"]
    if not _is_int(version) or not 0 <= version <= MAX_CONTENT_VERSION:
        raise PackageError(f"manifest.json: contentVersion must be an integer from 0 to {MAX_CONTENT_VERSION}, it is {version!r}")

    page = None
    if "page" in raw:
        page = _check_text(raw["page"], "page")
        if len(page) > MAX_PAGE_CHARS or any(ord(c) < 0x20 or ord(c) == 0x7F for c in page):
            raise PackageError(f"manifest.json: page must be at most {MAX_PAGE_CHARS} characters, none a control character")

    commits: dict[str, str] = {}
    if "commits" in raw:
        if not isinstance(raw["commits"], dict):
            raise PackageError("manifest.json: commits must be an object")
        for name, sha in raw["commits"].items():
            if name not in COMMIT_NAMES:
                raise PackageError(f"manifest.json: commits.{name}: the names are {', '.join(COMMIT_NAMES)}")
            if not isinstance(sha, str) or not COMMIT_SHA_PATTERN.fullmatch(sha):
                raise PackageError(f"manifest.json: commits.{name} must be 7 to 64 lower case hex digits")
            commits[name] = sha

    if not isinstance(raw["files"], dict):
        raise PackageError("manifest.json: files must be an object")
    if len(raw["files"]) > MAX_FILES:
        raise PackageError(f"manifest.json: {len(raw['files'])} files, at most {MAX_FILES}")
    files: dict[str, ManifestFile] = {}
    total = 0
    for path, entry in raw["files"].items():
        check_path(path)
        if not isinstance(entry, dict) or set(entry) != {"size", "sha256"}:
            raise PackageError(f"manifest.json: files.{path} must be an object with size and sha256")
        size, sha256 = entry["size"], entry["sha256"]
        if not _is_int(size) or size < 0:
            raise PackageError(f"manifest.json: files.{path}.size must be a non-negative integer")
        if size > MAX_FILE_BYTES:
            raise PackageError(f"manifest.json: files.{path}.size {size} is over {MAX_FILE_BYTES} bytes")
        if not isinstance(sha256, str) or not SHA256_PATTERN.fullmatch(sha256):
            raise PackageError(f"manifest.json: files.{path}.sha256 must be 64 lower case hex digits")
        total += size
        if total > MAX_TOTAL_BYTES:
            raise PackageError(f"manifest.json: the files together are over {MAX_TOTAL_BYTES} bytes")
        files[path] = ManifestFile(size, sha256)

    if not isinstance(raw["deleted"], list):
        raise PackageError("manifest.json: deleted must be a list")
    if len(raw["deleted"]) + len(files) > MAX_FILES:
        raise PackageError(f"manifest.json: more than {MAX_FILES} paths in files and deleted")
    deleted = []
    for path in raw["deleted"]:
        check_path(path)
        if path in files:
            raise PackageError(f"manifest.json: {path!r} is in files and in deleted")
        deleted.append(path)
    check_distinct_paths([*files, *deleted])
    return Manifest(game, version, files, tuple(deleted), commits, page)


def manifest_bytes(manifest: Manifest) -> bytes:
    """The manifest as the writer stores it: sorted keys, two-space indent, UTF-8, one final newline."""
    raw: dict = {
        "format": FORMAT_VERSION,
        "game": manifest.game,
        "contentVersion": manifest.content_version,
        "files": {path: {"size": f.size, "sha256": f.sha256} for path, f in sorted(manifest.files.items())},
        "deleted": sorted(manifest.deleted),
    }
    if manifest.page is not None:
        raw["page"] = manifest.page
    if manifest.commits:
        raw["commits"] = dict(sorted(manifest.commits.items()))
    return (json.dumps(raw, indent=2, sort_keys=True, ensure_ascii=False) + "\n").encode("utf-8")


# ---- reading ------------------------------------------------------------------------------------------------------------------


def _read_entry(archive: zipfile.ZipFile, info: zipfile.ZipInfo, limit: int) -> bytes:
    """The bytes of an entry, read at most `limit` + 1: what the header declares is not trusted."""
    try:
        with archive.open(info) as stream:
            data = stream.read(limit + 1)
    except (zipfile.BadZipFile, zlib.error, EOFError, NotImplementedError, RuntimeError, OSError) as error:
        raise PackageError(f"entry {info.filename!r}: cannot be read ({error})") from None
    if len(data) > limit:
        raise PackageError(f"entry {info.filename!r}: more than the {limit} bytes it may have")
    return data


def _check_entry(info: zipfile.ZipInfo) -> None:
    if info.flag_bits & ENCRYPTED_FLAG:
        raise PackageError(f"entry {info.filename!r}: encrypted")
    if info.compress_type not in ACCEPTED_METHODS:
        raise PackageError(f"entry {info.filename!r}: compression method {info.compress_type} (only stored and deflate)")
    kind = stat.S_IFMT(info.external_attr >> 16)
    allowed = (0, stat.S_IFDIR) if info.is_dir() else (0, stat.S_IFREG)
    if kind not in allowed:
        what = "a link" if kind == stat.S_IFLNK else "not a regular file"
        raise PackageError(f"entry {info.filename!r}: {what}")


def _check_folder_entry(info: zipfile.ZipInfo) -> None:
    names = info.filename[len(FILES_FOLDER):].rstrip("/").split("/") if info.filename != FILES_FOLDER else []
    for name in names:
        if name in ("", ".", "..") or "\\" in name or "\0" in name:
            raise PackageError(f"entry {info.filename!r}: a bad folder name")


def read_package(zip_path: str | os.PathLike) -> Package:
    """The package in `zip_path`, with everything it says checked. PackageError at the first refusal; nothing is written."""
    try:
        archive = zipfile.ZipFile(zip_path)
    except (zipfile.BadZipFile, OSError, EOFError, NotImplementedError) as error:
        raise PackageError(f"{zip_path}: not a zip file ({error})") from None
    with archive:
        infos = archive.infolist()
        if len(infos) > MAX_FILES + MAX_ENTRY_SLACK:
            raise PackageError(f"{len(infos)} entries, more than a package may have")
        seen: set[str] = set()
        by_path: dict[str, zipfile.ZipInfo] = {}
        manifest_info = None
        for info in infos:
            name = info.filename
            if name in seen:
                raise PackageError(f"entry {name!r}: given twice")
            seen.add(name)
            _check_entry(info)
            if name == MANIFEST_NAME:
                manifest_info = info
            elif info.is_dir():
                if name != FILES_FOLDER and not name.startswith(FILES_FOLDER):
                    raise PackageError(f"entry {name!r}: not manifest.json and not under {FILES_FOLDER}")
                _check_folder_entry(info)
            elif name.startswith(FILES_FOLDER):
                by_path[check_path(name[len(FILES_FOLDER):])] = info
            else:
                raise PackageError(f"entry {name!r}: not manifest.json and not under {FILES_FOLDER}")
        if manifest_info is None:
            raise PackageError(f"{MANIFEST_NAME} is missing")
        if manifest_info.file_size > MAX_MANIFEST_BYTES:
            raise PackageError(f"manifest.json: larger than {MAX_MANIFEST_BYTES} bytes")
        manifest = parse_manifest(_read_entry(archive, manifest_info, MAX_MANIFEST_BYTES))

        for path in by_path:
            if path not in manifest.files:
                raise PackageError(f"entry '{FILES_FOLDER}{path}': not in the manifest")
        for path in manifest.files:
            if path not in by_path:
                raise PackageError(f"manifest.json: {path!r} has no entry '{FILES_FOLDER}{path}'")
        # The declared sizes are checked before any file is read; the read below does not trust them either
        total = 0
        for path, info in by_path.items():
            declared = manifest.files[path].size
            if info.file_size > MAX_FILE_BYTES or info.file_size != declared:
                raise PackageError(f"entry '{FILES_FOLDER}{path}': the zip says {info.file_size} bytes, the manifest {declared}")
            total += info.file_size
            if total > MAX_TOTAL_BYTES:
                raise PackageError(f"the entries together are over {MAX_TOTAL_BYTES} bytes")

        files: dict[str, bytes] = {}
        read_total = 0
        for path in sorted(by_path):
            wanted = manifest.files[path]
            data = _read_entry(archive, by_path[path], min(wanted.size, MAX_FILE_BYTES))
            read_total += len(data)
            if read_total > MAX_TOTAL_BYTES:
                raise PackageError(f"the entries together are over {MAX_TOTAL_BYTES} bytes")
            if len(data) != wanted.size:
                raise PackageError(f"entry '{FILES_FOLDER}{path}': {len(data)} bytes, the manifest says {wanted.size}")
            if hashlib.sha256(data).hexdigest() != wanted.sha256:
                raise PackageError(f"entry '{FILES_FOLDER}{path}': the sha256 differs from the manifest's")
            files[path] = data
    return Package(manifest, files)


# ---- writing ------------------------------------------------------------------------------------------------------------------


def _zip_info(name: str) -> zipfile.ZipInfo:
    info = zipfile.ZipInfo(name, ZIP_TIME)
    info.compress_type = zipfile.ZIP_STORED
    info.create_system = ZIP_CREATOR_UNIX
    info.external_attr = FILE_MODE << 16
    return info


def write_package(
    zip_path: str | os.PathLike,
    game: str,
    files: Mapping[str, bytes],
    deleted: Iterable[str] = (),
    commits: Mapping[str, str] | None = None,
    content_version: int = 0,
    page: str | None = None,
) -> Manifest:
    """Writes the package and returns its manifest. The same checks as `read_package` run first, so the writer never makes what the
    reader refuses; the bytes depend only on the arguments (sorted entries, stored, a fixed time), and the file appears whole."""
    manifest = Manifest(
        game,
        content_version,
        {path: ManifestFile(len(data), hashlib.sha256(data).hexdigest()) for path, data in files.items()},
        tuple(deleted),
        dict(commits or {}),
        page,
    )
    data = manifest_bytes(manifest)
    parse_manifest(data)
    target = Path(zip_path)
    descriptor, temporary = tempfile.mkstemp(dir=target.parent, prefix=target.name + ".", suffix=".tmp")
    try:
        with os.fdopen(descriptor, "wb") as stream, zipfile.ZipFile(stream, "w") as archive:
            archive.writestr(_zip_info(MANIFEST_NAME), data)
            for path in sorted(files):
                archive.writestr(_zip_info(FILES_FOLDER + path), files[path])
        os.replace(temporary, target)
    except BaseException:
        try:
            os.unlink(temporary)
        except OSError:
            pass
        raise
    return manifest
