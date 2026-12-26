"""export.py --platform android: the commands of an APK of a project folder, what goes into it and what is refused. The SDK, the JDK,
the builds and the player are stood in for by files in a temp folder, the signing key too (BAGI_ANDROID_KEY_DIR)."""

import json
import os
import shutil
import struct
import subprocess
import sys
import threading
import zipfile
import zlib
from pathlib import Path

import pytest

from export_support import tree, write
from test_data_project import make_project

import android_apk
import android_notices
import android_project
import export
import package_desktop

PLAYER = "BagiPlayer"
# Before a test stands in for it
ORIGINAL_FIND_TOOLS = android_project.find_tools


def png(width: int, height: int) -> bytes:
    header = struct.pack(">II5B", width, height, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + struct.pack(">I", len(header)) + b"IHDR" + header + struct.pack(">I", zlib.crc32(b"IHDR" + header))


class Phone:
    """An engine checkout with a built desktop player, the SDK and the JDK; `fail` is a word of the command that exits with an error."""

    def __init__(self, root: Path, monkeypatch):
        self.engine = (root / "engine").resolve()
        self.keys = (root / "keys").resolve()
        self.fail = ""
        self.commands: list[list[str]] = []
        self.manifest_text = ""
        self.apk_files: dict[str, bytes] = {}
        header = "".join(f"#define BE_ENGINE_VERSION_{name} {number}\n" for name, number in zip(("MAJOR", "MINOR", "PATCH"), (1, 2, 3)))
        write(self.engine / "src" / "Modules" / "BECore" / "Utils" / "EngineVersion.h", header)
        write(self.engine / "config" / "shaders" / "Lit.shader")
        write(self.engine / "config" / "shaders" / "Lit.slang")
        (self.engine / "tools" / "player").mkdir(parents=True)

        android = self.engine / "mobile" / "android"
        write(android / "AndroidManifest.xml.in", '<manifest package="@PACKAGE@" turn="@ORIENTATION@">'
                                                  '<uses-permission android:name="android.permission.INTERNET" />@APP_ELEMENTS@</manifest>')
        write(android / "java" / "BagiActivity.java")
        write(root / "sdl" / "java" / "SDLActivity.java")
        write(root / "sdl" / "res" / "mipmap-mdpi" / "ic_launcher.png", "SDL's")
        write(root / "sdl" / "res" / "values" / "strings.xml")
        monkeypatch.setattr(android_apk, "ENGINE_ANDROID", android)
        monkeypatch.setattr(android_apk, "SDL_JAVA", root / "sdl" / "java")
        monkeypatch.setattr(android_apk, "SDL_RES", root / "sdl" / "res")

        sdk = root / "sdk"
        for name in ("d8", "d8.bat", "aapt2", "aapt2.exe", "zipalign", "zipalign.exe", "apksigner", "apksigner.bat"):
            write(sdk / "build-tools" / name)
        self.tools = android_apk.Tools(sdk=sdk, build_tools=sdk / "build-tools", android_jar=sdk / "android.jar", javac="javac",
                                       keytool="keytool")
        monkeypatch.setattr(android_project, "find_tools", lambda: (self.tools, "java"))

        for host in ("macos-release", "windows-clang-release"):
            build = self.engine / "build" / host
            player = write(build / "bin" / PLAYER)
            write(build / "export" / f"{PLAYER}.json", json.dumps({
                "target": PLAYER, "executable": str(player), "engineRoot": str(self.engine), "appRoot": str(self.engine / "tools" / "player"),
                "notices": str(player), "libraries": []}))
            write(build / "cooked" / PLAYER / "layer0" / "config" / "shaders" / "Lit.shaderbin", "without the project")

        monkeypatch.setattr(export, "ENGINE_DIR", self.engine)
        monkeypatch.setenv("BAGI_ANDROID_KEY_DIR", str(self.keys))

    def build_dir(self, config: str = "release") -> Path:
        return self.engine / "build" / "export" / f"android-{config}-player"

    def _failed(self, command) -> int:
        return 1 if self.fail and any(self.fail in Path(argument).name for argument in command[:2] + command[-1:]) else 0

    def runner(self, command, cwd, env, cancel) -> int:
        """The commands of the steps: cmake and the player."""
        self.commands.append(command)
        if self._failed(command):
            return 1
        cook = next((argument.removeprefix("--cook=") for argument in command if argument.startswith("--cook=")), None)
        if cook:
            project = Path(command[1].removeprefix("--project="))
            write(Path(cook) / "layer0" / "config" / "shaders" / "Lit.shaderbin", "engine")
            (Path(cook) / "layer1" / "config").mkdir(parents=True)
            for descriptor in (project / "config" / "shaders").glob("*.shader"):
                write(Path(cook) / "layer2" / "config" / "shaders" / f"{descriptor.stem}.shaderbin", "project")
        elif command[1] == "--build" and Path(command[2]).name.startswith("android-"):
            self._build_player(Path(command[2]))
        return 0

    def _build_player(self, build: Path) -> None:
        library = write(build / "lib" / f"lib{PLAYER}.so", "library")
        ndk = build / "ndk"
        write(ndk / "toolchains" / "llvm" / "prebuilt" / "host" / "bin" / "llvm-strip")
        write(build / "CMakeCache.txt", f"ANDROID_NDK_ROOT:PATH={ndk}\n")
        section = android_notices.MARKER + "\n"
        for title in android_notices.REQUIRED_TITLES:
            section += (f"{android_notices.SUB_RULE}\n{android_notices.TITLE_PREFIX}{title}\n{android_notices.FILE_PREFIX}NOTICE\n"
                        f"{android_notices.SUB_RULE}\nthe text\n")
        notices = write(build / "bin" / "THIRD_PARTY_NOTICES.txt", section)
        write(build / "android" / f"{PLAYER}.json", json.dumps({
            "format": 1, "target": PLAYER, "abi": "arm64-v8a", "minSdk": 26, "buildType": "Release", "engineRoot": str(self.engine),
            "appRoot": str(self.engine / "tools" / "player"), "notices": str(notices), "shaderDir": "", "libraries": [str(library)]}))

    def tool(self, command, env, cancel) -> subprocess.CompletedProcess:
        """The tools of the APK and of the key."""
        self.commands.append(command)
        if self._failed(command):
            return subprocess.CompletedProcess(command, 1, "", "it broke")
        program = Path(command[0]).name.split(".")[0]

        def after(option: str) -> Path:
            return Path(command[command.index(option) + 1])

        if program == "keytool":
            write(after("-keystore"), "keystore")
        elif program == "java":
            write(Path(command[-2]), "key")
            write(Path(command[-1]), "certificate")
        elif program == "javac":
            write(after("-d") / "A.class")
        elif program == "d8":
            write(after("--output") / "classes.dex", "dex")
        elif program == "aapt2" and command[1] == "compile":
            write(after("-o"), "resources")
        elif program == "aapt2":
            assets = after("-A")
            self.manifest_text = after("--manifest").read_text(encoding="utf-8")
            with zipfile.ZipFile(after("-o"), "w") as archive:
                for file in sorted(path for path in assets.rglob("*") if path.is_file()):
                    archive.write(file, f"assets/{file.relative_to(assets).as_posix()}")
        elif program == "llvm-strip":
            shutil.copyfile(command[-1], after("-o"))
        elif program in ("zipalign", "apksigner"):
            source = Path(command[-1])
            target = after("--out") if program == "apksigner" else source
            if program == "zipalign":
                source, target = Path(command[-2]), Path(command[-1])
            shutil.copyfile(source, target)
            with zipfile.ZipFile(target) as archive:
                self.apk_files = {name: archive.read(name) for name in archive.namelist()}
        return subprocess.CompletedProcess(command, 0, "", "")

    def export(self, project: Path, *more: str, system: str = "Darwin", config: str = "release") -> int:
        arguments = ["build", "--project", str(project), "--config", config, "--platform", "android", *more]
        return export.main(arguments, runner=self.runner, tool_runner=self.tool, system=system)

    def programs(self) -> list[str]:
        return [Path(command[0]).name for command in self.commands]


@pytest.fixture
def phone(tmp_path, monkeypatch) -> Phone:
    return Phone(tmp_path, monkeypatch)


def shader_project(root: Path) -> Path:
    project = make_project(root / "data", name="My Game")
    write(project / "config" / "shaders" / "Own.shader")
    write(project / "config" / "shaders" / "Own.slang")
    return project.resolve()


def lines_of(capsys) -> list[str]:
    return capsys.readouterr().out.splitlines()


def test_a_project_folder_becomes_an_apk_signed_with_the_persons_key(tmp_path, capsys, phone):
    project = shader_project(tmp_path)
    write(project / "android" / "app.json", '{"package": "org.me.game", "versionCode": 7, "versionName": "7.0", "orientation": "portrait"}')
    write(project / "permissions.json", '{"android": {"permissions": [{"name": "android.permission.VIBRATE"}]}}')
    before = tree(project)

    code = phone.export(project)

    out = project / "dist" / "My Game-android-release"
    output = lines_of(capsys)
    assert code == 0, output
    assert output[-1] == f"== export ok: {out}"
    assert [line for line in output if line.startswith("== step")] == ["== step 1/3: configure", "== step 2/3: build", "== step 3/3: package"]
    assert phone.programs() == ["cmake", "cmake", PLAYER, "cmake", "cmake", "keytool", "java", "javac", "d8", "aapt2", "aapt2",
                                "llvm-strip", "zipalign", "apksigner"]
    build_dir = str(phone.build_dir())
    assert phone.commands[0] == ["cmake", "--preset", "macos-release"]
    assert phone.commands[1][-1] == "BagiPlayerCook"
    assert phone.commands[3] == ["cmake", "--preset", "android-release", "-B", build_dir, "-DENGINE_BUILD_TESTS=OFF"]
    assert phone.commands[4] == ["cmake", "--build", build_dir, "--target", PLAYER]
    assert phone.commands[-1][2:6] == ["--key", str(phone.keys / "key.pk8"), "--cert", str(phone.keys / "cert.pem")]
    assert 'package="org.me.game" turn="sensorPortrait"' in phone.manifest_text and "VIBRATE" in phone.manifest_text
    link = next(command for command in phone.commands if command[1] == "link")
    assert link[link.index("--version-code") + 1] == "7" and link[link.index("--version-name") + 1] == "7.0"
    assert "--debug-mode" not in link
    assert "assets/bagi/content/app/project.xml" in phone.apk_files
    assert phone.apk_files["assets/bagi/content/engine/config/shaders/Lit.shaderbin"] == b"engine"
    assert phone.apk_files["assets/bagi/content/app/config/shaders/Own.shaderbin"] == b"project"
    assert not [name for name in phone.apk_files if name.endswith(".slang")]
    assert sorted(file.name for file in out.iterdir()) == ["My Game.apk", "bagi-package.txt"]
    assert (out / "bagi-package.txt").read_text(encoding="utf-8") == "My Game.apk\n"
    assert str(out / "My Game.apk") in next(line for line in output if line.startswith("apk: "))
    assert {name: data for name, data in tree(project).items() if not name.startswith("dist")} == before


def test_a_project_no_finger_can_play_is_warned_of_before_the_build_and_still_exported(tmp_path, capsys, phone):
    project = shader_project(tmp_path)
    write(project / "assets" / "scripts" / "walk.luau", 'local side = input:axis("MoveX")')

    code = phone.export(project)

    output = lines_of(capsys)
    assert code == 0, output
    warning = next(line for line in output if line.startswith("warning:") and "MoveX" in line)
    assert output.index(warning) < output.index("== step 2/3: build")


def test_a_debug_apk_is_debuggable_and_keeps_the_key_and_every_setting_has_a_default(tmp_path, capsys, phone):
    project = shader_project(tmp_path)

    first = phone.export(project, system="Windows")
    phone.commands.clear()
    second = phone.export(project, system="Windows", config="debug")

    assert (first, second) == (0, 0), lines_of(capsys)
    assert "keytool" not in phone.programs()
    link = next(command for command in phone.commands if command[1:2] == ["link"])
    assert "--debug-mode" in link
    assert phone.commands[0] == ["cmake", "--preset", "windows-clang-release"]
    assert phone.commands[3][:3] == ["cmake", "--preset", "android-debug"]
    assert 'package="dev.bagiengine.mygame" turn="sensorLandscape"' in phone.manifest_text
    assert (project / "dist" / "My Game-android-debug" / "My Game.apk").is_file()


def test_a_dry_run_names_the_commands_and_writes_nothing_not_even_a_key(tmp_path, capsys, phone, monkeypatch):
    def no_tools():
        raise AssertionError("a dry run looks for no tool")

    monkeypatch.setattr(android_project, "find_tools", no_tools)
    project = shader_project(tmp_path)
    before = (tree(project), tree(phone.engine))

    code = phone.export(project, "--dry-run")

    output = lines_of(capsys)
    assert code == 0, output
    assert not phone.commands and not phone.keys.exists()
    assert (tree(project), tree(phone.engine)) == before
    assert f"$ cmake --preset android-release -B {phone.build_dir()} -DENGINE_BUILD_TESTS=OFF" in output
    apk = project / "dist" / "My Game-android-release" / "My Game.apk"
    assert f"would pack BagiPlayer and the project into {apk}, signed with the key in {phone.keys}" in output


@pytest.mark.parametrize("more, system, reason", [
    (("--target", "Game"), "Darwin", "apk_target.py"),
    ((), "Linux", "macOS or Windows"),
    (("--exclude-scene", "Menu"), "Darwin", "--exclude-scene"),
    (("--shader-dir", "cooked"), "Darwin", "--shader-dir"),
])
def test_what_no_apk_can_be_made_of_is_refused_before_any_command(tmp_path, capsys, phone, more, system, reason):
    project = shader_project(tmp_path)

    code = phone.export(project, *more, system=system)

    assert code == 1 and reason in lines_of(capsys)[-1]
    assert not phone.commands and not (project / "dist").exists()


def test_an_executable_is_refused(capsys, phone, tmp_path):
    code = export.main(["build", "--exe", str(tmp_path / "Game"), "--config", "release", "--platform", "android"],
                       runner=phone.runner, tool_runner=phone.tool, system="Darwin")

    assert code == 1 and "apk_target.py" in lines_of(capsys)[-1]
    assert not phone.commands


@pytest.mark.parametrize("more", [("--app",), ("--app", "--play"), ("--play",)])
def test_an_apk_takes_no_app_options(tmp_path, phone, more):
    with pytest.raises(SystemExit) as usage:
        phone.export(shader_project(tmp_path), *more)

    assert usage.value.code == 2 and not phone.commands


@pytest.mark.parametrize("breaks, reason", [
    (lambda phone, project, monkeypatch: write(project / "android" / "app.json", '{"icon": 1}'), "app.json"),
    (lambda phone, project, monkeypatch: write(project / "permissions.json",
                                               '{"android": {"permissions": [{"name": "android.permission.INTERNET"}]}}'),
     "already declared"),
    (lambda phone, project, monkeypatch: write(phone.keys / "key.pk8"), "no cert.pem"),
    (lambda phone, project, monkeypatch: monkeypatch.setenv("BAGI_ANDROID_KEY_DIR", str(project / "keys")), "cannot lie in the project"),
])
def test_wrong_settings_and_keys_are_refused_before_any_command(tmp_path, capsys, phone, monkeypatch, breaks, reason):
    project = shader_project(tmp_path)
    breaks(phone, project, monkeypatch)

    code = phone.export(project)

    assert code == 1 and reason in lines_of(capsys)[-1]
    assert not phone.commands


@pytest.mark.parametrize("removed", range(3), ids=["out", "partial", "previous"])
def test_a_key_folder_in_the_output_is_refused_and_kept(tmp_path, capsys, phone, monkeypatch, removed):
    project = shader_project(tmp_path)
    out = tmp_path / "apk"
    package = package_desktop.replaced_folders(out.resolve())[removed]
    write(package / "bagi-package.txt", "My Game.apk\n")
    write(package / "keys" / "key.pk8", "key")
    write(package / "keys" / "cert.pem", "certificate")
    monkeypatch.setenv("BAGI_ANDROID_KEY_DIR", str(package / "keys"))
    before = tree(package)

    code = phone.export(project, "--out", str(out))

    assert code == 1 and "cannot lie in the output folder" in lines_of(capsys)[-1]
    assert not phone.commands
    assert tree(package) == before


def test_a_missing_sdk_fails_before_any_command_and_names_what_to_install(tmp_path, capsys, phone, monkeypatch):
    def no_sdk(_explicit):
        raise android_apk.MissingTool("no Android SDK: set ANDROID_HOME")

    monkeypatch.setattr(android_project, "find_tools", ORIGINAL_FIND_TOOLS)
    monkeypatch.setattr(android_apk, "find_tools", no_sdk)

    code = phone.export(shader_project(tmp_path))

    output = capsys.readouterr()
    assert code == 1 and not phone.commands and not phone.keys.exists()
    assert "Android SDK, its NDK and a JDK" in output.out.splitlines()[-1] and "ANDROID_HOME" in output.out.splitlines()[-1]
    assert "Traceback" not in output.err


def test_a_missing_ndk_is_named(tmp_path, monkeypatch):
    for name in android_project.NDK_VARIABLES:
        monkeypatch.delenv(name, raising=False)
    tools = android_apk.Tools(sdk=tmp_path / "sdk", build_tools=tmp_path, android_jar=tmp_path, javac="javac", keytool="keytool")
    monkeypatch.setattr(android_apk, "find_tools", lambda _explicit: tools)
    monkeypatch.setattr(android_apk, "find_java_tool", lambda name: name)

    with pytest.raises(android_apk.MissingTool, match="no NDK"):
        android_project.find_tools()

    write(tmp_path / "sdk" / "ndk" / "30.0" / "build" / "cmake" / "android.toolchain.cmake")
    assert android_project.find_tools() == (tools, "java")


@pytest.mark.parametrize("fail", ["--build", "apksigner"])
def test_a_failed_step_keeps_the_old_package(tmp_path, capsys, phone, fail):
    project = shader_project(tmp_path)
    out = project / "dist" / "My Game-android-release"
    write(out / "bagi-package.txt", "My Game.apk\n")
    write(out / "My Game.apk", "old")
    before = tree(project / "dist")
    phone.fail = fail

    code = phone.export(project)

    assert code == 1, lines_of(capsys)
    assert tree(project / "dist") == before


def cook_of_three_layers(root: Path) -> tuple[Path, Path, Path]:
    """(staged copy, cook, engine) of a project with a shader of its own, the player's layer between the engine's and its."""
    staged, cooked, engine = root / "staged", root / "cooked", root / "engine"
    write(staged / "config" / "shaders" / "Own.shader")
    write(engine / "config" / "shaders" / "Lit.slang")
    write(cooked / "layer0" / "config" / "shaders" / "Lit.shaderbin", "engine")
    write(cooked / "layer1" / "config" / "shaders" / "Player.shaderbin", "player")
    write(cooked / "layer2" / "config" / "shaders" / "Own.shaderbin", "own")
    write(cooked / "layer2" / "config" / "shaders" / "Lit.shaderbin", "of the project")
    return staged, cooked, engine


def composed(folder: Path) -> dict[str, str]:
    return {path.relative_to(folder).as_posix(): path.read_text(encoding="utf-8") for path in folder.rglob("*.shaderbin")}


def test_the_apk_takes_the_engines_shaders_and_the_projects_own(tmp_path):
    staged, cooked, engine = cook_of_three_layers(tmp_path)

    out = android_project.compose_shaders(staged, cooked, engine, tmp_path / "out")

    assert composed(out) == {"layer0/config/shaders/Lit.shaderbin": "engine", "layer1/config/shaders/Own.shaderbin": "own"}


def test_a_source_that_replaces_one_of_the_engines_takes_every_layer_as_the_engines(tmp_path):
    staged, cooked, engine = cook_of_three_layers(tmp_path)
    write(staged / "config" / "shaders" / "Lit.slang")

    out = android_project.compose_shaders(staged, cooked, engine, tmp_path / "out")

    assert composed(out) == {"layer0/config/shaders/Lit.shaderbin": "of the project", "layer0/config/shaders/Own.shaderbin": "own",
                             "layer0/config/shaders/Player.shaderbin": "player", "layer1/config/shaders/Own.shaderbin": "own"}


def test_run_says_an_apk_goes_to_a_phone(tmp_path, capsys):
    write(tmp_path / "package" / "bagi-package.txt", "My Game.apk\n")
    write(tmp_path / "package" / "My Game.apk")

    code = export.main(["run", "--dir", str(tmp_path / "package")])

    last = lines_of(capsys)[-1]
    assert code == 1 and "adb install -r" in last and "My Game.apk" in last


def test_a_tool_is_run_for_what_it_says(tmp_path):
    result = export.run_captured([sys.executable, "-c", "import sys; print('said'); sys.exit('and failed')"], dict(os.environ), export.Cancel())

    assert result.returncode == 1 and result.stdout.strip() == "said" and result.stderr.strip() == "and failed"


def test_a_cancel_stops_the_running_tool(tmp_path):
    cancel = export.Cancel()
    timer = threading.Timer(0.5, cancel.request)
    timer.start()
    try:
        with pytest.raises(export.Cancelled):
            export.run_captured([sys.executable, "-c", "import time; time.sleep(600)"], dict(os.environ), cancel)
    finally:
        timer.cancel()
