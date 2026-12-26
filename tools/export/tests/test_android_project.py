"""Tests of tools/export/android_project.py. Run: .venv/bin/python -m pytest tools/export/tests"""

import json
import struct
import subprocess
from pathlib import Path

import pytest

from export_support import tree, write

import android_project  # first: it puts tools/mobile and tools/web on the path
import android_apk
import data_project
import package as web_packager
import package_app
from package_desktop import PackageError

ENGINE_DIR = Path(__file__).resolve().parents[3]


def make_project(folder: Path, name: str = "Sky Fort", settings: str | None = None) -> Path:
    write(folder / "project.xml", f'<project name="{name}" startScene="Menu"/>')
    write(folder / "config" / "SceneConfig.xml", '<SceneManager><scenes><scene type="Scene" name="Menu"/></scenes></SceneManager>')
    if settings is not None:
        write(folder / "android" / "app.json", settings)
    return folder


def read(folder: Path) -> android_project.AndroidSettings:
    return android_project.read(data_project.read_project(folder), ENGINE_DIR)


def test_a_project_with_no_android_folder_gets_every_default(tmp_path):
    project = make_project(tmp_path / "project")

    assert read(project) == android_project.AndroidSettings(
        package="dev.bagiengine.skyfort", label="Sky Fort", orientation="landscape", version_code=1,
        version_name=package_app.engine_version(ENGINE_DIR), icon=None)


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


def test_every_setting_of_the_project_is_taken(tmp_path):
    project = make_project(tmp_path / "project", settings=json.dumps(
        {"package": "com.example.fort_2", "label": "Fort", "orientation": "portrait", "versionCode": 2099999999, "versionName": "2.0 beta"}))
    icon = project / "android" / "icon.png"
    icon.write_bytes(web_packager.flat_color_png(48, "#102030"))

    assert read(project) == android_project.AndroidSettings(
        package="com.example.fort_2", label="Fort", orientation="portrait", version_code=2099999999, version_name="2.0 beta", icon=icon)


@pytest.mark.parametrize("settings, reason", [
    ("{", "cannot read .*app.json"),
    ("[]", "app.json must be an object"),
    ("null", "app.json must be an object"),
    ('{"packge": "a.b"}', "unknown key 'packge'"),
    ('{"label": "A", "label": "B"}', "'label' is twice"),
    ('{"package": "game"}', "no Android package name"),
    ('{"package": "com.example.3d"}', "no Android package name"),
    ('{"package": "com.example.game\\n"}', "package must be a text on one line"),
    ('{"package": 7}', "package must be a text"),
    ('{"label": " "}', "label must be a text"),
    ('{"label": null}', "label must be a text"),
    ('{"versionName": 2}', "versionName must be a text"),
    ('{"orientation": "sensorPortrait"}', "orientation must be one of landscape, portrait, all"),
    ('{"orientation": ["all"]}', "orientation must be one of"),
    ('{"versionCode": 0}', "versionCode must be a whole number"),
    ('{"versionCode": 2100000000}', "versionCode must be a whole number"),
    ('{"versionCode": "3"}', "versionCode must be a whole number"),
    ('{"versionCode": true}', "versionCode must be a whole number"),
    ('{"versionCode": 1.5}', "versionCode must be a whole number"),
])
def test_a_wrong_setting_is_refused_with_the_file_named(tmp_path, settings, reason):
    project = make_project(tmp_path / "project", settings=settings)

    with pytest.raises(PackageError, match=reason) as refused:
        read(project)

    assert "app.json" in str(refused.value)


@pytest.mark.parametrize("data, reason", [
    (b"GIF89a", "is no PNG"),
    (web_packager.PNG_SIGNATURE + struct.pack(">I4sII", 13, b"IHDR", 48, 32), "must be square, not 48x32"),
])
def test_an_icon_that_is_no_square_png_is_refused(tmp_path, data, reason):
    project = make_project(tmp_path / "project")
    (project / "android").mkdir()
    (project / "android" / "icon.png").write_bytes(data)

    with pytest.raises(PackageError, match=f"icon.png {reason}"):
        read(project)


def test_reading_the_settings_writes_nothing_into_the_project(tmp_path):
    project = make_project(tmp_path / "project", settings='{"label": "Fort"}')
    before = tree(project)

    read(project)

    assert tree(project) == before
