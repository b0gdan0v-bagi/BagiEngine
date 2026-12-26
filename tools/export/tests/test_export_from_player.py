"""export.py --platform android --android-player: a project put into a ready Android player with no tool of the SDK or the JDK. The
player file is made here of stand-in parts around the manifest of android_manifest.bin; the builds and the desktop player are the
stand-ins of test_export_android."""

import json
import zipfile
from pathlib import Path

import pytest

from export_support import tree, write
from test_apk_file import verify
from test_data_project import make_project
from test_export_android import PLAYER, Phone, lines_of, notices_section, phone, png, shader_project  # noqa: F401  (a fixture)

import android_apk
import android_manifest
import android_project

MANIFEST = Path(__file__).with_name("android_manifest.bin")
ICONS = ("res/mipmap-mdpi-v4/ic_launcher.png", "res/mipmap-xxhdpi-v4/ic_launcher.png")
LIBRARY = f"lib/arm64-v8a/lib{PLAYER}.so"
SHADERS = "assets/bagi/content/engine/config/shaders"


@pytest.fixture(autouse=True)
def no_sdk(monkeypatch):
    def asked(*_arguments):
        raise AssertionError("an APK of a ready player asks for no SDK and no JDK")

    monkeypatch.setattr(android_apk, "find_tools", asked)
    monkeypatch.setattr(android_project, "find_tools", asked)


def player_file(path: Path, *, icons=ICONS, notices: str | None = None, **changes) -> Path:
    """A ready player of the engine of `phone`, which is outside git."""
    info = {"format": 1, "version": "1.2.3", "commit": "", "target": PLAYER, "abi": "arm64-v8a", "minSdk": 26, **changes}
    with zipfile.ZipFile(path, "w") as archive:
        archive.writestr("player.json", json.dumps(info))
        archive.writestr("apk/AndroidManifest.xml", MANIFEST.read_bytes())
        archive.writestr("apk/resources.arsc", "table")
        archive.writestr("apk/classes.dex", "dex")
        archive.writestr(f"apk/{LIBRARY}", "library")
        archive.writestr("apk/assets/THIRD_PARTY_NOTICES.txt", notices_section() if notices is None else notices)
        for icon in icons:
            archive.writestr(f"apk/{icon}", "SDL's")
        archive.writestr("engine/config/Game.xml", "engine's")
        archive.writestr("engine/config/shaders/Lit.shader", "")
        archive.writestr("engine/mobile/config/ApplicationConfig.xml", "of the phone")
        archive.writestr("shaders/Lit.shaderbin", "of the player")
    return path


@pytest.fixture
def parts(tmp_path, phone) -> tuple[Path, Path]:
    """(ready player, built desktop player)."""
    return player_file(tmp_path / "player.zip"), write(tmp_path / "desktop" / PLAYER)


def with_player(phone: Phone, project: Path, parts: tuple[Path, Path], *more: str, host: bool = True, system: str = "Darwin") -> int:
    player, desktop = parts
    named = ("--host-player", str(desktop)) if host else ()
    return phone.export(project, "--android-player", str(player), *named, *more, system=system)


def apk_of(project: Path, name: str = "My Game") -> Path:
    return project / "dist" / f"{name}-android-release" / f"{name}.apk"


def test_a_project_is_put_into_a_ready_player_by_the_desktop_player_alone(tmp_path, capsys, phone, parts):
    project = shader_project(tmp_path)
    write(project / "android" / "app.json", '{"package": "org.me.game", "versionCode": 7, "versionName": "7.0", "orientation": "portrait", '
                                            '"label": "Моя игра"}')
    (project / "android" / "icon.png").write_bytes(png(48, 48))
    write(project / "permissions.json", '{"android": {"permissions": [{"name": "android.permission.CAMERA"}]}}')
    before = tree(project)

    code = with_player(phone, project, parts)

    out = apk_of(project).parent
    output = lines_of(capsys)
    assert code == 0, output
    assert output[-1] == f"== export ok: {out}"
    assert [line for line in output if line.startswith("== step")] == ["== step 1/3: configure", "== step 2/3: build", "== step 3/3: package"]
    assert any(line.startswith(f"apk: {apk_of(project)} (") and line.endswith("org.me.game 7.0 (7))") for line in output)
    # No cmake and no tool: the named desktop player checks and cooks the copy
    assert len(phone.commands) == 1 and phone.commands[0][0] == str(parts[1].resolve()) and phone.commands[0][-1] == "--cook-verify"
    assert (out / "bagi-package.txt").read_text(encoding="utf-8") == "My Game.apk\n"
    assert (phone.keys / "key.pk8").is_file()
    verify(apk_of(project), phone.keys / "cert.pem")
    with zipfile.ZipFile(apk_of(project)) as archive:
        names = set(archive.namelist())
        assert {"AndroidManifest.xml", "resources.arsc", "classes.dex", LIBRARY, "assets/THIRD_PARTY_NOTICES.txt", *ICONS} <= names
        index = archive.read("assets/bagi/bagi-files.txt").decode("utf-8").splitlines()[1:]
        assert {name.removeprefix("assets/bagi/") for name in names if name.startswith("assets/bagi/")} == {*index, "bagi-files.txt"}
        assert {"content/engine/config/Game.xml", "content/app/project.xml", "content/app/config/SceneConfig.xml",
                "content/platform/config/ApplicationConfig.xml"} <= set(index)
        assert archive.read(f"{SHADERS}/Lit.shaderbin") == b"of the player"
        assert archive.read("assets/bagi/content/app/config/shaders/Own.shaderbin") == b"project"
        assert all(archive.read(icon) == png(48, 48) for icon in ICONS)
        root = android_manifest.read(archive.read("AndroidManifest.xml")).root
    assert root.attribute("package", None).value == "org.me.game" and root.attribute("versionCode").value == 7
    assert root.named("application")[0].attribute("label").value == "Моя игра"
    assert [element.attribute("name").value for element in root.named("uses-permission")][-1] == "android.permission.CAMERA"
    assert tree(project) == {**before, **{key: value for key, value in tree(project).items() if key.startswith("dist")}}


def test_a_project_without_an_icon_keeps_the_players_and_a_linux_host_is_enough(tmp_path, capsys, phone, parts):
    project = shader_project(tmp_path)

    code = with_player(phone, project, parts, system="Linux")

    assert code == 0, lines_of(capsys)
    with zipfile.ZipFile(apk_of(project)) as archive:
        assert all(archive.read(icon) == b"SDL's" for icon in ICONS)


def test_without_a_named_desktop_player_the_release_one_is_built(tmp_path, capsys, phone, parts):
    project = shader_project(tmp_path)

    code = with_player(phone, project, parts, host=False)

    assert code == 0, lines_of(capsys)
    assert phone.programs() == ["cmake", "cmake", PLAYER]
    assert phone.commands[0] == ["cmake", "--preset", "macos-release"]
    assert apk_of(project).is_file()


def test_a_project_that_replaces_an_engine_source_takes_the_engines_shaders_from_its_cook(tmp_path, capsys, phone, parts):
    project = shader_project(tmp_path)
    write(project / "config" / "shaders" / "Lit.slang")

    code = with_player(phone, project, parts)

    assert code == 0, lines_of(capsys)
    with zipfile.ZipFile(apk_of(project)) as archive:
        assert archive.read(f"{SHADERS}/Lit.shaderbin") == b"engine"


@pytest.mark.parametrize("more, reason", [
    (("--platform", "web"), "--platform android"),
    (("--config", "debug"), "--config release"),
    (("--preset", "android-release"), "no --preset"),
])
def test_a_wrong_command_line_of_a_ready_player(tmp_path, capsys, phone, parts, more, reason):
    with pytest.raises(SystemExit) as usage:
        with_player(phone, shader_project(tmp_path), parts, *more)

    assert usage.value.code == 2 and reason in capsys.readouterr().err
    assert not phone.commands


def test_a_desktop_player_goes_with_a_ready_one(tmp_path, capsys, phone, parts):
    with pytest.raises(SystemExit) as usage:
        phone.export(shader_project(tmp_path), "--host-player", str(parts[1]))

    assert usage.value.code == 2 and "--android-player" in capsys.readouterr().err


@pytest.mark.parametrize("breaks, reason", [
    (lambda parts, project, monkeypatch: parts[0].unlink(), "there is no Android player"),
    (lambda parts, project, monkeypatch: player_file(parts[0], version="0.0.1"), "engine version 0.0.1"),
    (lambda parts, project, monkeypatch: parts[1].unlink(), "no --host-player"),
    (lambda parts, project, monkeypatch: write(project / "android" / "app.json", '{"icon": 1}'), "app.json"),
    (lambda parts, project, monkeypatch: monkeypatch.setenv("BAGI_ANDROID_KEY_DIR", str(project / "keys")), "cannot lie in the project"),
])
def test_what_cannot_be_packed_is_refused_before_any_command(tmp_path, capsys, phone, parts, monkeypatch, breaks, reason):
    project = shader_project(tmp_path)
    breaks(parts, project, monkeypatch)

    code = with_player(phone, project, parts)

    assert code == 1 and reason in lines_of(capsys)[-1]
    assert not phone.commands and not (project / "dist").exists() and not phone.keys.exists()


@pytest.mark.parametrize("folder", ["", ".partial", ".previous"], ids=["output", "partial", "previous"])
@pytest.mark.parametrize("option", [0, 1], ids=["android player", "host player"])
def test_a_named_file_in_a_folder_the_export_replaces_is_refused_and_kept(tmp_path, capsys, phone, parts, option, folder):
    project = shader_project(tmp_path)
    out = apk_of(project).parent
    replaced = out.with_name(out.name + folder)
    write(replaced / "bagi-package.txt", "My Game.apk\n")
    named = list(parts)
    named[option] = parts[option].rename(replaced / parts[option].name)
    before = tree(project / "dist")

    code = with_player(phone, project, tuple(named))

    assert code == 1 and "cannot lie in the output folder" in lines_of(capsys)[-1]
    assert not phone.commands and not phone.keys.exists()
    assert tree(project / "dist") == before


def test_a_system_that_cannot_build_needs_the_desktop_player_named(tmp_path, capsys, phone, parts):
    code = with_player(phone, shader_project(tmp_path), parts, host=False, system="Linux")

    assert code == 1 and "--host-player" in lines_of(capsys)[-1]
    assert not phone.commands


@pytest.mark.parametrize("ready", [False, True], ids=["built", "ready player"])
def test_a_name_windows_keeps_for_a_device_makes_no_apk_there(tmp_path, capsys, phone, parts, ready):
    project = make_project(tmp_path / "data", name="Com1")

    code = with_player(phone, project, parts, system="Windows") if ready else phone.export(project, system="Windows")

    assert code == 1 and "device" in lines_of(capsys)[-1]
    assert not phone.commands and not (project / "dist").exists()


@pytest.mark.parametrize("host", [False, True], ids=["built", "named"])
def test_a_dry_run_of_a_ready_player_writes_nothing(tmp_path, capsys, phone, parts, host):
    project = shader_project(tmp_path)
    before = (tree(project), tree(phone.engine))

    code = with_player(phone, project, parts, "--dry-run", host=host)

    output = lines_of(capsys)
    assert code == 0, output
    assert f"would pack {parts[0].resolve()} and the project into {apk_of(project)}, signed with the key in {phone.keys}" in output
    assert ("$ cmake --preset macos-release" in output) != host
    assert not phone.commands and not phone.keys.exists()
    assert (tree(project), tree(phone.engine)) == before


@pytest.mark.parametrize("breaks, reason", [
    (lambda phone, parts: setattr(phone, "fail", PLAYER), "the player refused the project"),
    (lambda phone, parts: player_file(parts[0], icons=()), "no launcher icon"),
    (lambda phone, parts: player_file(parts[0], notices="no section"), "has no section"),
])
def test_a_failed_export_from_a_ready_player_keeps_the_old_package(tmp_path, capsys, phone, parts, breaks, reason):
    project = shader_project(tmp_path)
    out = apk_of(project).parent
    write(out / "bagi-package.txt", "My Game.apk\n")
    write(apk_of(project), "old")
    before = tree(project / "dist")
    breaks(phone, parts)

    code = with_player(phone, project, parts)

    assert code == 1 and reason in lines_of(capsys)[-1]
    assert tree(project / "dist") == before
