"""Shared by the tests of tools/webedit: zips built by hand with `zipfile`, for the shapes `write_package` refuses to make."""

import hashlib
import json
import sys
import warnings
import zipfile
from pathlib import Path

# tools/webedit, where edits_package.py and apply_edits.py are (the tests run from a start folder of their own)
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

GAME = "BagiFake"
COMMIT = "0123abc"


def manifest_dict(contents: dict[str, bytes], **overrides) -> dict:
    """A valid manifest of `contents` ({path: bytes}); `overrides` replace keys (a value of None removes the key)."""
    manifest = {
        "format": 1,
        "game": GAME,
        "contentVersion": 1,
        "files": {path: {"size": len(data), "sha256": hashlib.sha256(data).hexdigest()} for path, data in contents.items()},
        "deleted": [],
    }
    for key, value in overrides.items():
        if value is None:
            manifest.pop(key, None)
        else:
            manifest[key] = value
    return manifest


def info(name: str, method: int = zipfile.ZIP_STORED, mode: int = 0o100644) -> zipfile.ZipInfo:
    entry = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
    entry.compress_type = method
    entry.create_system = 3
    entry.external_attr = mode << 16
    return entry


def write_raw_zip(path: Path, entries: list[tuple[str | zipfile.ZipInfo, bytes]]) -> Path:
    """A zip of exactly the (name or ZipInfo, bytes) entries, in that order, duplicates included."""
    with warnings.catch_warnings():
        warnings.simplefilter("ignore")
        with zipfile.ZipFile(path, "w") as archive:
            for name, data in entries:
                archive.writestr(name if isinstance(name, zipfile.ZipInfo) else info(name), data)
    return path


def write_valid_zip(path: Path, contents: dict[str, bytes], more_entries=(), manifest: dict | bytes | None = None, **overrides) -> Path:
    """manifest.json and `files/<path>` per path of `contents`; `more_entries` follow; `manifest` replaces the manifest as a dict or as raw bytes."""
    document = manifest if manifest is not None else manifest_dict(contents, **overrides)
    data = document if isinstance(document, bytes) else json.dumps(document).encode("utf-8")
    entries = [("manifest.json", data), *((f"files/{name}", content) for name, content in contents.items()), *more_entries]
    return write_raw_zip(path, entries)


# ---- git ----------------------------------------------------------------------------------------------------------------------

GAME_CMAKE = "be_add_game_executable({game}\n    GAME_ROOT ${{CMAKE_CURRENT_SOURCE_DIR}}\n    MODULES FakeModule\n)\n"


def git(folder: Path, *args: str) -> str:
    """`git -C folder args` with an identity on the command line, so no global configuration is read; the output stripped."""
    import subprocess
    command = ["git", "-C", str(folder), "-c", "user.name=Test", "-c", "user.email=test@example.com", "-c", "commit.gpgsign=false",
               "-c", "core.autocrlf=false", *args]
    done = subprocess.run(command, capture_output=True, text=True, encoding="utf-8")
    if done.returncode != 0:
        raise AssertionError(f"{' '.join(command)}: {done.stderr}")
    return done.stdout.strip()


def init_repository(folder: Path) -> Path:
    folder.mkdir(parents=True, exist_ok=True)
    git(folder, "init", "-q")
    return folder


def write_files(folder: Path, files: dict[str, bytes]) -> None:
    for name, data in files.items():
        target = folder / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)


def commit_all(folder: Path, message: str = "commit") -> str:
    git(folder, "add", "-A")
    git(folder, "commit", "-q", "--allow-empty", "-m", message)
    return git(folder, "rev-parse", "HEAD")
