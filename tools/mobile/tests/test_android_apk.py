"""Tests of tools/mobile/android_apk.py without an SDK or a device. Run: .venv/bin/python -m pytest tools/mobile/tests"""

import json
import re
import subprocess
import sys
from dataclasses import replace
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import android_apk  # noqa: E402
from app_permissions import Declarations, Feature, Permission  # noqa: E402  (android_apk puts tools/export on the path)


def write(path: Path, text: str) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    return path


def make_build(root: Path) -> android_apk.AppBuild:
    engine = root / "engine"
    game = root / "game"
    write(engine / "config" / "A.xml", "<engine/>")
    write(engine / "config" / "imgui.ini", "skipped")
    write(engine / "assets" / ".hidden", "skipped")
    write(engine / "assets" / "sprite.png", "png")
    write(engine / "mobile" / "config" / "ApplicationConfig.xml", "<engine-mobile/>")
    write(engine / "mobile" / "config" / "LoggerConfig.xml", "<engine-log/>")
    write(game / "config" / "A.xml", "<game/>")
    write(game / "mobile" / "config" / "ApplicationConfig.xml", "<game-mobile/>")
    return android_apk.AppBuild(target="BagiDemo", abi="arm64-v8a", min_sdk=26, build_type="Debug", engine_root=engine,
                                 app_root=game, notices=root / "notices.txt", libraries=(root / "libBagiDemo.so",))


def test_bundle_has_both_roots_and_the_game_mobile_config_over_the_engine_one(tmp_path):
    sources = android_apk.bundle_sources(make_build(tmp_path))

    assert sorted(sources) == [
        "content/app/config/A.xml",
        "content/engine/assets/sprite.png",
        "content/engine/config/A.xml",
        "content/platform/config/ApplicationConfig.xml",
        "content/platform/config/LoggerConfig.xml",
    ]
    assert sources["content/platform/config/ApplicationConfig.xml"].read_text() == "<game-mobile/>"


def with_shaders(build: android_apk.AppBuild, cook: Path | None, engine=("Lit",), game=()) -> android_apk.AppBuild:
    """The roots hold descriptors and their sources; the cook (layer0 the engine's, layer1 the game's) holds the .shaderbin files."""
    for root, names in ((build.engine_root, engine), (build.app_root, game)):
        for name in names:
            write(root / "config" / "shaders" / f"{name}.shader", "<shader/>")
            write(root / "config" / "shaders" / f"{name}.slang", "source")
        if names:
            write(root / "config" / "shaders" / "Common.slangh", "header")
    if cook is not None:
        for layer, names in enumerate((engine, game)):
            for name in names:
                write(cook / f"layer{layer}" / "config" / "shaders" / f"{name}.shaderbin", f"bin {name}")
    return replace(build, shader_dir=cook)


def test_a_bundle_takes_the_cooked_shaders_and_no_shader_source(tmp_path):
    build = with_shaders(make_build(tmp_path), tmp_path / "cook", engine=("Lit", "Draw"), game=("Water",))

    sources = android_apk.bundle_sources(build)

    # The descriptors stay (the library names a shader it has no form of); the sources are the cook's job
    assert sorted(name for name in sources if "/shaders/" in name) == [
        "content/app/config/shaders/Water.shader",
        "content/app/config/shaders/Water.shaderbin",
        "content/engine/config/shaders/Draw.shader",
        "content/engine/config/shaders/Draw.shaderbin",
        "content/engine/config/shaders/Lit.shader",
        "content/engine/config/shaders/Lit.shaderbin",
    ]
    assert sources["content/app/config/shaders/Water.shaderbin"].read_text() == "bin Water"


def test_a_game_without_shaders_needs_no_folder_in_the_cook(tmp_path):
    build = with_shaders(make_build(tmp_path), tmp_path / "cook")

    sources = android_apk.bundle_sources(build)

    assert not [name for name in sources if name.startswith("content/app/config/shaders")]
    assert "content/engine/config/shaders/Lit.shaderbin" in sources


def test_descriptors_with_no_cook_are_an_error_that_says_how_to_cook(tmp_path):
    build = with_shaders(make_build(tmp_path), None)

    with pytest.raises(android_apk.ApkError, match=r"--target BagiDemoCook.*ENGINE_ANDROID_SHADER_DIR"):
        android_apk.bundle_sources(build)


def test_a_hole_in_the_cook_is_an_error(tmp_path):
    build = with_shaders(make_build(tmp_path), tmp_path / "cook", engine=("Lit", "Draw"), game=("Water",))

    (tmp_path / "cook" / "layer0" / "config" / "shaders" / "Draw.shaderbin").unlink()
    with pytest.raises(android_apk.ApkError, match="engine shaders Draw"):
        android_apk.bundle_sources(build)

    write(tmp_path / "cook" / "layer0" / "config" / "shaders" / "Draw.shaderbin", "bin")
    for file in (tmp_path / "cook" / "layer1" / "config" / "shaders").iterdir():
        file.unlink()
    with pytest.raises(android_apk.ApkError, match="app shaders Water"):
        android_apk.bundle_sources(build)


def test_a_cook_without_the_engines_folder_is_no_cook_of_the_target(tmp_path):
    (tmp_path / "cook").mkdir()
    build = replace(make_build(tmp_path), shader_dir=tmp_path / "cook")

    with pytest.raises(android_apk.ApkError, match="is no cook of BagiDemo"):
        android_apk.bundle_sources(build)


def test_a_game_without_descriptors_and_without_a_cook_bundles_as_before(tmp_path):
    sources = android_apk.bundle_sources(make_build(tmp_path))

    assert not [name for name in sources if "/shaders/" in name]


def test_an_app_root_that_is_a_project_takes_its_project_file_along(tmp_path):
    build = make_build(tmp_path)
    write(build.app_root / "project.xml", "<project/>")
    write(build.engine_root / "project.xml", "<not-the-engines/>")

    android_apk.write_bundle(build, tmp_path / "bundle")

    lines = (tmp_path / "bundle" / "bagi-files.txt").read_text().splitlines()
    assert [name for name in lines if name.endswith("project.xml")] == ["content/app/project.xml"]
    assert (tmp_path / "bundle" / "content" / "app" / "project.xml").read_text() == "<project/>"


def test_index_names_the_marker_and_every_file_and_the_stamp_follows_the_content(tmp_path):
    build = make_build(tmp_path)
    folder = tmp_path / "bundle"

    stamp = android_apk.write_bundle(build, folder)
    lines = (folder / "bagi-files.txt").read_text().splitlines()

    assert lines[0] == stamp
    assert lines[1] == "bagi-package.txt"
    assert (folder / "bagi-package.txt").read_text() == "BagiDemo\n"
    assert all((folder / name).is_file() for name in lines[1:])
    assert android_apk.write_bundle(build, folder) == stamp
    write(build.app_root / "config" / "A.xml", "<changed/>")
    assert android_apk.write_bundle(build, folder) != stamp


def test_a_new_bundle_drops_files_of_the_old_one(tmp_path):
    build = make_build(tmp_path)
    folder = tmp_path / "bundle"
    android_apk.write_bundle(build, folder)
    (build.engine_root / "assets" / "sprite.png").unlink()

    android_apk.write_bundle(build, folder)

    assert not (folder / "content" / "engine" / "assets" / "sprite.png").exists()


@pytest.mark.parametrize("target, package", [("BagiDemo", "dev.bagi.demo"), ("BagiMahjong", "dev.bagi.mahjong"),
                                             ("Chess", "dev.bagi.chess"), ("3D", "dev.bagi.game3d")])
def test_default_package_is_a_valid_name_of_the_target(target, package):
    assert android_apk.default_package(target) == package
    assert android_apk.PACKAGE_PATTERN.match(package)


def test_manifest_names_the_package_the_library_and_the_orientation():
    text = android_apk.manifest_text(package="dev.bagi.demo", library="BagiDemo", orientation="portrait")

    assert 'package="dev.bagi.demo"' in text
    assert 'android:value="BagiDemo"' in text
    assert 'android:screenOrientation="sensorPortrait"' in text
    assert not re.search(r"@[A-Z_]+@", text)


@pytest.mark.parametrize("editor, value", [(False, "false"), (True, "true")])
def test_manifest_tells_the_activity_whether_the_app_has_the_editor(editor, value):
    text = android_apk.manifest_text(package="dev.bagi.demo", library="BagiDemo", orientation="all", editor=editor)

    assert f'android:name="dev.bagi.editor" android:value="{value}"' in text


@pytest.mark.parametrize("package, orientation", [("demo", "landscape"), ("dev.bagi.demo", "sideways"), ("1dev.demo", "all")])
def test_manifest_refuses_a_bad_package_or_orientation(package, orientation):
    with pytest.raises(android_apk.ApkError):
        android_apk.manifest_text(package=package, library="BagiDemo", orientation=orientation)


BLUETOOTH = Declarations(
    permissions=(Permission("android.permission.BLUETOOTH", max_sdk=30), Permission("android.permission.BLUETOOTH_SCAN", never_for_location=True),
                 Permission("android.permission.BLUETOOTH_CONNECT")),
    features=(Feature("android.hardware.bluetooth_le", required=False), Feature("android.hardware.bluetooth")),
)


def app_manifest(declarations: Declarations) -> str:
    return android_apk.manifest_text(package="dev.bagi.demo", library="BagiDemo", orientation="landscape", declarations=declarations)


def test_manifest_has_the_apps_features_and_permissions_with_their_conditions():
    lines = [line.strip() for line in app_manifest(BLUETOOTH).splitlines()]

    start = lines.index('<uses-permission android:name="android.permission.INTERNET" />') + 1
    assert lines[start:lines.index("", start)] == [
        '<uses-feature android:name="android.hardware.bluetooth_le" android:required="false" />',
        '<uses-feature android:name="android.hardware.bluetooth" android:required="true" />',
        '<uses-permission android:name="android.permission.BLUETOOTH" android:maxSdkVersion="30" />',
        '<uses-permission android:name="android.permission.BLUETOOTH_SCAN" android:usesPermissionFlags="neverForLocation" />',
        '<uses-permission android:name="android.permission.BLUETOOTH_CONNECT" />',
    ]


def test_manifest_without_declarations_is_the_template_with_the_values_of_the_arguments():
    expected = (android_apk.ENGINE_ANDROID / "AndroidManifest.xml.in").read_text(encoding="utf-8")
    for name, value in {"@PACKAGE@": "dev.bagi.demo", "@LIBRARY@": "BagiDemo", "@ORIENTATION@": "sensorLandscape",
                        "@EDITOR@": "false", "@APP_ELEMENTS@": ""}.items():
        expected = expected.replace(name, value)

    assert app_manifest(Declarations()) == expected
    assert '"android.permission.INTERNET" />\n\n    <application' in expected


@pytest.mark.parametrize("declarations", [
    Declarations(permissions=(Permission("android.permission.VIBRATE", max_sdk=30),)),
    Declarations(features=(Feature("android.hardware.touchscreen"),)),
    Declarations(features=(Feature("android.hardware.gamepad", required=False),)),
])
def test_manifest_refuses_a_name_the_engines_manifest_declares(declarations):
    with pytest.raises(android_apk.ApkError, match=r"already declared by the engine's manifest.*permissions\.json"):
        app_manifest(declarations)


def fake_tools(root: Path) -> android_apk.Tools:
    for name in ("d8", "d8.bat", "aapt2", "aapt2.exe", "zipalign", "zipalign.exe", "apksigner", "apksigner.bat"):
        write(root / "build-tools" / name, "")
    return android_apk.Tools(sdk=root, build_tools=root / "build-tools", android_jar=root / "android.jar", javac="javac", keytool="keytool")


class FakeRunner:
    """Remembers the commands; the one whose program name starts with `fail` fails."""

    def __init__(self, fail: str = ""):
        self.fail = fail
        self.commands = []

    def __call__(self, command):
        self.commands.append(list(command))
        code = 1 if self.fail and Path(command[0]).name.startswith(self.fail) else 0
        return subprocess.CompletedProcess(command, code, "", "")

    def java_sources(self) -> list[str]:
        javac = next(command for command in self.commands if command[0] == "javac")
        return [argument for argument in javac if argument.endswith(".java")]


@pytest.fixture
def java_folders(tmp_path, monkeypatch) -> tuple[Path, Path]:
    """SDL's and the engine's Java sources, stood in for."""
    sdl = write(tmp_path / "sdl" / "org" / "libsdl" / "SDLActivity.java", "class SDLActivity {}")
    engine = write(tmp_path / "engine" / "mobile" / "android" / "java" / "BagiActivity.java", "class BagiActivity {}")
    monkeypatch.setattr(android_apk, "SDL_JAVA", tmp_path / "sdl")
    monkeypatch.setattr(android_apk, "ENGINE_ANDROID", tmp_path / "engine" / "mobile" / "android")
    return sdl, engine


def compiled_sources(tmp_path: Path, app_root: Path) -> list[str]:
    runner = FakeRunner()
    android_apk.compile_java(fake_tools(tmp_path / "sdk"), tmp_path / "work", 26, app_root, runner)
    return runner.java_sources()


def test_javac_takes_the_apps_java_sources_and_no_dot_file(tmp_path, java_folders):
    folder = tmp_path / "game" / "mobile" / "android" / "java"
    sensor = write(folder / "dev" / "game" / "Sensor.java", "class Sensor {}")
    write(folder / "dev" / "game" / "._Sensor.java", "not Java")
    write(folder / ".hidden" / "Old.java", "class Old {}")
    write(folder / "dev" / "game" / "notes.txt", "not Java")

    assert compiled_sources(tmp_path, tmp_path / "game") == sorted(str(path) for path in (*java_folders, sensor))


@pytest.mark.parametrize("app_folder", ["game", "engine"])
def test_javac_takes_each_source_once_without_a_folder_of_the_apps_own(tmp_path, java_folders, app_folder):
    # `engine`: the app's root is the engine's, so its Java folder is the engine's
    assert compiled_sources(tmp_path, tmp_path / app_folder) == sorted(str(path) for path in java_folders)


def apk_build(tmp_path: Path, declarations: str) -> tuple[android_apk.AppBuild, android_apk.ApkOptions]:
    """A build that looks ready to pack, its app declaring `declarations`."""
    build = make_build(tmp_path)
    write(build.notices, "notices")
    write(build.libraries[0], "library")
    write(build.app_root / "permissions.json", declarations)
    options = android_apk.ApkOptions(out=tmp_path / "out" / "BagiDemo.apk", package="dev.bagi.demo", label="Demo", version_code=1,
                                     version_name="0.1", orientation="landscape", strip=False)
    return build, options


def test_the_apk_takes_the_permissions_and_the_java_of_the_apps_root(tmp_path, java_folders):
    build, options = apk_build(tmp_path, json.dumps({"android": {"permissions": [{"name": "android.permission.CAMERA"}]}}))
    write(tmp_path / "engine" / "mobile" / "android" / "AndroidManifest.xml.in", "<manifest>@APP_ELEMENTS@</manifest>")
    sensor = write(build.app_root / "mobile" / "android" / "java" / "Sensor.java", "class Sensor {}")
    runner = FakeRunner(fail="aapt2")

    # The first aapt2 command comes after the manifest is written and the Java compiled
    with pytest.raises(android_apk.ApkError, match="aapt2"):
        android_apk.build_apk(build, options, fake_tools(tmp_path / "sdk"), signing=None, runner=runner, log=lambda line: None)

    manifest = (options.out.parent / "BagiDemo.work" / "AndroidManifest.xml").read_text(encoding="utf-8")
    assert '<uses-permission android:name="android.permission.CAMERA" />' in manifest
    assert str(sensor) in runner.java_sources()


class PackingRunner(FakeRunner):
    """Writes the file each tool is asked for, so a build goes to its end."""

    def __call__(self, command):
        result = super().__call__(command)
        program = Path(command[0]).name.split(".")[0]
        if program == "d8":
            write(Path(command[command.index("--output") + 1]) / "classes.dex", "dex")
        elif program == "aapt2" and command[1] == "link":
            write(Path(command[command.index("-o") + 1]), "")
        elif program == "zipalign":
            write(Path(command[-1]), "aligned")
        elif program == "apksigner":
            write(Path(command[command.index("--out") + 1]), "signed")
        return result


def packed(tmp_path: Path, **changes) -> tuple[android_apk.ApkOptions, list[str]]:
    """An APK packed with fake tools, under `changes` to the options; what it logged."""
    build, options = apk_build(tmp_path, "{}")
    write(tmp_path / "engine" / "mobile" / "android" / "AndroidManifest.xml.in", "<manifest/>")
    options = replace(options, **changes)
    signing = android_apk.Signing(tmp_path / "key", "alias", "store", "key")
    log: list[str] = []
    android_apk.build_apk(build, options, fake_tools(tmp_path / "sdk"), signing, runner=PackingRunner(), log=log.append)
    return options, log


def test_a_key_of_two_files_signs_with_no_password(tmp_path, java_folders):
    build, options = apk_build(tmp_path, "{}")
    write(tmp_path / "engine" / "mobile" / "android" / "AndroidManifest.xml.in", "<manifest/>")
    key = android_apk.KeyFiles(tmp_path / "key.pk8", tmp_path / "cert.pem")
    runner = PackingRunner()

    android_apk.build_apk(build, options, fake_tools(tmp_path / "sdk"), key, runner=runner, log=lambda line: None)

    sign = runner.commands[-1]
    aligned = options.out.parent / "BagiDemo.work" / "aligned.apk"
    assert Path(sign[0]).name.startswith("apksigner")
    assert sign[1:] == ["sign", "--key", str(key.key), "--cert", str(key.certificate), "--out", str(options.out), str(aligned)]


@pytest.fixture
def template_resources(tmp_path, monkeypatch) -> None:
    for density in ("mdpi", "xxhdpi"):
        write(tmp_path / "res" / f"mipmap-{density}" / "ic_launcher.png", "SDL's")
    write(tmp_path / "res" / "values" / "strings.xml", "<resources/>")
    monkeypatch.setattr(android_apk, "SDL_RES", tmp_path / "res")


def icons(options: android_apk.ApkOptions) -> list[str]:
    folder = options.out.parent / f"{options.out.stem}.work" / "res"
    return [file.read_text() for file in sorted(folder.glob("mipmap-*/ic_launcher.png"))]


@pytest.mark.parametrize("label, written", [
    ("Sky Fort", "Sky Fort"),
    ("@home", "\\@home"),
    ("?!", "\\?!"),
    ("a\\b's <\"c\">", "a\\\\b\\'s &lt;\\\"c\\\"&gt;"),
])
def test_a_label_is_written_so_that_aapt2_reads_it_as_it_is(tmp_path, template_resources, label, written):
    android_apk.write_resources(tmp_path / "out", label)

    assert f'<string name="app_name">{written}</string>' in (tmp_path / "out" / "values" / "strings.xml").read_text(encoding="utf-8")


def test_an_apk_keeps_the_templates_icon_unless_one_is_given(tmp_path, java_folders, template_resources):
    options, _ = packed(tmp_path)

    assert icons(options) == ["SDL's", "SDL's"]


def test_a_given_icon_takes_the_place_of_the_templates(tmp_path, java_folders, template_resources):
    options, _ = packed(tmp_path, icon=write(tmp_path / "icon.png", "own"))

    assert icons(options) == ["own", "own"]


def test_an_icon_that_is_not_there_stops_the_apk_before_any_tool(tmp_path):
    build, options = apk_build(tmp_path, "{}")
    options = replace(options, icon=tmp_path / "missing.png")

    with pytest.raises(android_apk.ApkError, match="missing.png does not exist"):
        android_apk.build_apk(build, options, tools=None, signing=None, log=lambda line: None)


@pytest.mark.parametrize("size_warning", [True, False])
def test_the_sites_size_warning_can_be_left_out(tmp_path, java_folders, template_resources, monkeypatch, size_warning):
    monkeypatch.setattr(android_apk, "MAX_APK_BYTES", 0)

    _, log = packed(tmp_path, size_warning=size_warning)

    assert any(line.startswith("warning:") for line in log) == size_warning


@pytest.mark.parametrize("declarations, named", [
    ('{"android": {"permision": []}}', "permissions.json.*'permision'"),
    ('{"android": {"permissions": [{"name": "android.permission.VIBRATE"}]}}', "already declared"),
])
def test_a_wrong_declaration_stops_the_apk_before_any_tool(tmp_path, declarations, named):
    build, options = apk_build(tmp_path, declarations)
    runner = FakeRunner()

    with pytest.raises(android_apk.ApkError, match=named):
        android_apk.build_apk(build, options, tools=None, signing=None, runner=runner, log=lambda line: None)

    assert not runner.commands
    assert not options.out.parent.exists()


def test_log_judge_finds_the_start_and_the_failures():
    started, failures = android_apk.judge_log([
        "I/Bagi    ( 123): [Info] [12:00:00] Run mode: Game",
        "W/Bagi    ( 123): [Warning] [12:00:00] a warning",
    ])
    assert started and not failures

    started, failures = android_apk.judge_log([
        "E/Bagi    ( 123): [Error] [12:00:00] Cannot read 'x'",
        "E/AndroidRuntime( 123): FATAL EXCEPTION: main",
        "E/linker  ( 123): dlopen failed: library \"libSDL3_image.so\" not found",
    ])
    assert not started and len(failures) == 3


def test_build_description_is_read_and_a_wrong_one_is_refused(tmp_path):
    good = write(tmp_path / "good.json", json.dumps({
        "format": 1, "target": "BagiDemo", "abi": "arm64-v8a", "minSdk": 26, "buildType": "Release", "engineRoot": "/e",
        "appRoot": "/g", "notices": "/n.txt", "libraries": ["/libBagiDemo.so", "/libSDL3.so"]}))
    build = android_apk.read_build(good)
    assert build.target == "BagiDemo" and build.min_sdk == 26 and len(build.libraries) == 2
    assert build.shader_dir is None

    cooked = json.loads(good.read_text())
    cooked["shaderDir"] = "/cook/BagiDemo"
    assert android_apk.read_build(write(tmp_path / "cooked.json", json.dumps(cooked))).shader_dir == Path("/cook/BagiDemo")
    cooked["shaderDir"] = ""
    assert android_apk.read_build(write(tmp_path / "empty.json", json.dumps(cooked))).shader_dir is None

    with pytest.raises(android_apk.ApkError):
        android_apk.read_build(write(tmp_path / "old.json", json.dumps({"format": 2})))
    with pytest.raises(android_apk.ApkError):
        android_apk.read_build(write(tmp_path / "short.json", json.dumps({"format": 1, "target": "x"})))


def test_build_description_says_whether_the_build_has_the_editor(tmp_path):
    description = {"format": 1, "target": "BagiDemo", "abi": "arm64-v8a", "minSdk": 26, "buildType": "Release", "engineRoot": "/e",
                   "appRoot": "/g", "notices": "/n.txt", "libraries": ["/libBagiDemo.so"]}
    assert android_apk.read_build(write(tmp_path / "old.json", json.dumps(description))).editor is False
    description["editor"] = True
    assert android_apk.read_build(write(tmp_path / "editor.json", json.dumps(description))).editor is True


def packed_options(tmp_path: Path, monkeypatch, editor: bool, *arguments: str) -> android_apk.ApkOptions:
    """What `build` hands to the packer for a description with or without the editor."""
    packed = []
    monkeypatch.setattr(android_apk, "find_tools", lambda sdk: None)
    monkeypatch.setattr(android_apk, "debug_signing", lambda tools: None)
    monkeypatch.setattr(android_apk, "read_build", lambda path: replace(make_build(tmp_path), editor=editor))
    monkeypatch.setattr(android_apk, "build_apk", lambda app, options, tools, signing: packed.append(options))
    assert android_apk.main(["build", "--manifest", str(tmp_path / "out" / "android" / "BagiDemo.json"), *arguments]) == 0
    return packed[0]


def test_an_editor_apk_installs_beside_the_player_apk_and_turns_every_way(tmp_path, monkeypatch):
    player = packed_options(tmp_path, monkeypatch, False)
    editor = packed_options(tmp_path, monkeypatch, True)

    assert (player.package, player.label, player.orientation, player.out.name) == ("dev.bagi.demo", "BagiDemo", "landscape",
                                                                                  "BagiDemo.apk")
    assert (editor.package, editor.label, editor.orientation, editor.out.name) == ("dev.bagi.demo.editor", "BagiDemo Editor", "all",
                                                                                  "BagiDemoEditor.apk")


def test_what_the_command_names_wins_over_the_editor_defaults(tmp_path, monkeypatch):
    out = tmp_path / "Own.apk"
    options = packed_options(tmp_path, monkeypatch, True, "--package", "dev.own.tool", "--label", "Tool", "--orientation", "portrait",
                             "--out", str(out))
    assert (options.package, options.label, options.orientation, options.out) == ("dev.own.tool", "Tool", "portrait", out.resolve())


def test_a_named_key_needs_its_password_in_the_environment(tmp_path, monkeypatch):
    keystore = write(tmp_path / "game.jks", "key")
    monkeypatch.delenv("BAGI_TEST_PASS", raising=False)
    with pytest.raises(android_apk.ApkError, match="BAGI_TEST_PASS"):
        android_apk.named_signing(str(keystore), "game", "BAGI_TEST_PASS", None)

    monkeypatch.setenv("BAGI_TEST_PASS", "secret")
    signing = android_apk.named_signing(str(keystore), "game", "BAGI_TEST_PASS", None)
    assert signing.store_password == signing.key_password == "secret"


def test_an_unbuilt_library_stops_the_apk_before_any_tool(tmp_path):
    build = make_build(tmp_path)
    options = android_apk.ApkOptions(out=tmp_path / "out" / "BagiDemo.apk", package="dev.bagi.demo", label="Demo", version_code=1,
                                     version_name="0.1", orientation="landscape", strip=False)

    def no_tool(command):
        raise AssertionError(f"no tool may run: {command}")

    with pytest.raises(android_apk.ApkError, match="is not built"):
        android_apk.build_apk(build, options, tools=None, signing=None, runner=no_tool)


def test_lifecycle_verdict_wants_every_step_and_no_failure():
    lines = [
        "I/Bagi    ( 123): [Info] [12:00:00] Lifecycle: entering the background",
        "I/Bagi    ( 123): [Info] [12:00:01] Lifecycle: back in the foreground",
    ]
    steps = [android_apk.BACKGROUND_LINE, android_apk.FOREGROUND_LINE]
    assert android_apk.lifecycle_verdict(lines, steps) == []
    assert android_apk.lifecycle_verdict(lines[:1], steps) == [android_apk.FOREGROUND_LINE]
    failing = [*lines, "E/Bagi    ( 123): [Error] [12:00:02] a texture did not load"]
    assert android_apk.lifecycle_verdict(failing, steps) == [failing[-1]]


@pytest.mark.parametrize("run_mode, presses", [("Run mode: Game", 1), ("Run mode: Editor", 2)])
def test_lifecycle_gives_an_editor_a_back_for_its_start_notice(monkeypatch, run_mode, presses):
    commands = []
    monkeypatch.setattr(android_apk, "run_tool", lambda command, runner=None: commands.append(list(command)))
    monkeypatch.setattr(android_apk, "_run", lambda command: type("Done", (), {"stdout": "123"})())
    monkeypatch.setattr(android_apk, "_wait_for", lambda adb, expected, seconds: [])
    monkeypatch.setattr(android_apk, "_logcat", lambda adb: [f"I/Bagi    ( 123): [Info] [12:00:00] {run_mode}"])
    monkeypatch.setattr(android_apk.time, "sleep", lambda seconds: None)

    assert android_apk.check_lifecycle(["adb"], "dev.bagi.demo", log=lambda line: None) == android_apk.EXIT_OK
    assert [command for command in commands if "KEYCODE_BACK" in command] == [["adb", "shell", "input", "keyevent", "KEYCODE_BACK"]] * presses


def test_pull_refuses_a_path_outside_the_storage(tmp_path):
    with pytest.raises(android_apk.ApkError):
        android_apk.pull_file(None, "dev.bagi.demo", "../databases/x", tmp_path / "x", None)


def test_start_command_hands_engine_arguments_only_when_given():
    adb = ["adb", "-s", "emulator-5554"]
    plain = android_apk.start_command(adb, "dev.bagi.demo")
    assert plain == [*adb, "shell", "am", "start", "-n", "dev.bagi.demo/dev.bagi.engine.BagiActivity"]
    with_args = android_apk.start_command(adb, "dev.bagi.demo", ["--webgl-lose-context=120", "--x"])
    assert with_args == [*plain, "--esa", android_apk.ARGUMENTS_EXTRA, "--webgl-lose-context=120,--x"]


def test_the_activity_turns_the_frame_report_extra_into_the_engines_argument():
    source = (android_apk.ENGINE_ANDROID / "java" / "dev" / "bagi" / "engine" / "BagiActivity.java").read_text(encoding="utf-8")
    assert '"dev.bagi.frameReport"' in source
    assert '"--frame-report="' in source


def test_the_editor_starts_an_apk_with_the_extra_the_activity_reads():
    engine = android_apk.ENGINE_ANDROID.parents[1]
    header = (engine / "src" / "Widgets" / "Export" / "Device" / "ExportDeviceRun.h").read_text(encoding="utf-8")
    named = re.search(r'kExportDeviceFramesExtra = "([^"]+)"', header)
    activity = (android_apk.ENGINE_ANDROID / "java" / "dev" / "bagi" / "engine" / "BagiActivity.java").read_text(encoding="utf-8")
    assert named and f'FRAME_REPORT_KEY = "{named.group(1)}"' in activity
