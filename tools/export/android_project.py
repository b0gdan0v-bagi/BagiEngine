"""What the APK of a project folder (tools/player/CLAUDE.md) takes from the project's `android/` folder, all of it optional. Standard
library only. The project is read, never written.

`android/app.json`, a JSON object with these keys and no other:

    package      the Android package name; default the bundle id of the project's macOS app, dev.bagiengine.<name>. A phone takes an
                 APK of another package for another app
    label        the name under the icon; default the manifest's `name` as written
    orientation  "landscape" (the default), "portrait" or "all" (turns with the device)
    versionCode  a whole number from 1 to 2099999999, which a phone never takes lower than the installed one; default the number of
                 commits of the project folder's repository, 1 outside git
    versionName  the version a person sees; default the engine's

`android/icon.png`: the launcher icon, a square PNG; without it SDL's.

The permissions and features of the manifest come from the project's `permissions.json` (app_permissions.py).
"""

from __future__ import annotations

import dataclasses
import sys
from pathlib import Path

ENGINE_DIR = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE_DIR / "tools" / "mobile"))
sys.path.insert(0, str(ENGINE_DIR / "tools" / "web"))

import android_apk  # noqa: E402
import app_permissions  # noqa: E402
import data_project  # noqa: E402
import package as web_packager  # noqa: E402
import package_app  # noqa: E402
from package_desktop import PackageError  # noqa: E402

SETTINGS_FILE = Path("android") / "app.json"
ICON_FILE = Path("android") / "icon.png"
KEYS = ("package", "label", "orientation", "versionCode", "versionName")
DEFAULT_ORIENTATION = "landscape"
# Below the greatest version code of Google Play, so an app can still go to the store later
VERSION_CODE_LIMIT = 2_100_000_000


@dataclasses.dataclass(frozen=True)
class AndroidSettings:
    package: str
    label: str
    orientation: str
    version_code: int
    version_name: str
    icon: Path | None  # None: SDL's


def _text(data: dict, key: str, path: Path) -> str | None:
    if key not in data:
        return None
    value = data[key]
    if not isinstance(value, str) or not value.strip() or not app_permissions.xml_text(value):
        raise PackageError(f"{path}: {key} must be a text on one line, not {value!r}")
    return value


def _package(data: dict, path: Path) -> str | None:
    value = _text(data, "package", path)
    if value is not None and not android_apk.PACKAGE_PATTERN.fullmatch(value):
        raise PackageError(f"{path}: package {value!r} is no Android package name (two or more dot-separated names of letters, digits "
                           f"and _, each starting with a letter)")
    return value


def _orientation(data: dict, path: Path) -> str:
    value = data.get("orientation", DEFAULT_ORIENTATION)
    if not isinstance(value, str) or value not in android_apk.ORIENTATIONS:
        raise PackageError(f"{path}: orientation must be one of {', '.join(android_apk.ORIENTATIONS)}, not {value!r}")
    return value


def _version_code(data: dict, path: Path) -> int | None:
    if "versionCode" not in data:
        return None
    value = data["versionCode"]
    # bool is an int in Python
    if type(value) is not int or not 0 < value < VERSION_CODE_LIMIT:
        raise PackageError(f"{path}: versionCode must be a whole number from 1 to {VERSION_CODE_LIMIT - 1}, not {value!r}")
    return value


def _icon(folder: Path) -> Path | None:
    path = folder / ICON_FILE
    if not path.exists():
        return None
    try:
        size = web_packager.png_size(path.read_bytes())
    except OSError as error:
        raise PackageError(f"cannot read {path}: {error}") from error
    if size is None:
        raise PackageError(f"{path} is no PNG")
    if size[0] != size[1]:
        raise PackageError(f"{path} must be square, not {size[0]}x{size[1]}")
    return path


def read(project: data_project.Project, engine_dir: Path) -> AndroidSettings:
    """The settings of the APK of `project`; PackageError names the file and what is wrong in it."""
    path = project.folder / SETTINGS_FILE
    data = app_permissions.json_object(app_permissions.read_json(path, {}), str(path), KEYS)
    package = _package(data, path)
    label = _text(data, "label", path)
    orientation = _orientation(data, path)
    version_code = _version_code(data, path)
    version_name = _text(data, "versionName", path)
    return AndroidSettings(
        package=package or data_project.bundle_id(project.name),
        label=label or project.title,
        orientation=orientation,
        version_code=version_code or package_app.commit_count(project.folder),
        version_name=version_name or package_app.engine_version(engine_dir),
        icon=_icon(project.folder),
    )
