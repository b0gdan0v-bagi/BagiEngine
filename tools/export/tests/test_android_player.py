"""export.py android-player and the reader of its file (android_player.py): what the ready Android player holds and what of it is
refused. The SDK, the builds and the cook are the stand-ins of test_export_android."""

import json
import subprocess
import zipfile
from pathlib import Path

import pytest

from export_support import tree, write
from test_export_android import PLAYER, Phone, lines_of, phone  # noqa: F401  (phone is a fixture)

import android_apk
import android_notices
import android_player
import android_project
import export
from package_desktop import PackageError


def make(phone: Phone, *more: str, system: str = "Darwin") -> int:
    return export.main(["android-player", *more], runner=phone.runner, tool_runner=phone.tool, system=system)


def default_file(phone: Phone) -> Path:
    return phone.engine / "dist" / "BagiAndroidPlayer-1.2.3.zip"


def engine_content(engine: Path) -> None:
    write(engine / "config" / "Game.xml")
    write(engine / "config" / "imgui.ini")
    write(engine / "assets" / "fonts" / "a.ttf", "font")
    write(engine / "mobile" / "config" / "ApplicationConfig.xml", "of the phone")
    write(engine / "tools" / "player" / "config" / "SceneConfig.xml", "of the player alone")


def bundle_of(engine_root: Path, shader_dir: Path, app_root: Path) -> set[str]:
    build = android_apk.AppBuild(target=PLAYER, abi="arm64-v8a", min_sdk=26, build_type="Release", engine_root=engine_root,
                                 app_root=app_root, notices=app_root, libraries=(), shader_dir=shader_dir)
    return set(android_apk.bundle_sources(build))


def test_the_player_holds_all_an_apk_needs_but_the_project(tmp_path, capsys, phone):
    engine_content(phone.engine)

    code = make(phone)

    player = default_file(phone)
    output = lines_of(capsys)
    assert code == 0, output
    assert output[-1] == f"== export ok: {player}"
    assert any(line.startswith(f"player: {player} (") and line.endswith(" MB)") for line in output)
    assert [line for line in output if line.startswith("== step")] == ["== step 1/3: configure", "== step 2/3: build", "== step 3/3: package"]
    assert phone.programs() == ["cmake", "cmake", "cmake", "cmake", "javac", "d8", "aapt2", "aapt2", "llvm-strip"]
    assert phone.commands[1][-1] == "BagiPlayerCook"
    assert phone.commands[2] == ["cmake", "--preset", "android-release", "-B", str(phone.build_dir()), "-DENGINE_BUILD_TESTS=OFF"]
    assert 'package="dev.bagiengine.placeholder"' in phone.manifest_text
    assert not phone.keys.exists()
    with zipfile.ZipFile(player) as archive:
        assert sorted(archive.namelist()) == sorted([
            "player.json", "apk/AndroidManifest.xml", "apk/resources.arsc", "apk/classes.dex", f"apk/lib/arm64-v8a/lib{PLAYER}.so",
            "apk/assets/THIRD_PARTY_NOTICES.txt", "engine/config/Game.xml", "engine/config/shaders/Lit.shader", "engine/assets/fonts/a.ttf",
            "engine/mobile/config/ApplicationConfig.xml", "shaders/Lit.shaderbin"])
        assert json.loads(archive.read("player.json")) == {"format": 1, "version": "1.2.3", "commit": "", "target": PLAYER,
                                                           "abi": "arm64-v8a", "minSdk": 26}

    read = android_player.read(player, phone.engine)
    android_player.unpack(read, tmp_path / "unpacked")

    assert (read.target, read.abi, read.min_sdk) == (PLAYER, "arm64-v8a", 26)
    # The engine root of the player bundles as the checkout does
    cooked = tmp_path / "cook"
    write(cooked / "layer0" / "config" / "shaders" / "Lit.shaderbin")
    empty = tmp_path / "no-project"
    empty.mkdir()
    assert bundle_of(tmp_path / "unpacked" / "engine", cooked, empty) == bundle_of(phone.engine, cooked, empty)
    assert (tmp_path / "unpacked" / "shaders" / "Lit.shaderbin").read_text(encoding="utf-8") == "without the project"


def player_file(path: Path, *names: str, **changes) -> Path:
    """A player file as far as the reader looks, of an engine outside git."""
    info = {"format": 1, "version": "1.2.3", "commit": "", "target": PLAYER, "abi": "arm64-v8a", "minSdk": 26, **changes}
    path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(path, "w") as archive:
        archive.writestr("player.json", json.dumps(info))
        for name in names:
            archive.writestr(name, "data")
    return path


@pytest.mark.parametrize("breaks, reason", [
    (lambda path: None, "there is no Android player"),
    (lambda path: write(path, "not a zip"), "is no Android player"),
    (lambda path: player_file(path, format=2), "format 2"),
    (lambda path: player_file(path, version="1.2.4"), "engine version 1.2.4, this engine of 1.2.3"),
    (lambda path: player_file(path, commit="abc"), "engine commit abc, this engine of none"),
    (lambda path: player_file(path, minSdk="new"), "is no Android player"),
    (lambda path: player_file(path, "engine/../../x"), "leave its folder"),
    (lambda path: player_file(path, "/engine/x"), "leave its folder"),
    (lambda path: player_file(path, "apk/C:x"), "leave its folder"),
])
def test_the_reader_refuses_and_names_the_cure(tmp_path, phone, breaks, reason):
    path = tmp_path / "player.zip"
    breaks(path)

    with pytest.raises(PackageError, match=reason) as error:
        android_player.read(path, phone.engine)

    assert "export.py android-player" in str(error.value)


def test_a_player_is_of_the_commit_of_the_engine_it_was_made_from(tmp_path, phone):
    def commit() -> str:
        subprocess.run(["git", "-C", str(phone.engine), "-c", "user.name=t", "-c", "user.email=t@localhost", "-c", "commit.gpgsign=false",
                        "commit", "-q", "--allow-empty", "-m", "step"], check=True)
        return android_player.engine_commit(phone.engine)

    subprocess.run(["git", "init", "-q", str(phone.engine)], check=True)
    path = player_file(tmp_path / "player.zip", commit=commit())
    android_player.read(path, phone.engine)

    commit()

    with pytest.raises(PackageError, match="engine commit"):
        android_player.read(path, phone.engine)


@pytest.mark.parametrize("fail", ["--build", "link", "llvm-strip", "notices", "cook"])
def test_a_failed_step_keeps_the_older_player(capsys, phone, monkeypatch, fail):
    older = player_file(default_file(phone), version="0.0.1")
    before = tree(older.parent)
    if fail == "notices":
        monkeypatch.setattr(android_notices, "REQUIRED_TITLES", (*android_notices.REQUIRED_TITLES, "a text the build lacks"))
        build = phone._build_player
        monkeypatch.setattr(phone, "_build_player", lambda folder: (build(folder), write(
            folder / "bin" / "THIRD_PARTY_NOTICES.txt", "no section")))
    elif fail == "cook":
        write(phone.engine / "config" / "shaders" / "New.shader")
    else:
        phone.fail = fail

    code = make(phone)

    assert code == 1, lines_of(capsys)
    assert tree(older.parent) == before


def test_a_cancel_while_the_file_is_written_keeps_the_older_player(phone):
    class Stop(Exception):
        pass

    def stop() -> None:
        raise Stop

    older = player_file(default_file(phone), version="0.0.1")
    before = tree(older.parent)
    phone._build_player(phone.build_dir())
    build = android_apk.read_build(phone.build_dir() / "android" / f"{PLAYER}.json")
    cooked = phone.engine / "build" / "macos-release" / "cooked" / PLAYER

    with pytest.raises(Stop):
        android_player.write(older, build, cooked, tools=phone.tools, engine_dir=phone.engine,
                             runner=lambda command: phone.tool(command, {}, None), checkpoint=stop)

    assert tree(older.parent) == before


def test_a_file_that_is_no_player_is_not_replaced(tmp_path, capsys, phone):
    mine = write(tmp_path / "notes.zip", "mine")

    code = make(phone, "--out", str(mine))

    assert code == 1 and "is no Android player" in lines_of(capsys)[-1]
    assert not phone.commands and mine.read_text(encoding="utf-8") == "mine"


@pytest.mark.parametrize("system, reason", [("Linux", "macOS or Windows"), ("Darwin", "ANDROID_HOME")])
def test_a_machine_that_cannot_make_it_is_told_before_any_command(capsys, phone, monkeypatch, system, reason):
    def no_sdk():
        raise android_apk.MissingTool("no Android SDK: set ANDROID_HOME")

    monkeypatch.setattr(android_project, "find_tools", no_sdk)

    code = make(phone, system=system)

    assert code == 1 and reason in lines_of(capsys)[-1]
    assert not phone.commands


def test_a_dry_run_names_the_commands_and_the_file_and_writes_nothing(capsys, phone, monkeypatch):
    def no_tools():
        raise AssertionError("a dry run looks for no tool")

    monkeypatch.setattr(android_project, "find_tools", no_tools)
    before = tree(phone.engine)

    code = make(phone, "--dry-run")

    output = lines_of(capsys)
    assert code == 0, output
    assert f"$ cmake --preset android-release -B {phone.build_dir()} -DENGINE_BUILD_TESTS=OFF" in output
    assert f"would write the Android player {default_file(phone)}" in output
    assert not phone.commands and tree(phone.engine) == before
