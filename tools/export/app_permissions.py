"""Reads `<app root>/permissions.json`: the permissions, features and usage texts an app adds to its packages (NEW_APP.md,
"Permissions and usage texts"). Standard library only.

Both platforms' sections are checked whichever package is made, and anything unknown is refused: an ignored typo would drop a
condition of a permission without a word.
"""

from __future__ import annotations

import json
import re
import unicodedata
from dataclasses import dataclass, field
from pathlib import Path

from package_desktop import PackageError

FILE_NAME = "permissions.json"
# Dot-separated identifiers, two or more: the value goes into an attribute of the manifest as it is
_ANDROID_NAME = re.compile(r"[A-Za-z_][A-Za-z0-9_]*(\.[A-Za-z_][A-Za-z0-9_]*)+")
# The value goes into a <key> of Info.plist, and the pattern keeps it off the keys the packer writes
_USAGE_KEY = re.compile(r"(NS|NFC)[A-Za-z0-9]*UsageDescription")
# Control characters and lone surrogates; XML 1.0 takes neither these two code points
_REFUSED_CATEGORIES = ("Cc", "Cs")
_REFUSED_CHARACTERS = "\ufffe\uffff"


@dataclass(frozen=True)
class Permission:
    name: str
    max_sdk: int | None = None
    never_for_location: bool = False


@dataclass(frozen=True)
class Feature:
    name: str
    required: bool = True  # Android's own default


@dataclass(frozen=True)
class Declarations:
    permissions: tuple[Permission, ...] = ()
    features: tuple[Feature, ...] = ()
    usage: dict[str, str] = field(default_factory=dict)  # Info.plist key to text, in the file's order


def _unique_keys(pairs: list[tuple[str, object]]) -> dict[str, object]:
    found: dict[str, object] = {}
    for key, value in pairs:
        if key in found:
            raise ValueError(f"the key {key!r} is twice in one object")
        found[key] = value
    return found


def json_object(value: object, where: str, keys: tuple[str, ...] | None = None) -> dict:
    """`keys` are the only ones allowed; None allows any, which the caller checks."""
    if not isinstance(value, dict):
        raise PackageError(f"{where} must be an object, not {value!r}")
    unknown = [] if keys is None else [key for key in value if key not in keys]
    if unknown:
        raise PackageError(f"unknown key {unknown[0]!r} in {where}")
    return value


def xml_text(value: str) -> bool:
    """Whether a manifest or an Info.plist can carry `value`."""
    return not any(unicodedata.category(character) in _REFUSED_CATEGORIES or character in _REFUSED_CHARACTERS for character in value)


def _entries(value: object, where: str, keys: tuple[str, ...]) -> list[tuple[str, str, dict]]:
    """The objects of the list `value` as (place, name, object); a name is an Android name and is there once."""
    if not isinstance(value, list):
        raise PackageError(f"{where} must be a list, not {value!r}")
    entries = []
    names = set()
    for index, item in enumerate(value):
        place = f"{where}[{index}]"
        entry = json_object(item, place, keys)
        name = entry.get("name")
        if not isinstance(name, str) or not _ANDROID_NAME.fullmatch(name):
            raise PackageError(f"{place}.name must be a dot-separated name like android.permission.CAMERA, not {name!r}")
        if name in names:
            raise PackageError(f"{name} is twice in {where}")
        names.add(name)
        entries.append((place, name, entry))
    return entries


def _flag(entry: dict, key: str, default: bool, place: str) -> bool:
    value = entry.get(key, default)
    if not isinstance(value, bool):
        raise PackageError(f"{place}.{key} must be true or false, not {value!r}")
    return value


def _permission(place: str, name: str, entry: dict) -> Permission:
    max_sdk = entry.get("maxSdkVersion")
    # bool is an int in Python, and `null` is not "no limit": only a missing key is
    if "maxSdkVersion" in entry and (type(max_sdk) is not int or max_sdk < 1):
        raise PackageError(f"{place}.maxSdkVersion must be a whole number of 1 or more, not {max_sdk!r}")
    return Permission(name, max_sdk, _flag(entry, "neverForLocation", False, place))


def _usage_text(key: str, value: object) -> str:
    if not _USAGE_KEY.fullmatch(key):
        raise PackageError(f"apple.usage has {key!r}, which is no usage key (NS...UsageDescription or NFC...UsageDescription)")
    if not isinstance(value, str) or not value.strip():
        raise PackageError(f"apple.usage.{key} must be a text, not {value!r}")
    if not xml_text(value):
        raise PackageError(f"apple.usage.{key} holds a character Info.plist cannot carry: {value!r}")
    return value


def _declarations(data: object) -> Declarations:
    top = json_object(data, "the file", ("android", "apple"))
    android = json_object(top.get("android", {}), "android", ("permissions", "features"))
    apple = json_object(top.get("apple", {}), "apple", ("usage",))
    permissions = _entries(android.get("permissions", []), "android.permissions", ("name", "maxSdkVersion", "neverForLocation"))
    features = _entries(android.get("features", []), "android.features", ("name", "required"))
    usage = json_object(apple.get("usage", {}), "apple.usage")
    return Declarations(
        permissions=tuple(_permission(place, name, entry) for place, name, entry in permissions),
        features=tuple(Feature(name, _flag(entry, "required", True, place)) for place, name, entry in features),
        usage={key: _usage_text(key, value) for key, value in usage.items()},
    )


def read_json(path: Path, without_file: object) -> object:
    """The value of a settings file a person writes, `without_file` when there is none; PackageError for a file that cannot be read,
    is no JSON or has a key twice."""
    try:
        return json.loads(path.read_text(encoding="utf-8-sig"), object_pairs_hook=_unique_keys)
    except FileNotFoundError:
        return without_file
    except (OSError, ValueError, RecursionError) as error:
        raise PackageError(f"cannot read {path}: {error}") from error


def read(app_root: Path) -> Declarations:
    """What the app at `app_root` declares, nothing without the file; PackageError names the file and what is wrong in it."""
    path = app_root / FILE_NAME
    data = read_json(path, {})
    try:
        return _declarations(data)
    except PackageError as error:
        raise PackageError(f"{path}: {error}") from error
