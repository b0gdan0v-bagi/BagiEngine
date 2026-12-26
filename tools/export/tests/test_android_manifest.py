"""android_manifest.py: the binary manifest of the ready Android player rewritten for a project.

`android_manifest.bin` is what aapt2 links from the engine's template with the placeholder values of the player (and version 1.0.0),
which the editor's export, in C++, is held to as well: `android_manifest_cases.json` names what both make of it. It is made anew, with
the SDK, by

    .venv/bin/python tools/export/tests/test_android_manifest.py

and the hashes of the cases then change with it.
"""

import hashlib
import json
import re
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import android_manifest  # noqa: E402  (it puts tools/mobile on the path)
import android_apk  # noqa: E402
import android_player  # noqa: E402
import app_permissions  # noqa: E402
from package_desktop import PackageError  # noqa: E402

FIXTURE = Path(__file__).with_name("android_manifest.bin")
CASES = json.loads(Path(__file__).with_name("android_manifest_cases.json").read_text(encoding="utf-8"))
FIXTURE_VERSION = "1.0.0"
LIBRARY = "BagiPlayer"
# A literal that a resource string would take for a reference, with a character beyond the first 64 K
LABEL = "@игра 😀"
DECLARATIONS = app_permissions.Declarations(
    permissions=(app_permissions.Permission("android.permission.BLUETOOTH_SCAN", 30, True),
                 app_permissions.Permission("android.permission.CAMERA")),
    features=(app_permissions.Feature("android.hardware.camera"), app_permissions.Feature("android.hardware.nfc", False)))
SETTINGS = {"package": "org.me.game", "version_code": 2_099_999_999, "version_name": "7.1 бета", "orientation": "portrait",
            "label": LABEL}


def rewritten(**changes) -> android_manifest.Element:
    return android_manifest.read(android_manifest.rewrite(FIXTURE.read_bytes(), **{**SETTINGS, **changes})).root


def value(element: android_manifest.Element, name: str, namespace: str | None = android_manifest.ANDROID_NAMESPACE):
    found = element.attribute(name, namespace)
    return None if found is None else found.value


def elements(element: android_manifest.Element):
    yield element
    for child in element.children:
        yield from elements(child)


@pytest.mark.parametrize("case", CASES, ids=lambda case: case["name"])
def test_the_rewrite_of_a_shared_case(case):
    data = FIXTURE.read_bytes()
    if case.get("utf8"):
        manifest = android_manifest.read(data)
        manifest.utf8 = True
        data = android_manifest.write(manifest)
    settings = case["settings"]
    declarations = app_permissions.Declarations(
        permissions=tuple(app_permissions.Permission(entry["name"], entry.get("maxSdkVersion"), entry.get("neverForLocation", False))
                          for entry in settings.get("permissions", [])),
        features=tuple(app_permissions.Feature(entry["name"], entry["required"]) for entry in settings.get("features", [])))

    made = android_manifest.rewrite(data, package=settings["package"], version_code=settings["versionCode"],
                                    version_name=settings["versionName"], orientation=settings["orientation"], label=settings["label"],
                                    declarations=declarations)

    assert hashlib.sha256(made).hexdigest() == case["sha256"]


def test_the_projects_values_are_written_over_the_players():
    root = rewritten(declarations=DECLARATIONS)

    application = root.named("application")[0]
    activity = application.named("activity")[0]
    assert value(root, "package", None) == "org.me.game"
    assert (value(root, "versionCode"), value(root, "versionName")) == (2_099_999_999, "7.1 бета")
    assert value(activity, "screenOrientation") == 7
    # The text itself, no longer the reference to the player's string resource
    for element in (application, activity):
        label = element.attribute("label")
        assert (label.type, label.value, label.raw) == (android_manifest.TYPE_STRING, LABEL, LABEL)
    assert [child.name for child in root.children] == ["uses-sdk", "uses-feature", "uses-feature", "uses-feature", "uses-permission",
                                                       "uses-feature", "uses-feature", "uses-permission", "uses-permission",
                                                       "application"]
    added = [{found.name: found.value for found in child.attributes} for child in root.children[5:9]]
    assert added == [{"name": "android.hardware.camera", "required": android_manifest.TRUE},
                     {"name": "android.hardware.nfc", "required": 0},
                     {"name": "android.permission.BLUETOOTH_SCAN", "maxSdkVersion": 30, "usesPermissionFlags": 0x10000},
                     {"name": "android.permission.CAMERA"}]


@pytest.mark.parametrize("orientation, number", [("landscape", 6), ("portrait", 7), ("all", 10)])
def test_the_orientation_is_the_systems_number(orientation, number):
    activity = rewritten(orientation=orientation).named("application")[0].named("activity")[0]

    assert value(activity, "screenOrientation") == number


@pytest.mark.parametrize("utf8", [False, True])
def test_the_file_keeps_what_the_system_looks_attributes_up_by(utf8):
    manifest = android_manifest.read(FIXTURE.read_bytes())
    manifest.utf8 = utf8
    long = "щ" * 200 + "😀"

    data = android_manifest.rewrite(android_manifest.write(manifest), **{**SETTINGS, "label": long}, declarations=DECLARATIONS)
    written = android_manifest.read(data)

    assert written.utf8 == utf8 and value(written.root.named("application")[0], "label") == long
    for element in elements(written.root):
        ids = [found.resource_id for found in element.attributes if found.resource_id is not None]
        # Ordered by id, the ones without an id behind them, and every android: name found its id
        assert [found.resource_id for found in element.attributes[:len(ids)]] == sorted(ids)
        assert all(found.resource_id for found in element.attributes if found.namespace == android_manifest.ANDROID_NAMESPACE)


def test_what_is_not_rewritten_stays():
    before = android_manifest.read(FIXTURE.read_bytes())

    again = android_manifest.read(android_manifest.write(before))

    assert again == before


def without(element_name: str, attribute: str) -> bytes:
    manifest = android_manifest.read(FIXTURE.read_bytes())
    element = next(found for found in elements(manifest.root) if found.name == element_name)
    element.attributes.remove(element.attribute(attribute))
    return android_manifest.write(manifest)


@pytest.mark.parametrize("data, reason", [
    (lambda: b"<manifest/>", "cannot be read"),
    (lambda: FIXTURE.read_bytes()[:-7], "cannot be read"),
    (lambda: FIXTURE.read_bytes()[:200], "cannot be read"),
    (lambda: without("manifest", "versionCode"), "no versionCode in <manifest>"),
    (lambda: without("activity", "screenOrientation"), "no screenOrientation in <activity>"),
    (lambda: without("application", "label"), "no label in <application>"),
])
def test_a_manifest_that_cannot_be_rewritten_is_refused(data, reason):
    with pytest.raises(PackageError, match=reason):
        android_manifest.rewrite(data(), **SETTINGS)


def test_a_wrong_package_name_is_refused():
    with pytest.raises(PackageError, match="package name"):
        rewritten(package="game")


# --- against aapt2 -----------------------------------------------------------------------------------------


def run(*command) -> str:
    result = subprocess.run([str(part) for part in command], capture_output=True, text=True, check=False)
    assert result.returncode == 0, result.stdout + result.stderr
    return result.stdout


def link(tools: android_apk.Tools, work: Path, *, package: str, orientation: str, label: str, version_code: int, version_name: str,
         declarations: app_permissions.Declarations = app_permissions.Declarations()) -> Path:
    """The APK aapt2 links from the engine's template with these values, as android_apk.link_parts does."""
    work.mkdir(parents=True)
    android_apk.write_resources(work / "res", label)
    manifest = work / "AndroidManifest.xml"
    manifest.write_text(android_apk.manifest_text(package=package, library=LIBRARY, orientation=orientation, declarations=declarations),
                        encoding="utf-8")
    run(tools.tool("aapt2"), "compile", "--dir", work / "res", "-o", work / "res.zip")
    run(tools.tool("aapt2"), "link", "-o", work / "linked.apk", "-I", tools.android_jar, "--manifest", manifest, "--min-sdk-version",
        "26", "--target-sdk-version", android_apk.TARGET_SDK, "--version-code", version_code, "--version-name", version_name,
        work / "res.zip")
    return work / "linked.apk"


def link_placeholder(tools: android_apk.Tools, work: Path) -> Path:
    return link(tools, work, package=android_player.PLACEHOLDER_PACKAGE, orientation=android_player.PLACEHOLDER_ORIENTATION,
                label=android_player.PLACEHOLDER_LABEL, version_code=1, version_name=FIXTURE_VERSION)


def dumped(tools: android_apk.Tools, apk: Path) -> list[str]:
    """What aapt2 reads in the manifest of `apk`, without the line numbers of the source and without the labels."""
    text = run(tools.tool("aapt2"), "dump", "xmltree", "--file", "AndroidManifest.xml", apk)
    return [re.sub(r" \(line=\d+\)", "", line) for line in text.splitlines() if "android:label(" not in line]


def test_aapt2_reads_the_rewrite_as_the_manifest_it_links_for_the_same_settings(tmp_path):
    try:
        tools = android_apk.find_tools(None)
    except android_apk.MissingTool as error:
        pytest.skip(str(error))
    player = link_placeholder(tools, tmp_path / "player")
    direct = link(tools, tmp_path / "direct", **SETTINGS, declarations=DECLARATIONS)
    ours = tmp_path / "rewritten.apk"
    with zipfile.ZipFile(player) as source, zipfile.ZipFile(ours, "w") as archive:
        archive.writestr("AndroidManifest.xml", android_manifest.rewrite(source.read("AndroidManifest.xml"), **SETTINGS,
                                                                         declarations=DECLARATIONS))
        archive.writestr("resources.arsc", source.read("resources.arsc"), compress_type=zipfile.ZIP_STORED)

    assert dumped(tools, ours) == dumped(tools, direct)
    text = run(tools.tool("aapt2"), "dump", "xmltree", "--file", "AndroidManifest.xml", ours)
    assert text.count(f'android:label(0x01010001)="{LABEL}"') == 2


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        apk = link_placeholder(android_apk.find_tools(None), Path(temp) / "player")
        with zipfile.ZipFile(apk) as linked:
            FIXTURE.write_bytes(linked.read("AndroidManifest.xml"))
    print(f"{FIXTURE}: {struct.unpack_from('<I', FIXTURE.read_bytes(), 4)[0]} bytes")
