"""permissions.json: the reader and its refusals, and the usage texts in the Info.plist of the macOS apps."""

import json
import plistlib
from pathlib import Path

import pytest

from export_support import tree, write
from test_package_app import APP, make, make_game

import app_permissions
from app_permissions import Declarations, Feature, Permission
from package_desktop import PackageError

TEXT = "Sensors < & > \"quoted\" Датчики рядом"
EDITOR_APP = "BagiEngine.app"
DOCUMENTS_KEY = "NSDocumentsFolderUsageDescription"
BLUETOOTH_KEY = "NSBluetoothAlwaysUsageDescription"


def declare(root: Path, content) -> Path:
    return write(root / app_permissions.FILE_NAME, content if isinstance(content, str) else json.dumps(content, ensure_ascii=False))


def permission(**keys) -> dict:
    return {"android": {"permissions": [{"name": "android.permission.CAMERA", **keys}]}}


def usage(value, key: str = BLUETOOTH_KEY) -> dict:
    return {"apple": {"usage": {key: value}}}


def test_a_full_file_is_read(tmp_path):
    declare(tmp_path, {
        "android": {
            "permissions": [{"name": "android.permission.BLUETOOTH", "maxSdkVersion": 30},
                            {"name": "android.permission.BLUETOOTH_SCAN", "neverForLocation": True}],
            "features": [{"name": "android.hardware.bluetooth_le", "required": False}, {"name": "android.hardware.camera"}],
        },
        "apple": {"usage": {BLUETOOTH_KEY: TEXT, "NFCReaderUsageDescription": "Reads tags."}},
    })

    assert app_permissions.read(tmp_path) == Declarations(
        permissions=(Permission("android.permission.BLUETOOTH", max_sdk=30),
                     Permission("android.permission.BLUETOOTH_SCAN", never_for_location=True)),
        features=(Feature("android.hardware.bluetooth_le", required=False), Feature("android.hardware.camera", required=True)),
        usage={BLUETOOTH_KEY: TEXT, "NFCReaderUsageDescription": "Reads tags."},
    )


@pytest.mark.parametrize("content", [None, "{}", "\ufeff{}", '{"android": {}, "apple": {}}'])
def test_nothing_is_declared_without_the_file_or_with_an_empty_one(tmp_path, content):
    if content is not None:
        declare(tmp_path, content)

    assert app_permissions.read(tmp_path) == Declarations()


@pytest.mark.parametrize("content, named", [
    ("{", "cannot read"),
    ('{"apple": NaN}', "apple must be an object"),
    pytest.param("[" * 100_000, "cannot read", id="too deep"),  # its own text is too long for the environment variable pytest sets
    ([], "the file must be an object"),
    ({"androd": {}}, "'androd'"),
    ({"android": []}, "android must be an object"),
    ({"android": {"permission": []}}, "'permission'"),
    ({"android": {"permissions": {}}}, "android.permissions must be a list"),
    ({"android": {"features": "camera"}}, "android.features must be a list"),
    ({"android": {"permissions": ["android.permission.CAMERA"]}}, r"permissions\[0\] must be an object"),
    ({"android": {"permissions": [{}]}}, r"permissions\[0\]\.name"),
    (permission(maxSdk=30), "'maxSdk'"),
    ({"android": {"features": [{"name": "a.b", "maxSdkVersion": 30}]}}, "'maxSdkVersion'"),
    ({"apple": []}, "apple must be an object"),
    ({"apple": {"usages": {}}}, "'usages'"),
    ({"apple": {"usage": []}}, "apple.usage must be an object"),
    ('{"apple": {}, "apple": {}}', "'apple' is twice"),
    ('{"android": {"permissions": [{"name": "a.b", "maxSdkVersion": 30, "maxSdkVersion": 31}]}}', "'maxSdkVersion' is twice"),
    ({"android": {"permissions": [{"name": "a.b"}, {"name": "a.b", "maxSdkVersion": 30}]}}, "a.b is twice in android.permissions"),
    ({"android": {"features": [{"name": "a.b"}, {"name": "a.b"}]}}, "a.b is twice in android.features"),
    ({"android": {"permissions": [{"name": "CAMERA"}]}}, "'CAMERA'"),
    ({"android": {"permissions": [{"name": "a.b\n"}]}}, "name must be"),
    ({"android": {"permissions": [{"name": "a..b"}]}}, "name must be"),
    ({"android": {"features": [{"name": 'a.b" x="'}]}}, "name must be"),
    ({"android": {"features": [{"name": 7}]}}, "name must be"),
    (permission(maxSdkVersion=0), "maxSdkVersion"),
    (permission(maxSdkVersion="30"), "maxSdkVersion"),
    (permission(maxSdkVersion=30.0), "maxSdkVersion"),
    (permission(maxSdkVersion=True), "maxSdkVersion"),
    (permission(maxSdkVersion=None), "maxSdkVersion"),
    (permission(neverForLocation="true"), "neverForLocation must be true or false"),
    ({"android": {"features": [{"name": "a.b", "required": 0}]}}, "required must be true or false"),
    (usage("Text.", "CFBundleIdentifier"), "'CFBundleIdentifier'"),
    (usage("Text.", "NSBluetoothUsage"), "'NSBluetoothUsage'"),
    (usage("Text.", "NS</key>UsageDescription"), "no usage key"),
    (usage(1), "must be a text"),
    (usage("  \u00a0 "), "must be a text"),
    (usage("two\nlines"), "cannot carry"),
    (usage("bell \u0007"), "cannot carry"),
    ('{"apple": {"usage": {"NSCameraUsageDescription": "half \\ud800"}}}', "cannot carry"),
    (usage("not a character \ufffe"), "cannot carry"),
    (usage("not a character \uffff"), "cannot carry"),
])
def test_a_wrong_file_is_refused_by_its_name_and_what_is_wrong(tmp_path, content, named):
    path = declare(tmp_path, content)

    with pytest.raises(PackageError, match=named) as error:
        app_permissions.read(tmp_path)

    assert str(path) in str(error.value)


def test_a_file_that_is_not_utf8_is_refused(tmp_path):
    (tmp_path / app_permissions.FILE_NAME).write_bytes(json.dumps(usage("Датчики"), ensure_ascii=False).encode("cp1251"))

    with pytest.raises(PackageError, match=app_permissions.FILE_NAME):
        app_permissions.read(tmp_path)


def plists(game, out: Path) -> tuple[bytes, bytes]:
    """The Info.plist of the app's own macOS app and of the editor's app of the app."""
    play = make(game, out / "play", play=True)
    editor = make(game, out / "editor")
    return (play / APP / "Contents" / "Info.plist").read_bytes(), (editor / EDITOR_APP / "Contents" / "Info.plist").read_bytes()


def test_both_macos_apps_carry_the_declared_texts(tmp_path):
    game = make_game(tmp_path)
    declare(game.app_root, {"apple": {"usage": {BLUETOOTH_KEY: TEXT, DOCUMENTS_KEY: "The app's own."}}})

    play, editor = (plistlib.loads(data) for data in plists(game, tmp_path / "out"))

    assert play[BLUETOOTH_KEY] == editor[BLUETOOTH_KEY] == TEXT
    # The editor's app has a text of the engine's under this key
    assert play[DOCUMENTS_KEY] == editor[DOCUMENTS_KEY] == "The app's own."


def test_an_empty_file_changes_nothing_of_the_plists(tmp_path):
    game = make_game(tmp_path)
    without = plists(game, tmp_path / "without")
    declare(game.app_root, "{}")

    assert plists(game, tmp_path / "empty") == without


@pytest.mark.parametrize("play", [True, False])
def test_a_wrong_file_refuses_the_export_and_keeps_the_package(tmp_path, play):
    game = make_game(tmp_path)
    make(game, tmp_path / "out", play=play)
    declare(game.app_root, permission(maxSdk=30))
    before = tree(tmp_path)

    with pytest.raises(PackageError, match=app_permissions.FILE_NAME):
        make(game, tmp_path / "out", play=play)

    assert tree(tmp_path) == before
