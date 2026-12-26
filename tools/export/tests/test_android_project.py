"""Tests of tools/export/android_project.py. Run: .venv/bin/python -m pytest tools/export/tests"""

import json
import struct
import subprocess
from pathlib import Path

import pytest

from export_support import tree, write

import android_project  # first: it puts tools/mobile and tools/web on the path
import android_apk
import app_permissions
import data_project
import package as web_packager
import package_app
from package_desktop import PackageError

ENGINE_DIR = Path(__file__).resolve().parents[3]
# The editor's export reads a project by itself and must say what this module says
CASES = json.loads((Path(__file__).parent / "android_settings_cases.json").read_text(encoding="utf-8"))


def make_project(folder: Path, name: str = "Sky Fort", settings: str | None = None) -> Path:
    write(folder / "project.xml", f'<project name="{name}" startScene="Menu"/>')
    write(folder / "config" / "SceneConfig.xml", '<SceneManager><scenes><scene type="Scene" name="Menu"/></scenes></SceneManager>')
    if settings is not None:
        write(folder / "android" / "app.json", settings)
    return folder


def read(folder: Path) -> android_project.AndroidSettings:
    return android_project.read(data_project.read_project(folder), ENGINE_DIR)


def png_header(width: int, height: int) -> bytes:
    """The start of a PNG, which is all a reader of its size takes."""
    return web_packager.PNG_SIGNATURE + struct.pack(">I4sII", 13, b"IHDR", width, height)


@pytest.mark.parametrize("case", CASES, ids=lambda case: case["name"])
def test_what_a_project_says_of_its_apk(tmp_path, case):
    project = make_project(tmp_path / "project", name=case.get("project", "Sky Fort"))
    for path, text in case.get("files", {}).items():
        write(project / path, text)
    if "icon" in case:
        (project / "android").mkdir(exist_ok=True)
        (project / "android" / "icon.png").write_bytes(png_header(*case["icon"]))

    if "refused" in case:
        with pytest.raises(PackageError) as refused:
            read(project)
        assert case["refused"] in str(refused.value) and case["file"] in str(refused.value)
        return

    expected = case["expected"]
    assert read(project) == android_project.AndroidSettings(
        package=expected["package"], label=expected["label"], orientation=expected["orientation"],
        version_code=expected["versionCode"],
        version_name=expected.get("versionName", package_app.engine_version(ENGINE_DIR)),
        icon=project / "android" / "icon.png" if expected.get("icon") else None)
    declared = app_permissions.read(project)
    assert declared.permissions == tuple(
        app_permissions.Permission(entry["name"], entry.get("maxSdkVersion"), entry.get("neverForLocation", False))
        for entry in expected.get("permissions", []))
    assert declared.features == tuple(app_permissions.Feature(entry["name"], entry["required"]) for entry in expected.get("features", []))


@pytest.mark.parametrize("name", ["Корованы", "3D Chess", "Ё-2"])
def test_the_default_package_of_any_name_is_one_android_takes(tmp_path, name):
    settings = read(make_project(tmp_path / "project", name=name))

    assert android_apk.PACKAGE_PATTERN.fullmatch(settings.package)
    assert settings.label == name


def test_the_default_version_code_counts_the_commits_of_the_projects_repository(tmp_path):
    project = make_project(tmp_path / "project")
    git = ["git", "-C", str(project), "-c", "user.name=t", "-c", "user.email=t@example.invalid", "-c", "commit.gpgsign=false"]
    subprocess.run([*git, "init", "-q"], check=True)
    for message in ("one", "two", "three"):
        subprocess.run([*git, "commit", "-q", "--allow-empty", "--no-verify", "-m", message], check=True)

    assert read(project).version_code == 3


def test_reading_the_settings_writes_nothing_into_the_project(tmp_path):
    project = make_project(tmp_path / "project", settings='{"label": "Fort"}')
    before = tree(project)

    read(project)

    assert tree(project) == before
