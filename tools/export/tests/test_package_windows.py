"""The Windows package of the editor: the folder and its zip, the imports it refuses, the command that makes and starts it.
The cook and the reader of the imports are stood in for, so these run on any host."""

import json
import zipfile
from pathlib import Path

import pytest

from export_support import TARGET, FakeGame, commit, keep_changelog, tree, write

import export
import package_windows
import scenes
from package_desktop import PackageError

VERSION = "1.2.3"
ZIP = f"BagiEngine-{VERSION}-windows-x64.zip"


class WindowsGame(FakeGame):
    """A FakeGame built for Windows: the executable is an .exe, the one library is the Vulkan loader; with the engine's version header
    and the game's templates."""

    def __init__(self, root: Path, preset: str = "preset", version: str | None = None, target: str = TARGET):
        super().__init__(root, preset, version, target)
        self.executable = self.executable.rename(self.executable.with_name(f"{target}.exe"))
        self.library = self.library.rename(self.library.with_name("vulkan-1.dll"))
        # Through the data: a path of a Windows host has backslashes in the JSON text
        data = json.loads(self.manifest.read_text(encoding="utf-8"))
        data["executable"] = str(self.executable)
        data["libraries"] = [{"source": str(self.library), "name": "vulkan-1.dll"}]
        self.manifest.write_text(json.dumps(data), encoding="utf-8")
        header = "".join(f"#define BE_ENGINE_VERSION_{name} {number}\n" for name, number in zip(("MAJOR", "MINOR", "PATCH"), (1, 2, 3)))
        write(self.engine_root / "src/Modules/BECore/Utils/EngineVersion.h", header)
        write(self.app_root / "templates" / "empty" / "project.xml")
        write(self.app_root / "templates" / "empty" / ".secret")
        write(self.engine_root / "config" / "shaders" / "Draw.shader")


class FakeCook:
    """The cook of the packaged executable: remembers what ran and whether the platform layer was there."""

    def __init__(self, code: int = 0):
        self.code = code
        self.calls = []
        self.had_platform = None

    def __call__(self, command, cwd):
        self.calls.append(command)
        self.had_platform = (Path(command[0]).parent / "content" / "platform").exists()
        output = Path(next(argument for argument in command if argument.startswith("--cook=")).removeprefix("--cook="))
        for layer in range(2):
            write(output / f"layer{layer}" / "config" / "App.bin", f"cooked {layer}")
            write(output / f"layer{layer}" / "config" / "shaders" / f"Layer{layer}.shaderbin", f"shader {layer}")
        return self.code


def imports_of(**per_binary: list[str]):
    """A reader that says `KERNEL32.dll` of every binary and, of the one named by its stem, the names given."""
    def read(file: Path) -> list[str]:
        return ["KERNEL32.dll", *per_binary.get(file.stem.replace("-", "_"), [])]
    return read


def make(game, out: Path, *, cook=None, imports=None, **extra) -> Path:
    return package_windows.package(game.manifest, out, project_dir=game.project, runner=cook or FakeCook(),
                                   imports=imports or imports_of(BagiEngine=["vulkan-1.dll"]), **extra)


def files_of(folder: Path) -> set[str]:
    return {name for name, data in tree(folder).items() if data is not None}


FILES = {
    "BagiEngine.exe", "vulkan-1.dll", "bagi-package.txt", "THIRD_PARTY_NOTICES.txt",
    "content/engine/config/App.xml", "content/engine/config/shaders/Draw.shader",
    "content/engine/config/shaders/Layer0.shaderbin", "content/engine/assets/art/engine.png",
    "content/app/config/App.xml", "content/app/config/shaders/Layer1.shaderbin",
    "content/app/assets/art/game.png", "content/app/templates/empty/project.xml",
    "content/platform/config/ApplicationConfig.xml",
}


def test_the_package_is_a_folder_and_its_zip(tmp_path):
    out = make(WindowsGame(tmp_path), tmp_path / "out")

    assert files_of(out) == {"bagi-package.txt", ZIP, *(f"BagiEngine/{name}" for name in FILES)}
    assert (out / "bagi-package.txt").read_text(encoding="utf-8") == "BagiEngine/BagiEngine.exe\n"
    # The second line is what makes the program keep its writes out of the folder
    assert (out / "BagiEngine" / "bagi-package.txt").read_text(encoding="utf-8") == "BagiEngine.exe\neditor\n"
    with zipfile.ZipFile(out / ZIP) as packed:
        names = packed.namelist()
        assert names == sorted(f"BagiEngine/{name}" for name in FILES)
        assert all(packed.read(name) == (out / name).read_bytes() for name in names)


def test_the_editors_zip_of_an_app_with_a_changelog_has_its_version(tmp_path):
    game = WindowsGame(tmp_path)
    keep_changelog(game.app_root)

    out = make(game, tmp_path / "out")

    changelog_files = {"BagiEngine/content/app/CHANGELOG.md", "BagiEngine/content/app/changelog/version.txt"}
    assert files_of(out) == {"bagi-package.txt", "BagiEngine-4.5.6-windows-x64.zip", *(f"BagiEngine/{name}" for name in FILES),
                             *changelog_files}


def test_the_cook_runs_without_the_platform_layer(tmp_path):
    cook = FakeCook()

    make(WindowsGame(tmp_path), tmp_path / "out", cook=cook)

    assert [Path(command[0]).name for command in cook.calls] == ["BagiEngine.exe"]
    assert cook.had_platform is False


def test_a_release_address_is_written_into_the_platform_layer(tmp_path):
    game = WindowsGame(tmp_path)
    roots = []
    out = make(game, tmp_path / "out", release_url="https://example.com/latest.json?a=1&b=2",
               build_number=lambda root: roots.append(root) or 42)

    config = out / "BagiEngine" / "content" / "platform" / "config" / "ReleaseConfig.xml"
    assert '<root url="https://example.com/latest.json?a=1&amp;b=2" build="42"/>' in config.read_text(encoding="utf-8")
    assert roots == [game.engine_root]


def test_the_editors_build_counts_the_app_repository_as_the_macos_package_does(tmp_path):
    game = WindowsGame(tmp_path)
    commit(game.engine_root, 2)
    commit(game.app_root, 3)

    out = make(game, tmp_path / "out", release_url="https://example.com/latest.json")

    config = out / "BagiEngine" / "content" / "platform" / "config" / "ReleaseConfig.xml"
    assert scenes.root_attributes(config.read_bytes())["build"] == "5"


@pytest.mark.parametrize("name", [
    "VCRUNTIME140.dll", "vcruntime140_1.dll", "MSVCP140.dll", "msvcr120.dll", "concrt140.dll", "vccorlib140.dll", "vcomp140.dll",
    "ucrtbased.dll", "clang_rt.asan_dynamic-x86_64.dll", "libc++.dll", "libunwind.dll", "libgcc_s_seh-1.dll", "libstdc++-6.dll",
    "libwinpthread-1.dll",
])
@pytest.mark.parametrize("binary", ["BagiEngine", "vulkan_1"])
def test_a_compiler_runtime_is_refused_and_the_old_package_stays(tmp_path, binary, name):
    game = WindowsGame(tmp_path)
    out = make(game, tmp_path / "out")
    before = tree(tmp_path)

    with pytest.raises(PackageError, match="compiler runtime") as refused:
        make(game, out, imports=imports_of(**{binary: [name]}))

    assert name in str(refused.value) and binary.replace("_", "-") in str(refused.value)
    assert tree(tmp_path) == before


def test_the_libraries_of_windows_pass(tmp_path):
    system = ["msvcrt.dll", "msvcp_win.dll", "ucrtbase.dll", "api-ms-win-crt-runtime-l1-1-0.dll", "USER32.dll", "bcrypt.dll"]

    make(WindowsGame(tmp_path), tmp_path / "out", imports=imports_of(BagiEngine=system))


@pytest.mark.parametrize("name", ["Loose.dll", "VULKAN-1.DLL"])
def test_a_library_the_package_does_not_ship_is_refused(tmp_path, name):
    game = WindowsGame(tmp_path)
    write(game.executable.with_name("loose.dll"))
    if name != "Loose.dll":
        # The build copied no loader: the program still needs one, which is no part of Windows
        manifest = game.manifest.read_text(encoding="utf-8")
        game.manifest.write_text(manifest[:manifest.index('"libraries"')] + '"libraries": []}', encoding="utf-8")
        game.library.unlink()
    before = tree(tmp_path)

    with pytest.raises(PackageError, match=f"{name}, which is no part of Windows"):
        make(game, tmp_path / "out", imports=imports_of(BagiEngine=[name]))

    assert tree(tmp_path) == before


def test_a_shipped_library_is_found_whatever_the_case_of_the_import(tmp_path):
    make(WindowsGame(tmp_path), tmp_path / "out", imports=imports_of(BagiEngine=["VULKAN-1.DLL"]))


def test_a_failed_cook_keeps_the_previous_package(tmp_path):
    game = WindowsGame(tmp_path)
    out = make(game, tmp_path / "out")
    write(game.app_root / "config" / "New.xml")
    before = tree(tmp_path)

    with pytest.raises(PackageError, match="cook failed"):
        make(game, out, cook=FakeCook(code=1))

    assert tree(tmp_path) == before


def test_the_command_builds_and_packages_the_folder(tmp_path, capsys):
    game = WindowsGame(tmp_path, preset="windows-clang-release-app")
    cook = FakeCook()

    def runner(command, cwd, env, cancel):
        # The configure and the build are stood in for by the fake game, whose manifest is already there
        return 0 if command[0] == "cmake" else cook(command, cwd)

    code = export.main(["build", "--project", str(game.project), "--target", TARGET, "--config", "release", "--app"],
                       runner=runner, system="Windows", imports=imports_of())

    out = game.project.resolve() / "dist" / f"{TARGET}-app"
    assert code == 0
    assert capsys.readouterr().out.strip().splitlines()[-1] == f"== export ok: {out}"
    assert files_of(out) == {"bagi-package.txt", ZIP, *(f"BagiEngine/{name}" for name in FILES)}


@pytest.mark.parametrize("config, preset", [("release", "windows-clang-release"), ("debug", "windows-clang-debug")])
def test_a_dry_run_shows_the_static_build_with_the_editor(tmp_path, capsys, config, preset):
    code = export.main(["build", "--project", str(tmp_path), "--target", TARGET, "--config", config, "--app", "--dry-run"],
                       system="Windows")

    output = capsys.readouterr().out
    assert code == 0
    assert f"cmake --preset {preset} -B " in output
    assert f"{preset}-app" in output
    for definition in ("-DBE_WITH_EDITOR=ON", "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded", "-DENGINE_STATIC_SDL=ON",
                       "-DSDLIMAGE_DEPS_SHARED=OFF", "-DSDLIMAGE_WEBP_SHARED=OFF", "-DSDLIMAGE_TIF_SHARED=OFF"):
        assert definition in output
    assert "CMAKE_OSX" not in output
    assert str(Path("dist") / f"{TARGET}-app" / "BagiEngine") in output
    assert list(tmp_path.iterdir()) == []


# An app's own app: its folder and zip are named after the target, the content has no templates and the config starts the app
APP_CONFIG = """<?xml version="1.0"?>
<root type="SDL3ApplicationFabric" renderer="Own" path="config/GameWindow.xml">
  <clearColor r="1" g="2" b="3" a="255" />
</root>
"""
PLAY_ZIP = f"{TARGET}-windows-x64.zip"
PLAY_FILES = {
    f"{TARGET}.exe", "vulkan-1.dll", "bagi-package.txt", "THIRD_PARTY_NOTICES.txt",
    "content/engine/config/App.bin", "content/engine/config/shaders/Layer0.shaderbin", "content/engine/assets/art/engine.png",
    "content/app/config/App.bin", "content/app/config/shaders/Layer1.shaderbin", "content/app/assets/art/game.png",
    "content/platform/config/ApplicationConfig.xml",
}


def make_play(tmp_path, **extra) -> tuple[WindowsGame, Path]:
    game = WindowsGame(tmp_path)
    write(game.app_root / "config" / "ApplicationConfig.xml", APP_CONFIG)
    return game, make(game, tmp_path / "out", play=True, imports=imports_of(**{TARGET: ["vulkan-1.dll"]}), **extra)


def test_an_app_package_is_a_folder_named_after_the_target_and_its_zip(tmp_path):
    _, out = make_play(tmp_path, release=True)

    assert files_of(out) == {"bagi-package.txt", PLAY_ZIP, *(f"{TARGET}/{name}" for name in PLAY_FILES)}
    assert (out / "bagi-package.txt").read_text(encoding="utf-8") == f"{TARGET}/{TARGET}.exe\n"
    # `app`, not `editor`: the writes go to a folder of the app's own
    assert (out / TARGET / "bagi-package.txt").read_text(encoding="utf-8") == f"{TARGET}.exe\napp\n"
    with zipfile.ZipFile(out / PLAY_ZIP) as packed:
        assert packed.namelist() == sorted(f"{TARGET}/{name}" for name in PLAY_FILES)


def test_a_debug_app_package_ships_the_xml_and_the_cooked_shaders(tmp_path):
    _, out = make_play(tmp_path)

    assert {name for name in files_of(out / TARGET) if name.startswith("content/") and "platform" not in name} == {
        "content/engine/config/App.xml", "content/engine/config/shaders/Draw.shader", "content/engine/config/shaders/Layer0.shaderbin",
        "content/engine/assets/art/engine.png", "content/app/config/App.xml", "content/app/config/ApplicationConfig.xml",
        "content/app/config/shaders/Layer1.shaderbin", "content/app/assets/art/game.png"}


def test_a_debug_app_package_keeps_its_writes_in_its_folder(tmp_path):
    _, out = make_play(tmp_path)

    assert (out / TARGET / "bagi-package.txt").read_text(encoding="utf-8").splitlines() == [f"{TARGET}.exe"]


def test_an_app_package_draws_over_vulkan_and_starts_the_app_with_the_rest_of_its_own_config(tmp_path):
    _, out = make_play(tmp_path, release=True)

    text = (out / TARGET / "content/platform/config/ApplicationConfig.xml").read_text(encoding="utf-8")

    assert scenes.root_attributes(text.encode()) == {
        "type": "SDL3ApplicationFabric", "renderer": "VulkanRendererBackend", "fallbackRenderer": "SDLRendererBackend",
        "path": "config/GameWindow.xml", "mode": "Play"}
    assert '<clearColor r="1" g="2" b="3" a="255" />' in text


def test_an_app_package_takes_the_engines_config_when_the_app_has_none(tmp_path):
    game = WindowsGame(tmp_path)
    write(game.engine_root / "config" / "ApplicationConfig.xml", '<root type="Fabric" renderer="Own" path="config/Engine.xml"/>')

    out = make(game, tmp_path / "out", play=True, imports=imports_of(**{TARGET: ["vulkan-1.dll"]}))

    root = scenes.root_attributes((out / TARGET / "content/platform/config/ApplicationConfig.xml").read_bytes())
    assert root["path"] == "config/Engine.xml" and root["mode"] == "Play"


def test_an_app_without_an_application_config_is_refused_before_anything_is_written(tmp_path):
    with pytest.raises(PackageError, match="ApplicationConfig.xml"):
        make(WindowsGame(tmp_path), tmp_path / "out", play=True)

    assert not (tmp_path / "out").exists()


def test_the_cook_of_an_app_package_runs_without_the_platform_layer(tmp_path):
    cook = FakeCook()

    make_play(tmp_path, release=True, cook=cook)

    assert [Path(command[0]).name for command in cook.calls] == [f"{TARGET}.exe"]
    assert cook.had_platform is False


def test_a_compiler_runtime_is_refused_in_an_app_package_too(tmp_path):
    game = WindowsGame(tmp_path)
    write(game.app_root / "config" / "ApplicationConfig.xml", APP_CONFIG)

    with pytest.raises(PackageError, match="compiler runtime"):
        make(game, tmp_path / "out", play=True, imports=imports_of(**{TARGET: ["vcruntime140.dll"]}))

    assert not (tmp_path / "out").exists()


def test_a_failed_cook_keeps_the_previous_app_package(tmp_path):
    game, out = make_play(tmp_path, release=True)
    write(game.app_root / "config" / "New.xml")
    before = tree(tmp_path)

    with pytest.raises(PackageError, match="cook failed"):
        make(game, out, play=True, release=True, cook=FakeCook(code=1), imports=imports_of(**{TARGET: ["vulkan-1.dll"]}))

    assert tree(tmp_path) == before


def test_an_app_package_asks_for_no_newer_release(tmp_path):
    with pytest.raises(PackageError, match="release-url"):
        make(WindowsGame(tmp_path), tmp_path / "out", play=True, release_url="https://example.com/latest.json")


def run_play_export(game, *extra, system="Windows"):
    cook = FakeCook()

    def runner(command, cwd, env, cancel):
        # The configure and the build are stood in for by the fake game, whose manifest is already there
        return 0 if command[0] == "cmake" else cook(command, cwd)

    return export.main(["build", "--project", str(game.project), "--target", TARGET, "--config", "release", "--app", "--play", *extra],
                       runner=runner, system=system, imports=imports_of(**{TARGET: ["vulkan-1.dll"]}))


def test_the_command_packages_the_app_from_the_build_folder_of_its_own(tmp_path, capsys):
    game = WindowsGame(tmp_path, preset="windows-clang-release-play-app")
    write(game.app_root / "config" / "ApplicationConfig.xml", APP_CONFIG)

    code = run_play_export(game)

    out = game.project.resolve() / "dist" / f"{TARGET}-app"
    assert code == 0
    assert capsys.readouterr().out.strip().splitlines()[-1] == f"== export ok: {out}"
    assert files_of(out) == {"bagi-package.txt", PLAY_ZIP, *(f"{TARGET}/{name}" for name in PLAY_FILES)}


@pytest.mark.parametrize("config, preset", [("release", "windows-clang-release"), ("debug", "windows-clang-debug")])
def test_a_dry_run_shows_the_static_build_without_the_editor(tmp_path, capsys, config, preset):
    code = export.main(["build", "--project", str(tmp_path), "--target", TARGET, "--config", config, "--app", "--play", "--dry-run"],
                       system="Windows")

    output = capsys.readouterr().out
    assert code == 0
    # The editor's folder holds BE_WITH_EDITOR=ON in its cache
    assert f"cmake --preset {preset} -B {tmp_path.resolve() / 'build' / 'export' / f'{preset}-play-app'} " in output
    assert "-DBE_WITH_EDITOR" not in output
    for definition in ("-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded", "-DENGINE_STATIC_SDL=ON", "-DENGINE_BUILD_TESTS=OFF"):
        assert definition in output
    assert f"would package {TARGET} into {tmp_path.resolve() / 'dist' / f'{TARGET}-app' / TARGET} and its zip" in output
    assert list(tmp_path.iterdir()) == []


@pytest.mark.parametrize("extra", [["--zip-name", "Own.zip"], ["--require-identity"]])
def test_the_macos_options_stay_refused_on_windows(tmp_path, capsys, extra):
    code = export.main(["build", "--project", str(tmp_path), "--target", TARGET, "--config", "release", "--app", "--play", "--dry-run",
                        *extra], system="Windows")

    assert code == 1
    assert capsys.readouterr().out.strip().splitlines()[-1].startswith("== export failed: ")


def test_chat_stays_the_editors_option(tmp_path):
    with pytest.raises(SystemExit) as refused:
        export.parse_arguments(["build", "--project", str(tmp_path), "--target", TARGET, "--config", "release", "--app", "--play", "--chat"])

    assert refused.value.code == 2


@pytest.mark.parametrize("name", [f"{TARGET}/{TARGET}.exe", f"{TARGET}/{TARGET}"])
def test_run_starts_an_app_package_as_its_own_config_says(tmp_path, monkeypatch, name):
    executable = write(tmp_path / "package" / name)
    write(tmp_path / "package" / "bagi-package.txt", f"{name}\n")
    started = []
    monkeypatch.setattr(export.subprocess, "Popen", lambda command, **options: started.append(command))
    monkeypatch.setattr(export.subprocess, "DETACHED_PROCESS", 0, raising=False)
    monkeypatch.setattr(export.subprocess, "CREATE_NEW_PROCESS_GROUP", 0, raising=False)

    assert export.main(["run", "--dir", str(tmp_path / "package")]) == 0

    assert started == [[str(executable.resolve())]]


@pytest.mark.parametrize("name", ["../BagiEngine/BagiEngine.exe", "BagiEngine/Other.exe", "x/BagiEngine/BagiEngine.exe",
                                  "BagiEngine/BagiEngine.bat", "../../..exe", "./..exe", "..\\..\\..exe", "a\\b/a\\b", "/", "Game/", "C:/C:.exe"])
def test_only_the_executable_of_the_package_folder_counts(name):
    assert not package_windows.is_app_executable(name)


@pytest.mark.parametrize("name", ["BagiEngine/BagiEngine.exe", "BagiEngine/BagiEngine"])
def test_run_starts_the_editor_of_a_package_without_forcing_the_game(tmp_path, monkeypatch, name):
    executable = write(tmp_path / "package" / name)
    write(tmp_path / "package" / "bagi-package.txt", f"{name}\n")
    started = []
    monkeypatch.setattr(export.subprocess, "Popen", lambda command, **options: started.append(command))
    # The options of a detached start on Windows, which another system's subprocess does not name
    monkeypatch.setattr(export.subprocess, "DETACHED_PROCESS", 0, raising=False)
    monkeypatch.setattr(export.subprocess, "CREATE_NEW_PROCESS_GROUP", 0, raising=False)

    assert export.main(["run", "--dir", str(tmp_path / "package")]) == 0

    assert started == [[str(executable.resolve())]]


def test_the_editors_executable_counts(tmp_path):
    assert package_windows.is_app_executable("BagiEngine/BagiEngine.exe") and package_windows.is_app_executable("Game/Game")
