"""The macOS app of a game: the bundle's layout, its search paths, the order of sign and cook, and what the command line refuses.
The tools of the system are stood in for, so these run on any host."""

import os
import plistlib
from pathlib import Path

import pytest

from export_support import TARGET, FakeGame, tree, write

import export
import package_app
from package_desktop import PackageError

LIBRARY = "libfake.2.dylib"
VERSION = "1.2.3"
SYSTEM_LIBRARY = "/usr/lib/libSystem.B.dylib"
CHECKOUT_RPATH = "/Users/builder/checkout/build/lib"


class MacGame(FakeGame):
    """A FakeGame with the engine's version header and the game's templates."""

    def __init__(self, root: Path, preset: str = "preset"):
        super().__init__(root, preset)
        header = "".join(f"#define BE_ENGINE_VERSION_{name} {number}\n" for name, number in zip(("MAJOR", "MINOR", "PATCH"), (1, 2, 3)))
        write(self.engine_root / "src/Modules/BECore/Utils/EngineVersion.h", header)
        write(self.game_root / "templates" / "empty" / "project.xml")
        write(self.game_root / "templates" / "empty" / ".secret")
        write(self.engine_root / "config" / "shaders" / "Draw.shader")


class FakeTools:
    """install_name_tool, codesign, ditto and the cook: remembers each command and what the bundle held at that moment."""

    def __init__(self, layers: int = 2, fail: str = ""):
        self.layers = layers
        self.fail = fail
        self.calls = []
        self.had_platform_at_cook = None

    def __call__(self, command, cwd):
        self.calls.append(command)
        cook = next((argument for argument in command if argument.startswith("--cook=")), None)
        if cook:
            executable = Path(command[0])
            self.had_platform_at_cook = (executable.parents[1] / "Resources/content/platform").exists()
            output = Path(cook.removeprefix("--cook="))
            for layer in range(self.layers):
                write(output / f"layer{layer}" / "config" / "App.bin", f"cooked {layer}")
                write(output / f"layer{layer}" / "config" / "shaders" / f"Layer{layer}.shaderbin", f"shader {layer}")
        if command[0] == "ditto":
            write(Path(command[-1]), "zip")
        return 1 if self.fail and self.fail in command else 0

    def names(self) -> list[str]:
        return ["cook" if any(a.startswith("--cook=") for a in command) else " ".join(command[:2]) for command in self.calls]


class FakeOtool:
    """What otool says of a build's binaries: the executable searches beside itself and in the checkout."""

    def __init__(self, extra_dependency: str = "", rpaths=("@executable_path", CHECKOUT_RPATH)):
        self.extra_dependency = extra_dependency
        self.rpaths = rpaths

    def __call__(self, arguments):
        flag, binary = arguments
        name = Path(binary).name
        if flag == "-l":
            entries = self.rpaths if name == TARGET else (CHECKOUT_RPATH,)
            return "".join(f"Load command 1\n          cmd LC_RPATH\n      cmdsize 32\n         path {path} (offset 12)\n" for path in entries)
        dependencies = [SYSTEM_LIBRARY, f"@rpath/{LIBRARY}"]
        if name == TARGET and self.extra_dependency:
            dependencies.append(self.extra_dependency)
        return f"{binary}:\n" + "".join(f"\t{path} (compatibility version 1.0.0, current version 1.0.0)\n" for path in dependencies)


def make(game, out: Path, *, tools=None, otool=None, **extra) -> Path:
    return package_app.package(game.manifest, out, project_dir=game.project, runner=tools or FakeTools(), otool=otool or FakeOtool(), **extra)


def files_of(folder: Path) -> set[str]:
    return {name for name, data in tree(folder).items() if data is not None}


def test_the_package_is_a_bundle_and_its_zip(tmp_path):
    game = MacGame(tmp_path)

    out = make(game, tmp_path / "out")

    assert (out / "bagi-package.txt").read_text(encoding="utf-8") == f"BagiEngine.app/Contents/MacOS/{TARGET}\n"
    # The second line is what makes the program keep its writes out of the bundle
    assert (out / "BagiEngine.app/Contents/Resources/bagi-package.txt").read_text(encoding="utf-8") == f"{TARGET}\neditor\n"
    assert (out / f"BagiEngine-{VERSION}-macos-arm64.zip").is_file()
    assert files_of(out / "BagiEngine.app" / "Contents") == {
        "Info.plist", f"MacOS/{TARGET}", f"MacOS/{LIBRARY}",
        "Resources/bagi-package.txt", "Resources/THIRD_PARTY_NOTICES.txt",
        "Resources/content/engine/config/App.xml", "Resources/content/engine/config/shaders/Draw.shader",
        "Resources/content/engine/config/shaders/Layer0.shaderbin", "Resources/content/engine/assets/art/engine.png",
        "Resources/content/game/config/App.xml", "Resources/content/game/config/shaders/Layer1.shaderbin",
        "Resources/content/game/assets/art/game.png", "Resources/content/game/templates/empty/project.xml",
        "Resources/content/platform/config/ApplicationConfig.xml",
    }


def test_the_plist_names_the_program_the_version_and_the_oldest_system(tmp_path):
    out = make(MacGame(tmp_path), tmp_path / "out")

    plist = plistlib.loads((out / "BagiEngine.app" / "Contents" / "Info.plist").read_bytes())

    assert plist["CFBundleExecutable"] == TARGET
    assert plist["CFBundleIdentifier"] == "dev.bagiengine.editor"
    assert plist["CFBundleShortVersionString"] == VERSION
    assert plist["LSMinimumSystemVersion"] == "26.0"
    assert plist["NSHighResolutionCapable"] is True
    assert plist["NSDocumentsFolderUsageDescription"]


def test_search_paths_into_the_checkout_are_deleted_before_anything_is_signed(tmp_path):
    tools = FakeTools()

    make(MacGame(tmp_path), tmp_path / "out", tools=tools)

    deleted = [(command[2], Path(command[3]).name) for command in tools.calls if command[0] == "install_name_tool"]
    assert deleted == [(CHECKOUT_RPATH, LIBRARY), (CHECKOUT_RPATH, TARGET)]
    names = tools.names()
    assert max(i for i, name in enumerate(names) if name.startswith("install_name_tool")) < names.index("codesign --force")


def test_the_binaries_are_signed_before_the_cook_and_the_bundle_after_its_last_file(tmp_path):
    tools = FakeTools()

    make(MacGame(tmp_path), tmp_path / "out", tools=tools)

    names = [name for name in tools.names() if not name.startswith("install_name_tool")]
    assert names == ["codesign --force", "codesign --force", "cook", "codesign --force", "codesign --verify", "ditto -c"]
    signed = [Path(command[-1]).name for command in tools.calls if command[:2] == ["codesign", "--force"]]
    assert signed == [LIBRARY, TARGET, "BagiEngine.app"]
    assert tools.had_platform_at_cook is False


def test_a_release_address_is_written_as_the_config_the_editor_reads(tmp_path):
    out = make(MacGame(tmp_path), tmp_path / "out", release_url="https://example.com/latest.json?a=1&b=2")

    config = out / "BagiEngine.app/Contents/Resources/content/platform/config/ReleaseConfig.xml"
    assert '<root url="https://example.com/latest.json?a=1&amp;b=2"/>' in config.read_text(encoding="utf-8")


@pytest.mark.parametrize("dependency", ["/opt/homebrew/lib/libz.dylib", "@rpath/libmissing.dylib", "libloose.dylib"])
def test_a_library_the_bundle_would_lack_is_refused(tmp_path, dependency):
    game = MacGame(tmp_path)
    out = make(game, tmp_path / "out")
    before = tree(tmp_path)

    with pytest.raises(PackageError, match="neither a system library nor in the bundle"):
        make(game, out, otool=FakeOtool(extra_dependency=dependency))

    assert tree(tmp_path) == before


def test_an_executable_that_would_not_find_its_libraries_is_refused(tmp_path):
    with pytest.raises(PackageError, match="@executable_path"):
        make(MacGame(tmp_path), tmp_path / "out", otool=FakeOtool(rpaths=(CHECKOUT_RPATH,)))


@pytest.mark.parametrize("failing", ["--cook-verify", "--verify", "ditto"])
def test_a_failed_step_keeps_the_previous_package(tmp_path, failing):
    game = MacGame(tmp_path)
    out = make(game, tmp_path / "out")
    write(game.game_root / "config" / "New.xml")
    before = tree(tmp_path)

    with pytest.raises(PackageError):
        make(game, out, tools=FakeTools(fail=failing))

    assert tree(tmp_path) == before


def test_an_engine_root_without_a_version_is_refused_before_anything_is_written(tmp_path):
    game = MacGame(tmp_path)
    (game.engine_root / "src/Modules/BECore/Utils/EngineVersion.h").unlink()
    before = tree(tmp_path)

    with pytest.raises(PackageError, match="engine version"):
        make(game, tmp_path / "out")

    assert tree(tmp_path) == before


def last_line(capsys) -> str:
    return capsys.readouterr().out.strip().splitlines()[-1]


@pytest.mark.parametrize("extra", [
    ["--app", "--platform", "web"],
    ["--app", "--exclude-scene", "Menu"],
    ["--release-url", "https://example.com/latest.json"],
    ["--app", "--release-url", "http://example.com/latest.json"],
    ["--app", "--release-url", "https://example.com/a b"],
])
def test_a_command_line_that_makes_no_app_is_refused(extra):
    with pytest.raises(SystemExit) as refused:
        export.main(["build", "--project", ".", "--target", TARGET, "--config", "release", *extra])

    assert refused.value.code == 2


def test_an_app_is_made_on_macos_and_windows_only(tmp_path, capsys):
    code = export.main(["build", "--project", str(tmp_path), "--target", TARGET, "--config", "release", "--app", "--dry-run"],
                       system="Linux")

    assert code == 1
    assert last_line(capsys).startswith("== export failed: ")


@pytest.mark.parametrize("config, preset", [("release", "macos-release-editor"), ("debug", "macos-debug")])
def test_a_dry_run_shows_the_build_of_the_app(tmp_path, capsys, config, preset):
    code = export.main(["build", "--project", str(tmp_path), "--target", TARGET, "--config", config, "--app", "--dry-run"], system="Darwin")

    output = capsys.readouterr().out
    assert code == 0
    # A folder of the app's own, so what it defines does not reach the cache of a plain export
    assert f"cmake --preset {preset} -B {tmp_path.resolve() / 'build' / 'export' / f'{preset}-app'} " in output
    assert "-DCMAKE_OSX_DEPLOYMENT_TARGET=26.0" in output
    assert str(Path("dist") / f"{TARGET}-app" / "BagiEngine.app") in output


def test_the_command_builds_and_packages_the_app(tmp_path):
    game = MacGame(tmp_path, preset="preset-app")
    tools = FakeTools()

    def runner(command, cwd, env, cancel):
        # The configure and the build are stood in for by the fake game, whose manifest is already there
        return 0 if command[0] == "cmake" else tools(command, cwd)

    code = export.main(["build", "--project", str(game.project), "--target", TARGET, "--config", "release", "--app", "--preset", "preset"],
                       runner=runner, system="Darwin", otool=FakeOtool())

    assert code == 0
    assert (game.project / "dist" / f"{TARGET}-app" / "BagiEngine.app" / "Contents" / "MacOS" / TARGET).is_file()


@pytest.mark.skipif(os.name == "nt", reason="an app is started on macOS")
def test_run_starts_the_app_of_a_package_without_forcing_the_game(tmp_path, monkeypatch):
    executable = write(tmp_path / "package" / "BagiEngine.app" / "Contents" / "MacOS" / TARGET)
    write(tmp_path / "package" / "bagi-package.txt", f"BagiEngine.app/Contents/MacOS/{TARGET}\n")
    started = []
    monkeypatch.setattr(export.subprocess, "Popen", lambda command, **options: started.append(command))

    assert export.main(["run", "--dir", str(tmp_path / "package")]) == 0

    assert started == [[str(executable.resolve())]]


@pytest.mark.parametrize("name", ["../BagiEngine.app/Contents/MacOS/Game", "BagiEngine.app/Contents/MacOS/..",
                                  "x/BagiEngine.app/Contents/MacOS/Game", "/BagiEngine.app/Contents/MacOS/Game"])
def test_only_the_executable_of_a_bundle_in_the_package_counts_as_one(name):
    assert not package_app.is_bundle_executable(name)
