"""Reads `<app root>/macos/editor.json`: the name and the bundle id an app gives its editor's macOS app. Standard library only.

The keys and why both are required: tools/export/macos/CLAUDE.md, "The editor app's name".
"""

from __future__ import annotations

import re
from dataclasses import dataclass
from pathlib import Path

import app_permissions
from package_desktop import FORBIDDEN_CHARACTERS, MAX_NAME_LENGTH, PackageError

FILE_PATH = Path("macos") / "editor.json"
NAME_KEY = "name"
BUNDLE_ID_KEY = "bundleId"
# What Apple takes of an identifier, in two or more parts
_BUNDLE_ID = re.compile(r"[A-Za-z0-9-]+(\.[A-Za-z0-9-]+)+")
_REFUSED_ENDS = (" ", ".")


@dataclass(frozen=True)
class EditorIdentity:
    name: str  # the bundle's and the zip's file name, and what macOS shows
    bundle_id: str


def _name(value: object) -> str:
    # Taken as written, never cleaned up: a changed name would no longer replace the installed app
    if (not isinstance(value, str) or not value or len(value) > MAX_NAME_LENGTH or value.startswith(_REFUSED_ENDS)
            or value.endswith(_REFUSED_ENDS) or any(character in FORBIDDEN_CHARACTERS for character in value)
            or not app_permissions.xml_text(value)):
        raise PackageError(f"{NAME_KEY} must be a file name of at most {MAX_NAME_LENGTH} characters, without "
                           f"{FORBIDDEN_CHARACTERS} or control characters and with no space or dot at its ends, not {value!r}")
    return value


def _bundle_id(value: object) -> str:
    if not isinstance(value, str) or not _BUNDLE_ID.fullmatch(value):
        raise PackageError(f"{BUNDLE_ID_KEY} must be a dotted id of letters, digits and -, like com.example.editor, not {value!r}")
    return value


def read(app_root: Path) -> EditorIdentity | None:
    """What the app at `app_root` calls its editor, None without the file; PackageError names the file and what is wrong in it."""
    path = app_root / FILE_PATH
    absent = object()
    data = app_permissions.read_json(path, absent)
    if data is absent:
        return None
    keys = (NAME_KEY, BUNDLE_ID_KEY)
    try:
        entry = app_permissions.json_object(data, "the file", keys)
        missing = [key for key in keys if key not in entry]
        if missing:
            raise PackageError(f"the key {missing[0]!r} is missing: both {NAME_KEY} and {BUNDLE_ID_KEY} are required")
        return EditorIdentity(_name(entry[NAME_KEY]), _bundle_id(entry[BUNDLE_ID_KEY]))
    except PackageError as error:
        raise PackageError(f"{path}: {error}") from error
