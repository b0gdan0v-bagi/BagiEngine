"""The macOS apps, the editor's and a game's: the bundle's layout, its search paths, the order of sign and cook, and what the command
line refuses. The tools of the system are stood in for, so these run on any host."""

import json
import os
import plistlib
import shlex
import zipfile
from pathlib import Path

import pytest

from export_support import TARGET, FakeGame, commit, keep_changelog, tree, write

import export
import package_app
import scenes
from package_desktop import PackageError

LIBRARY = "libfake.2.dylib"
VERSION = "1.2.3"
SYSTEM_LIBRARY = "/usr/lib/libSystem.B.dylib"
CHECKOUT_RPATH = "/Users/builder/checkout/build/lib"


class MacGame(FakeGame):
    """A FakeGame with the engine's version header and the game's templates."""

    def __init__(self, root: Path, preset: str = "preset", version: str | None = None, target: str = TARGET):
        super().__init__(root, preset, version, target)
        header = "".join(f"#define BE_ENGINE_VERSION_{name} {number}\n" for name, number in zip(("MAJOR", "MINOR", "PATCH"), (1, 2, 3)))
        write(self.engine_root / "src/Modules/BECore/Utils/EngineVersion.h", header)
        write(self.app_root / "templates" / "empty" / "project.xml")
        write(self.app_root / "templates" / "empty" / ".secret")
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

    def __init__(self, extra_dependency: str = "", rpaths=("@executable_path", CHECKOUT_RPATH), executable: str = TARGET):
        self.extra_dependency = extra_dependency
        self.rpaths = rpaths
        self.executable = executable

    def __call__(self, arguments):
        flag, binary = arguments
        name = Path(binary).name
        if flag == "-l":
            entries = self.rpaths if name == self.executable else (CHECKOUT_RPATH,)
            return "".join(f"Load command 1\n          cmd LC_RPATH\n      cmdsize 32\n         path {path} (offset 12)\n" for path in entries)
        dependencies = [SYSTEM_LIBRARY, f"@rpath/{LIBRARY}"]
        if name == self.executable and self.extra_dependency:
            dependencies.append(self.extra_dependency)
        return f"{binary}:\n" + "".join(f"\t{path} (compatibility version 1.0.0, current version 1.0.0)\n" for path in dependencies)


class FakeSecurity:
    """`security find-identity`: lists the given names as the keychain does a self-signed certificate that is not trusted."""

    def __init__(self, *names: str):
        self.names = names
        self.calls = []

    def __call__(self, arguments):
        self.calls.append(arguments)
        rows = "".join(f'  {number}) {"A" * 40} "{name}" (CSSMERR_TP_NOT_TRUSTED)\n' for number, name in enumerate(self.names, 1))
        return (f"Policy: Code Signing\n  Matching identities\n{rows}     {len(self.names)} identities found\n\n"
                "  Valid identities only\n     0 valid identities found\n")


@pytest.fixture(autouse=True)
def no_identity_variable(monkeypatch):
    monkeypatch.delenv(package_app.SIGNING_IDENTITY_VARIABLE, raising=False)


def make(built, out: Path, *, tools=None, otool=None, **extra) -> Path:
    return package_app.package(built.manifest, out, project_dir=built.project, runner=tools or FakeTools(), otool=otool or FakeOtool(), **extra)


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
        "Resources/bagi-package.txt", "Resources/THIRD_PARTY_NOTICES.txt", "Resources/AppIcon.icns",
        "Resources/content/engine/config/App.xml", "Resources/content/engine/config/shaders/Draw.shader",
        "Resources/content/engine/config/shaders/Layer0.shaderbin", "Resources/content/engine/assets/art/engine.png",
        "Resources/content/app/config/App.xml", "Resources/content/app/config/shaders/Layer1.shaderbin",
        "Resources/content/app/assets/art/game.png", "Resources/content/app/templates/empty/project.xml",
        "Resources/content/platform/config/ApplicationConfig.xml",
    }


def test_the_editors_app_carries_the_art_starters_and_no_script_of_the_pipeline(tmp_path):
    game = MacGame(tmp_path)
    for name in ("presets/sprite.json", "workflows/base.json", "workflows/base.inputs.json", "workflows/CLAUDE.md", "artgen_bridge.py"):
        write(game.engine_root / "tools" / "artgen" / name)

    out = make(game, tmp_path / "out")

    assert files_of(out / "BagiEngine.app/Contents/Resources/content/engine/tools") == {
        "artgen/presets/sprite.json", "artgen/workflows/base.json", "artgen/workflows/base.inputs.json"}


def test_an_editor_app_with_a_page_has_its_own_bundle_id():
    assert package_app.editor_bundle_id("BagiDemo") == "dev.bagi.demoeditor"
    assert package_app.editor_bundle_id("BagiPlayer") == "dev.bagi.editor"
    assert package_app.editor_bundle_id(TARGET) == "dev.bagiengine.editor"


def test_the_editor_app_takes_the_bundle_id_of_its_target(tmp_path, monkeypatch):
    monkeypatch.setitem(package_app.EDITOR_BUNDLE_IDS, TARGET, "dev.bagi.own")
    out = make(MacGame(tmp_path), tmp_path / "out")

    plist = plistlib.loads((out / "BagiEngine.app" / "Contents" / "Info.plist").read_bytes())

    assert plist["CFBundleIdentifier"] == "dev.bagi.own"


def test_the_plist_names_the_program_the_version_and_the_oldest_system(tmp_path):
    game = MacGame(tmp_path)
    roots = []
    out = make(game, tmp_path / "out", build_number=lambda root: roots.append(root) or 42)

    plist = plistlib.loads((out / "BagiEngine.app" / "Contents" / "Info.plist").read_bytes())

    assert plist["CFBundleExecutable"] == TARGET
    assert plist["CFBundleIdentifier"] == "dev.bagiengine.editor"
    assert plist["CFBundleShortVersionString"] == VERSION
    # The site orders the apps of a page by a whole number and refuses a dotted one
    assert plist["CFBundleVersion"] == "42"
    assert roots == [game.engine_root]
    assert plist["LSMinimumSystemVersion"] == "26.0"
    assert plist["NSHighResolutionCapable"] is True
    assert plist["NSDocumentsFolderUsageDescription"]
    assert plist["CFBundleIconFile"] == "AppIcon"


@pytest.mark.parametrize(("play", "archive"), [(False, "BagiEngine-4.5.6-macos-arm64.zip"), (True, f"{TARGET}-macos-arm64.zip")])
def test_an_app_with_a_changelog_shows_its_version_and_carries_it(tmp_path, play, archive):
    # The build's manifest may be older than the file
    game = make_game(tmp_path, version="0.0.9")
    keep_changelog(game.app_root)

    out = make(game, tmp_path / "out", play=play)

    bundle = out / (f"{TARGET}.app" if play else "BagiEngine.app") / "Contents"
    plist = plistlib.loads((bundle / "Info.plist").read_bytes())
    assert plist["CFBundleShortVersionString"] == "4.5.6"
    assert plist["BagiEngineVersion"] == VERSION
    assert (out / archive).is_file()
    packaged = bundle / "Resources" / "content" / "app"
    assert {name for name in files_of(packaged) if "change" in name.lower()} == {"CHANGELOG.md", "changelog/version.txt"}


@pytest.mark.parametrize("play", [False, True])
def test_an_app_without_a_changelog_has_no_second_version(tmp_path, play):
    game = make_game(tmp_path, version="2.0.0")
    write(game.app_root / "CHANGELOG.md")

    out = make(game, tmp_path / "out", play=play)

    bundle = out / (f"{TARGET}.app" if play else "BagiEngine.app") / "Contents"
    plist = plistlib.loads((bundle / "Info.plist").read_bytes())
    assert plist["CFBundleShortVersionString"] == ("2.0.0" if play else VERSION)
    assert "BagiEngineVersion" not in plist
    assert not (bundle / "Resources" / "content" / "app" / "CHANGELOG.md").exists()


def test_a_malformed_app_version_is_refused_before_anything_is_written(tmp_path):
    game = MacGame(tmp_path)
    keep_changelog(game.app_root, "4.5\n")

    with pytest.raises(PackageError, match="app version"):
        make(game, tmp_path / "out")

    assert not (tmp_path / "out").exists()


def test_the_build_number_is_the_commit_count_and_1_outside_git(tmp_path):
    repo = tmp_path / "repo"
    (repo / "sub").mkdir(parents=True)
    commit(repo, 2)

    assert package_app.commit_count(repo / "sub") == 2
    assert package_app.commit_count(tmp_path / "none") == 1


def editor_builds(game: MacGame, out: Path) -> tuple[str, str]:
    """The build of the editor's app as the site reads it and as the editor itself does."""
    contents = make(game, out, release_url="https://example.com/latest.json") / "BagiEngine.app" / "Contents"
    release = scenes.root_attributes((contents / "Resources/content/platform/config/ReleaseConfig.xml").read_bytes())
    return plistlib.loads((contents / "Info.plist").read_bytes())["CFBundleVersion"], release["build"]


def test_the_editors_build_grows_with_a_commit_of_the_app_or_of_the_engine(tmp_path):
    game = MacGame(tmp_path)
    commit(game.engine_root, 2)
    commit(game.app_root, 3)

    assert editor_builds(game, tmp_path / "out") == ("5", "5")

    commit(game.app_root)
    assert editor_builds(game, tmp_path / "out") == ("6", "6")

    commit(game.engine_root)
    assert editor_builds(game, tmp_path / "out") == ("7", "7")


def test_one_repository_over_both_roots_counts_once_in_the_editors_build(tmp_path):
    game = MacGame(tmp_path)
    commit(game.project, 2)

    assert editor_builds(game, tmp_path / "out") == ("2", "2")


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
    out = make(MacGame(tmp_path), tmp_path / "out", release_url="https://example.com/latest.json?a=1&b=2", build_number=lambda root: 42)

    config = out / "BagiEngine.app/Contents/Resources/content/platform/config/ReleaseConfig.xml"
    assert '<root url="https://example.com/latest.json?a=1&amp;b=2" build="42"/>' in config.read_text(encoding="utf-8")
    # The editor compares this build with the one the site reads from the plist
    assert plistlib.loads((out / "BagiEngine.app/Contents/Info.plist").read_bytes())["CFBundleVersion"] == "42"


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
    write(game.app_root / "config" / "New.xml")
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


def make_web_player(root: Path, game: MacGame) -> Path:
    write(game.engine_root / "web" / "config" / "ApplicationConfig.xml", "the web overlay's")
    for name in ("index.html", "manifest.json", "icons/icon-192.png"):
        write(root / "player" / name)
    return root / "player"


class SigningWitness(FakeTools):
    """Whether the player's page was in the bundle when the bundle was signed."""

    player_at_signing = None

    def __call__(self, command, cwd):
        if command[:2] == ["codesign", "--force"] and command[-1].endswith(".app"):
            self.player_at_signing = (Path(command[-1]) / "Contents/Resources/web-player/page/index.html").is_file()
        return super().__call__(command, cwd)


def test_the_editors_app_carries_the_web_player_it_is_given_and_is_signed_over_it(tmp_path):
    game = MacGame(tmp_path)
    page = make_web_player(tmp_path, game)
    plain = make(game, tmp_path / "plain")
    tools = SigningWitness()

    out = make(game, tmp_path / "out", tools=tools, web_player=page)

    contents = out / "BagiEngine.app" / "Contents"
    assert files_of(contents) - files_of(plain / "BagiEngine.app" / "Contents") == {
        "Resources/web-player/page/index.html", "Resources/web-player/page/manifest.json",
        "Resources/web-player/page/icons/icon-192.png", "Resources/web-player/ApplicationConfig.xml",
    }
    assert (contents / "Resources/web-player/ApplicationConfig.xml").read_text(encoding="utf-8") == "the web overlay's"
    assert tools.player_at_signing is True


@pytest.mark.parametrize("missing", ["player/index.html", "player/manifest.json", "project/engine/web/config/ApplicationConfig.xml"])
def test_a_web_player_that_lacks_a_file_is_refused_before_anything_is_written(tmp_path, missing):
    game = MacGame(tmp_path)
    page = make_web_player(tmp_path, game)
    (tmp_path / missing).unlink()
    before = tree(tmp_path)

    with pytest.raises(PackageError, match="web player"):
        make(game, tmp_path / "out", web_player=page)

    assert tree(tmp_path) == before


def test_a_games_app_carries_no_web_player(tmp_path):
    game = MacGame(tmp_path)

    with pytest.raises(PackageError, match="web player"):
        make(game, tmp_path / "out", play=True, web_player=make_web_player(tmp_path, game))


def test_a_games_app_carries_no_android_player(tmp_path):
    with pytest.raises(PackageError, match="Android player"):
        make(MacGame(tmp_path), tmp_path / "out", play=True, android_player=lambda folder, checkpoint: None)


CARRIED = {"apk/AndroidManifest.xml", "apk/lib/arm64-v8a/libBagiPlayer.so", "engine/config/Game.xml", "shaders/Lit.shaderbin"}


def android_player_file(path: Path, **changes) -> Path:
    """A ready Android player of this checkout's engine version, for an engine root outside git."""
    info = {"format": 1, "version": package_app.engine_version(export.ENGINE_DIR), "commit": "", "target": "BagiPlayer",
            "abi": "arm64-v8a", "minSdk": 26, **changes}
    path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(path, "w") as archive:
        archive.writestr("player.json", json.dumps(info))
        for name in sorted(CARRIED):
            archive.writestr(name, name)
    return path


def editor_checkout(root: Path, monkeypatch) -> MacGame:
    """A stand-in for the engine's own checkout, whose BagiPlayer is the editor the command line packages."""
    game = MacGame(root, preset="preset-app", target="BagiPlayer")
    header = (game.engine_root / "src/Modules/BECore/Utils/EngineVersion.h").read_text(encoding="utf-8")
    write(game.project / "src/Modules/BECore/Utils/EngineVersion.h", header)
    monkeypatch.setattr(export, "ENGINE_DIR", game.project.resolve())
    return game


def export_editor(game: MacGame, player: Path, tools: FakeTools, *more: str) -> int:
    def runner(command, cwd, env, cancel):
        return 0 if command[0] == "cmake" else tools(command, cwd)

    return export.main(["build", "--project", str(game.project), "--target", "BagiPlayer", "--config", "release", "--app",
                        "--preset", "preset", "--android-player", str(player), *more], runner=runner, system="Darwin",
                       otool=FakeOtool(executable="BagiPlayer"), security=FakeSecurity())


def test_the_editors_app_carries_the_android_player_unpacked_and_is_signed_over_it(tmp_path, monkeypatch):
    game = editor_checkout(tmp_path, monkeypatch)
    player = android_player_file(tmp_path / "player.zip", version="1.2.3")

    class Witness(FakeTools):
        carried_at_signing = None

        def __call__(self, command, cwd):
            if command[:2] == ["codesign", "--force"] and command[-1].endswith(".app"):
                self.carried_at_signing = files_of(Path(command[-1]) / "Contents/Resources/android-player")
            return super().__call__(command, cwd)

    tools = Witness()

    assert export_editor(game, player, tools) == 0

    carried = game.project / "dist" / "BagiPlayer-app" / "BagiEngine.app" / "Contents" / "Resources" / "android-player"
    assert files_of(carried) == CARRIED | {"player.json"}
    assert tools.carried_at_signing == CARRIED | {"player.json"}
    assert (carried / "shaders" / "Lit.shaderbin").read_text(encoding="utf-8") == "shaders/Lit.shaderbin"
    with zipfile.ZipFile(player) as archive:
        assert (carried / "player.json").read_bytes() == archive.read("player.json")


@pytest.mark.parametrize("breaks, reason", [
    (lambda path: path.unlink(), "there is no Android player"),
    (lambda path: android_player_file(path, version="0.0.1"), "engine version 0.0.1"),
    (lambda path: android_player_file(path, version="1.2.3", commit="abc"), "engine commit abc"),
    (lambda path: write(path, "not a zip"), "is no Android player"),
])
def test_a_player_that_is_not_this_engines_is_refused_before_anything_is_built(tmp_path, monkeypatch, capsys, breaks, reason):
    game = editor_checkout(tmp_path, monkeypatch)
    player = android_player_file(tmp_path / "player.zip", version="1.2.3")
    breaks(player)
    tools = FakeTools()

    assert export_editor(game, player, tools) == 1

    assert reason in last_line(capsys)
    assert not tools.calls and not (game.project / "dist").exists()


def test_a_player_in_the_output_folder_is_refused_and_kept(tmp_path, monkeypatch, capsys):
    game = editor_checkout(tmp_path, monkeypatch)
    player = android_player_file(game.project / "dist" / "BagiPlayer-app" / "player.zip", version="1.2.3")

    assert export_editor(game, player, FakeTools()) == 1

    assert "cannot lie in the output folder" in last_line(capsys)
    assert player.is_file()


def last_line(capsys) -> str:
    return capsys.readouterr().out.strip().splitlines()[-1]


@pytest.mark.parametrize("extra", [
    ["--app", "--platform", "web"],
    ["--app", "--exclude-scene", "Menu"],
    ["--release-url", "https://example.com/latest.json"],
    ["--app", "--release-url", "http://example.com/latest.json"],
    ["--app", "--release-url", "https://example.com/a b"],
    ["--play"],
    ["--app", "--play", "--release-url", "https://example.com/latest.json"],
    ["--chat"],
    ["--app", "--play", "--chat"],
    ["--zip-name", "a.zip"],
    ["--app", "--zip-name", "dist/a.zip"],
    ["--app", "--zip-name", "a.tar"],
    ["--app", "--zip-name", "..\\a.zip"],
    ["--app", "--zip-name", ".zip"],
    ["--require-identity"],
    ["--arch", "arm64"],
    ["--app", "--arch", "i386"],
    ["--web-player"],
    ["--app", "--play", "--web-player"],
    # The project here is not the engine's own editor
    ["--app", "--android-player", "player.zip"],
    ["--app", "--play", "--android-player", "player.zip"],
    ["--app", "--host-player", "BagiPlayer"],
])
def test_a_command_line_that_makes_no_app_is_refused(extra):
    with pytest.raises(SystemExit) as refused:
        export.main(["build", "--project", ".", "--target", TARGET, "--config", "release", *extra])

    assert refused.value.code == 2


@pytest.mark.parametrize("more", [["--play", "--android-player", "p.zip"], ["--android-player", "p.zip", "--host-player", "h"]])
def test_the_editor_that_carries_a_player_is_no_games_app_and_takes_no_desktop_player(more):
    with pytest.raises(SystemExit) as refused:
        export.main(["build", "--project", str(export.ENGINE_DIR), "--target", "BagiPlayer", "--config", "release", "--app", *more])

    assert refused.value.code == 2


@pytest.mark.parametrize("system", ["Windows", "Linux"])
def test_only_the_macos_editor_carries_an_android_player(capsys, system):
    code = export.main(["build", "--project", str(export.ENGINE_DIR), "--target", "BagiPlayer", "--config", "release", "--app",
                        "--android-player", "p.zip", "--dry-run"], system=system)

    assert code == 1
    assert "--android-player" in last_line(capsys)


def test_an_app_is_made_on_macos_and_windows_only(tmp_path, capsys):
    code = export.main(["build", "--project", str(tmp_path), "--target", TARGET, "--config", "release", "--app", "--dry-run"],
                       system="Linux")

    assert code == 1
    assert last_line(capsys).startswith("== export failed: ")


CHAT_CONFIG = "Resources/content/platform/config/EditorConfig.xml"


def test_chat_has_the_editor_open_the_chat_workspace(tmp_path):
    plain = make(MacGame(tmp_path / "plain"), tmp_path / "plain-out")
    tools = FakeTools()
    out = make(MacGame(tmp_path / "chat"), tmp_path / "chat-out", tools=tools, chat=True)

    config = (out / "BagiEngine.app/Contents" / CHAT_CONFIG).read_text(encoding="utf-8")
    assert config == '<?xml version="1.0"?>\n<root workspace="Chat"/>\n'
    assert files_of(out / "BagiEngine.app/Contents") == files_of(plain / "BagiEngine.app/Contents") | {CHAT_CONFIG}
    # The cook reads the content without the platform layer, which holds the file
    assert tools.had_platform_at_cook is False


def chat_config_of(game: MacGame, out: Path) -> dict[str, str]:
    return scenes.root_attributes((make(game, out, chat=True) / "BagiEngine.app/Contents" / CHAT_CONFIG).read_bytes())


def test_chat_keeps_what_the_apps_editor_config_says_but_for_the_workspace(tmp_path):
    game = MacGame(tmp_path)
    write(game.engine_root / "config" / "EditorConfig.xml", '<root layout="Phone" workspace="Scene"/>')
    write(game.app_root / "config" / "EditorConfig.xml",
          '<!-- <root workspace="Comment"/> -->\n<root workspace="Agents" startDocument="map/first" layoutFolder="lab" />')

    assert chat_config_of(game, tmp_path / "out") == {"workspace": "Chat", "startDocument": "map/first", "layoutFolder": "lab"}


def test_chat_keeps_the_engines_editor_config_for_an_app_without_one(tmp_path):
    game = MacGame(tmp_path)
    write(game.engine_root / "config" / "EditorConfig.xml", '<root layout="Phone" workspace="Scene"/>')

    assert chat_config_of(game, tmp_path / "out") == {"layout": "Phone", "workspace": "Chat"}


@pytest.mark.parametrize("config", ["<notRoot/>", "<!-- <root/> -->"])
def test_an_editor_config_chat_cannot_set_is_refused_before_anything_is_written(tmp_path, config):
    game = MacGame(tmp_path)
    write(game.app_root / "config" / "EditorConfig.xml", config)

    with pytest.raises(PackageError, match="EditorConfig.xml has no <root>"):
        make(game, tmp_path / "out", chat=True)

    assert not (tmp_path / "out").exists()


def test_without_chat_the_app_has_no_editor_config(tmp_path):
    out = make(MacGame(tmp_path), tmp_path / "out")

    assert not (out / "BagiEngine.app/Contents" / CHAT_CONFIG).exists()


def test_chat_is_not_for_a_games_app(tmp_path):
    with pytest.raises(PackageError, match="--chat"):
        make(make_game(tmp_path), tmp_path / "out", play=True, chat=True)

    assert not (tmp_path / "out").exists()


def test_the_zip_is_named_as_asked_and_the_default_stays(tmp_path):
    named = make(MacGame(tmp_path / "a"), tmp_path / "named", archive_name="Fixed-macos-arm64.zip")
    default = make(MacGame(tmp_path / "b"), tmp_path / "default")

    assert (named / "Fixed-macos-arm64.zip").is_file()
    assert not (named / f"BagiEngine-{VERSION}-macos-arm64.zip").exists()
    assert (default / f"BagiEngine-{VERSION}-macos-arm64.zip").is_file()


@pytest.mark.parametrize("name", ["a/b.zip", "..", "a.tar", ".zip", "a\\b.zip"])
def test_a_zip_name_with_a_folder_is_refused_before_anything_is_written(tmp_path, name):
    with pytest.raises(PackageError, match="zip name"):
        make(MacGame(tmp_path), tmp_path / "out", archive_name=name)

    assert not (tmp_path / "out").exists()


def test_the_command_passes_chat_and_the_zip_name_on(tmp_path):
    game = MacGame(tmp_path, preset="preset-app")
    tools = FakeTools()

    def runner(command, cwd, env, cancel):
        return 0 if command[0] == "cmake" else tools(command, cwd)

    code = export.main(["build", "--project", str(game.project), "--target", TARGET, "--config", "release", "--app", "--preset", "preset",
                        "--chat", "--zip-name", "Fixed.zip"], runner=runner, system="Darwin", otool=FakeOtool(), security=FakeSecurity())

    out = game.project / "dist" / f"{TARGET}-app"
    assert code == 0
    assert (out / "Fixed.zip").is_file()
    assert (out / "BagiEngine.app/Contents" / CHAT_CONFIG).is_file()


@pytest.mark.parametrize("option", [["--chat"], ["--zip-name", "a.zip"], ["--require-identity"], ["--arch", "x86_64"]])
def test_the_options_of_the_macos_app_are_refused_on_windows(tmp_path, capsys, option):
    code = export.main(["build", "--project", str(tmp_path), "--target", TARGET, "--config", "release", "--app", *option, "--dry-run"],
                       system="Windows")

    assert code == 1
    assert last_line(capsys).startswith("== export failed: ")


def test_a_dry_run_of_the_chat_app_is_the_dry_run_of_the_editor_app(tmp_path, capsys):
    base = ["build", "--project", str(tmp_path), "--target", TARGET, "--config", "release", "--app", "--dry-run"]
    export.main(base, system="Darwin")
    plain = capsys.readouterr().out
    export.main([*base, "--chat", "--zip-name", "Fixed.zip"], system="Darwin")

    assert capsys.readouterr().out == plain


@pytest.mark.parametrize("config, preset", [("release", "macos-release-editor"), ("debug", "macos-debug")])
@pytest.mark.parametrize("option, architecture, suffix", [
    ([], "arm64", "-app"),
    (["--arch", "arm64"], "arm64", "-app"),
    (["--arch", "x86_64"], "x86_64", "-app-x86_64"),
])
def test_a_dry_run_shows_the_build_of_the_app(tmp_path, capsys, config, preset, option, architecture, suffix):
    code = export.main(["build", "--project", str(tmp_path), "--target", TARGET, "--config", config, "--app", *option, "--dry-run"],
                       system="Darwin")

    output = capsys.readouterr().out
    assert code == 0
    # A folder of the app's own, so what it defines does not reach the cache of a plain export, and one per processor
    assert f"cmake --preset {preset} -B {tmp_path.resolve() / 'build' / 'export' / f'{preset}{suffix}'} " in output
    assert "-DCMAKE_OSX_DEPLOYMENT_TARGET=26.0" in output
    assert f"-DCMAKE_OSX_ARCHITECTURES={architecture}" in output
    assert str(Path("dist") / f"{TARGET}-app" / "BagiEngine.app") in output


def test_the_command_builds_and_packages_the_app(tmp_path):
    game = MacGame(tmp_path, preset="preset-app")
    tools = FakeTools()

    def runner(command, cwd, env, cancel):
        # The configure and the build are stood in for by the fake game, whose manifest is already there
        return 0 if command[0] == "cmake" else tools(command, cwd)

    code = export.main(["build", "--project", str(game.project), "--target", TARGET, "--config", "release", "--app", "--preset", "preset"],
                       runner=runner, system="Darwin", otool=FakeOtool(), security=FakeSecurity())

    assert code == 0
    assert (game.project / "dist" / f"{TARGET}-app" / "BagiEngine.app" / "Contents" / "MacOS" / TARGET).is_file()


@pytest.mark.parametrize("play, stem", [([], f"BagiEngine-{VERSION}"), (["--play"], TARGET)])
def test_the_zip_of_an_intel_app_is_named_after_its_processor(tmp_path, play, stem):
    game = make_game(tmp_path, preset="preset-app-x86_64")

    code = export_app(game, FakeTools(), FakeSecurity(), "--arch", "x86_64", *play)

    assert code == 0
    assert [path.name for path in (game.project / "dist" / f"{TARGET}-app").glob("*.zip")] == [f"{stem}-macos-x86_64.zip"]


EDITOR_NAME = "Field Lab"
EDITOR_ID = "dev.example.field-editor"


def name_the_editor(game: MacGame, **values: object) -> None:
    write(game.app_root / "macos" / "editor.json", json.dumps({"name": EDITOR_NAME, "bundleId": EDITOR_ID, **values}))


def test_an_app_names_its_editors_app_and_gives_it_an_id(tmp_path, monkeypatch):
    # The app's own file wins over the table of the site's pages
    monkeypatch.setitem(package_app.EDITOR_BUNDLE_IDS, TARGET, "dev.bagi.own")
    game = MacGame(tmp_path)
    name_the_editor(game)

    out = make(game, tmp_path / "out")

    bundle = f"{EDITOR_NAME}.app"
    assert (out / "bagi-package.txt").read_text(encoding="utf-8") == f"{bundle}/Contents/MacOS/{TARGET}\n"
    assert (out / f"{EDITOR_NAME}-{VERSION}-macos-arm64.zip").is_file()
    assert not (out / "BagiEngine.app").exists()
    assert (out / bundle / "Contents/Resources/bagi-package.txt").read_text(encoding="utf-8") == f"{TARGET}\neditor\n"
    plist = plistlib.loads((out / bundle / "Contents" / "Info.plist").read_bytes())
    assert plist["CFBundleName"] == plist["CFBundleDisplayName"] == EDITOR_NAME
    assert plist["CFBundleIdentifier"] == EDITOR_ID
    assert plist["NSDocumentsFolderUsageDescription"].startswith(f"{EDITOR_NAME} opens")


def test_an_apps_own_documents_text_wins_over_the_one_with_its_name(tmp_path):
    game = MacGame(tmp_path)
    name_the_editor(game)
    write(game.app_root / "permissions.json", '{"apple": {"usage": {"NSDocumentsFolderUsageDescription": "For the runs."}}}')

    out = make(game, tmp_path / "out")

    plist = plistlib.loads((out / f"{EDITOR_NAME}.app" / "Contents" / "Info.plist").read_bytes())
    assert plist["NSDocumentsFolderUsageDescription"] == "For the runs."


def test_the_name_of_the_editors_app_is_not_the_apps_own_apps(tmp_path):
    game = make_game(tmp_path)
    name_the_editor(game)

    out = make(game, tmp_path / "out", play=True)

    assert plistlib.loads((out / APP / "Contents" / "Info.plist").read_bytes())["CFBundleIdentifier"] == "dev.bagiengine.game"


@pytest.mark.parametrize("text, reason", [
    ("{", "cannot read"),
    ("null", "must be an object"),
    ('{"name": "A"}', "'bundleId' is missing"),
    ('{"bundleId": "a.b"}', "'name' is missing"),
    ('{"name": "A", "bundleId": "a.b", "icon": "x"}', "unknown key 'icon'"),
    *((json.dumps({"name": name, "bundleId": "a.b"}), "name must be") for name in
      ("", "a/b", "a:b", "a\nb", ".a", "a.", " a", "a ", "x" * 65, 7)),
    *((json.dumps({"name": "A", "bundleId": identifier}), "bundleId must be") for identifier in
      ("", "editor", "a..b", "a.b.", "a b.c", "a_b.c", 7)),
])
def test_an_editor_file_that_is_wrong_is_refused_naming_it(tmp_path, text, reason):
    game = MacGame(tmp_path)
    write(game.app_root / "macos" / "editor.json", text)

    with pytest.raises(PackageError, match=reason) as refused:
        make(game, tmp_path / "out")

    assert "editor.json" in str(refused.value)
    assert not (tmp_path / "out").exists()


def test_a_wrong_editor_file_is_refused_after_the_configure_and_before_the_build(tmp_path, capsys):
    game = MacGame(tmp_path, preset="preset-app")
    name_the_editor(game, name="a/b")

    code = export_app(game, FakeTools(), FakeSecurity())

    output = capsys.readouterr().out
    assert code == 1
    assert "$ cmake --preset" in output and "$ cmake --build" not in output
    assert "editor.json" in output.splitlines()[-1]


@pytest.mark.parametrize("manifest", [True, False])
def test_a_dry_run_names_the_editors_app_of_the_app_root(tmp_path, capsys, manifest):
    game = MacGame(tmp_path, preset="preset-app")
    if manifest:
        name_the_editor(game)
    else:
        game.manifest.unlink()
        write(game.project / "macos" / "editor.json", json.dumps({"name": EDITOR_NAME, "bundleId": EDITOR_ID}))

    assert export_app(game, FakeTools(), FakeSecurity(), "--dry-run") == 0

    assert str(Path("dist") / f"{TARGET}-app" / f"{EDITOR_NAME}.app") in capsys.readouterr().out


def signers(tools: FakeTools) -> list[str]:
    return [command[command.index("--sign") + 1] for command in tools.calls if "--sign" in command]


@pytest.mark.parametrize("identity, signer, last_steps", [
    ("Own Name", "Own Name", ["codesign --verify", "codesign -d", "ditto -c"]),
    (None, "-", ["codesign --force", "codesign --verify", "ditto -c"]),
])
def test_the_identity_signs_everything_and_only_then_is_the_requirement_read(tmp_path, identity, signer, last_steps):
    tools = FakeTools()

    make(MacGame(tmp_path), tmp_path / "out", tools=tools, identity=identity)

    assert signers(tools) == [signer] * 3
    assert tools.names()[-3:] == last_steps
    assert ("codesign -d" in tools.names()) == (identity is not None)


def export_app(game: MacGame, tools: FakeTools, security: FakeSecurity, *more: str) -> int:
    def runner(command, cwd, env, cancel):
        return 0 if command[0] == "cmake" else tools(command, cwd)

    return export.main(["build", "--project", str(game.project), "--target", TARGET, "--config", "release", "--app", "--preset", "preset",
                        *more], runner=runner, system="Darwin", otool=FakeOtool(), security=security)


@pytest.mark.parametrize("variable, expected", [(None, "BagiEngine Mac"), ("Own Name", "Own Name")])
def test_the_command_signs_with_the_identity_the_keychain_has(tmp_path, monkeypatch, variable, expected):
    if variable:
        monkeypatch.setenv(package_app.SIGNING_IDENTITY_VARIABLE, variable)
    tools = FakeTools()

    code = export_app(MacGame(tmp_path, preset="preset-app"), tools, FakeSecurity("BagiEngine Mac", "Own Name"), "--require-identity")

    assert code == 0
    assert signers(tools) == [expected] * 3


def test_without_the_identity_the_app_is_signed_ad_hoc_and_a_line_says_so(tmp_path, capsys):
    tools = FakeTools()

    code = export_app(MacGame(tmp_path, preset="preset-app"), tools, FakeSecurity("BagiEngine Mac 2"))

    assert code == 0
    assert signers(tools) == ["-"] * 3
    (line,) = [line for line in capsys.readouterr().out.splitlines() if "ad hoc" in line]
    assert "'BagiEngine Mac'" in line


def test_a_required_identity_that_is_missing_fails_before_anything_is_built(tmp_path, capsys):
    game = MacGame(tmp_path, preset="preset-app")
    tools = FakeTools()
    before = tree(tmp_path)

    code = export_app(game, tools, FakeSecurity(), "--require-identity")

    assert code == 1
    output = capsys.readouterr().out
    assert output.splitlines()[-1].startswith("== export failed: ") and "'BagiEngine Mac'" in output
    assert "$ cmake" not in output
    assert not tools.calls
    assert tree(tmp_path) == before


def broken_security(arguments):
    raise package_app.PackageError("security find-identity failed: the keychain\nis locked")


@pytest.mark.parametrize("required, expected", [((), 0), (("--require-identity",), 1)])
def test_a_security_that_fails_is_the_reason_of_an_ad_hoc_signature(tmp_path, capsys, required, expected):
    tools = FakeTools()

    code = export_app(MacGame(tmp_path, preset="preset-app"), tools, broken_security, *required)

    assert code == expected
    assert signers(tools) == ([] if required else ["-"] * 3)
    (line,) = [line for line in capsys.readouterr().out.splitlines() if "the keychain is locked" in line]
    assert ("--require-identity" if required else "signed ad hoc") in line


def test_a_dry_run_does_not_ask_the_keychain(tmp_path):
    security = FakeSecurity()

    code = export_app(MacGame(tmp_path), FakeTools(), security, "--require-identity", "--dry-run")

    assert code == 0
    assert not security.calls


def test_only_the_exact_name_is_the_identity_and_ad_hoc_does_not_look():
    assert package_app.signing_identity("BagiEngine Mac", FakeSecurity("BagiEngine Mac 2")) is None
    assert package_app.signing_identity("BagiEngine Mac", FakeSecurity("BagiEngine Mac 2", "BagiEngine Mac")) == "BagiEngine Mac"
    security = FakeSecurity("BagiEngine Mac")
    assert package_app.signing_identity(package_app.AD_HOC, security) is None
    assert not security.calls


APPLICATION_CONFIG = """<?xml version="1.0"?>
<!-- renderer="NotThisOne" -->
<root type="SDL3ApplicationFabric" renderer="VulkanRendererBackend" path="config/GameWindow.xml">
  <clearColor r="1" g="2" b="3" a="255" />
</root>
"""
APP = f"{TARGET}.app"


def make_game(root: Path, preset: str = "preset", version: str | None = None) -> MacGame:
    game = MacGame(root, preset, version)
    write(game.app_root / "config" / "ApplicationConfig.xml", APPLICATION_CONFIG)
    write(game.engine_root / "config" / "ApplicationConfig.xml", '<root renderer="EngineOnly" path="config/Engine.xml"/>')
    return game


def overlay_of(out: Path) -> str:
    return (out / APP / "Contents/Resources/content/platform/config/ApplicationConfig.xml").read_text(encoding="utf-8")


def test_a_game_app_is_named_after_its_target(tmp_path):
    game = make_game(tmp_path)
    roots = []
    out = make(game, tmp_path / "out", play=True, build_number=lambda root: roots.append(root) or 7)

    assert (out / "bagi-package.txt").read_text(encoding="utf-8") == f"{APP}/Contents/MacOS/{TARGET}\n"
    # `app`, not `editor`: the writes stay out of the bundle and go to a folder of the game's own
    assert (out / APP / "Contents/Resources/bagi-package.txt").read_text(encoding="utf-8") == f"{TARGET}\napp\n"
    assert (out / f"{TARGET}-macos-arm64.zip").is_file()
    assert files_of(out / APP / "Contents") == {
        "Info.plist", f"MacOS/{TARGET}", f"MacOS/{LIBRARY}",
        "Resources/bagi-package.txt", "Resources/THIRD_PARTY_NOTICES.txt", "Resources/AppIcon.icns",
        "Resources/content/engine/config/App.xml", "Resources/content/engine/config/ApplicationConfig.xml",
        "Resources/content/engine/config/shaders/Draw.shader", "Resources/content/engine/config/shaders/Layer0.shaderbin",
        "Resources/content/engine/assets/art/engine.png",
        "Resources/content/app/config/App.xml", "Resources/content/app/config/ApplicationConfig.xml",
        "Resources/content/app/config/shaders/Layer1.shaderbin", "Resources/content/app/assets/art/game.png",
        "Resources/content/platform/config/ApplicationConfig.xml",
    }
    plist = plistlib.loads((out / APP / "Contents" / "Info.plist").read_bytes())
    assert plist["CFBundleName"] == plist["CFBundleDisplayName"] == plist["CFBundleExecutable"] == TARGET
    assert plist["CFBundleIdentifier"] == "dev.bagiengine.game"
    assert plist["CFBundleIconFile"] == "AppIcon"
    assert plist["CFBundleShortVersionString"] == VERSION
    assert plist["CFBundleVersion"] == "7"
    assert roots == [game.app_root]
    assert "NSDocumentsFolderUsageDescription" not in plist


def test_a_game_app_carries_the_version_of_its_manifest_and_the_editor_the_engines(tmp_path):
    game = make_game(tmp_path, version="4.5.6")
    play = plistlib.loads((make(game, tmp_path / "play", play=True) / APP / "Contents" / "Info.plist").read_bytes())
    editor = plistlib.loads((make(game, tmp_path / "editor") / "BagiEngine.app" / "Contents" / "Info.plist").read_bytes())

    assert play["CFBundleShortVersionString"] == "4.5.6"
    assert editor["CFBundleShortVersionString"] == VERSION


@pytest.mark.parametrize("target, slug", [("BagiDemo", "demo"), ("Chess", "chess"), ("Bagi", "bagi"), ("2048", "game2048")])
def test_the_bundle_id_of_a_game_comes_from_its_target(target, slug):
    assert package_app.play_bundle_id(target) == f"dev.bagiengine.{slug}"


def test_a_game_app_draws_over_metal_with_the_rest_of_the_games_own_config(tmp_path):
    overlay = overlay_of(make(make_game(tmp_path), tmp_path / "out", play=True))

    root = scenes.root_attributes(overlay.encode())
    assert root == {"type": "SDL3ApplicationFabric", "renderer": "SdlGpuRendererBackend", "fallbackRenderer": "SDLRendererBackend",
                    "path": "config/GameWindow.xml", "mode": "Play"}
    assert '<clearColor r="1" g="2" b="3" a="255" />' in overlay
    assert '<!-- renderer="NotThisOne" -->' in overlay


def test_a_game_without_an_application_config_takes_the_engines(tmp_path):
    game = make_game(tmp_path)
    (game.app_root / "config" / "ApplicationConfig.xml").unlink()

    overlay = overlay_of(make(game, tmp_path / "out", play=True))

    root = scenes.root_attributes(overlay.encode())
    # A tag that closes itself keeps its slash behind what is added
    assert (root["path"], root["renderer"], root["mode"]) == ("config/Engine.xml", "SdlGpuRendererBackend", "Play")
    assert overlay.endswith('mode="Play"/>')


@pytest.mark.parametrize("config", ["", "<notRoot/>", "<!-- <root/> -->"])
def test_a_game_whose_application_config_cannot_be_set_is_refused_before_anything_is_written(tmp_path, config):
    game = make_game(tmp_path)
    path = game.app_root / "config" / "ApplicationConfig.xml"
    if config:
        path.write_text(config, encoding="utf-8")
    else:
        path.unlink()
        (game.engine_root / "config" / "ApplicationConfig.xml").unlink()
    before = tree(tmp_path)

    with pytest.raises(PackageError, match="ApplicationConfig.xml"):
        make(game, tmp_path / "out", play=True)

    assert tree(tmp_path) == before


@pytest.mark.parametrize("release", [True, False])
def test_a_release_game_app_ships_cooked_config_and_a_debug_one_xml(tmp_path, release):
    out = make(make_game(tmp_path), tmp_path / "out", play=True, release=release)

    packaged = files_of(out / APP / "Contents/Resources/content/engine/config")
    xml = {"App.xml", "ApplicationConfig.xml", "shaders/Draw.shader"}
    cooked = {"App.bin", "shaders/Layer0.shaderbin"}
    assert packaged == (cooked if release else xml | {"shaders/Layer0.shaderbin"})
    # XML in either: the layer above wins over a cooked file below
    assert 'mode="Play"' in overlay_of(out)


def test_a_games_own_icon_replaces_the_engines(tmp_path):
    game = make_game(tmp_path)
    default = make(game, tmp_path / "default", play=True)
    write(game.app_root / "macos" / "AppIcon.icns", "the game's own")

    own = make(game, tmp_path / "own", play=True)

    packaged = Path(APP) / "Contents/Resources/AppIcon.icns"
    assert (default / packaged).read_bytes() == package_app.DEFAULT_ICON.read_bytes()
    assert (own / packaged).read_text(encoding="utf-8") == "the game's own"


def test_the_command_makes_the_app_of_the_game(tmp_path):
    game = make_game(tmp_path, preset="preset-app")
    tools = FakeTools()

    def runner(command, cwd, env, cancel):
        return 0 if command[0] == "cmake" else tools(command, cwd)

    code = export.main(["build", "--project", str(game.project), "--target", TARGET, "--config", "release", "--app", "--play",
                        "--preset", "preset"], runner=runner, system="Darwin", otool=FakeOtool(), security=FakeSecurity())

    assert code == 0
    assert (game.project / "dist" / f"{TARGET}-app" / APP / "Contents/Resources/content/engine/config/App.bin").is_file()


@pytest.mark.parametrize("config, preset", [("release", "macos-release"), ("debug", "macos-debug")])
def test_a_dry_run_shows_the_plain_build_of_a_game_app(tmp_path, capsys, config, preset):
    code = export.main(["build", "--project", str(tmp_path), "--target", TARGET, "--config", config, "--app", "--play", "--dry-run"],
                       system="Darwin")

    output = capsys.readouterr().out
    assert code == 0
    assert f"cmake --preset {preset} -B {tmp_path.resolve() / 'build' / 'export' / f'{preset}-app'} " in output
    assert "-DCMAKE_OSX_DEPLOYMENT_TARGET=26.0" in output
    assert str(Path("dist") / f"{TARGET}-app" / APP) in output


def test_a_game_app_is_made_on_macos_and_windows_only(tmp_path, capsys):
    code = export.main(["build", "--project", str(tmp_path), "--target", TARGET, "--config", "release", "--app", "--play", "--dry-run"],
                       system="Linux")

    assert code == 1
    assert last_line(capsys).startswith("== export failed: ")


def test_the_macos_job_hands_on_the_zip_that_its_export_makes():
    tomllib = pytest.importorskip("tomllib")  # Python 3.11
    pipelines = tomllib.loads((export.ENGINE_DIR / "pipelines.toml").read_text(encoding="utf-8"))["pipelines"]
    job = pipelines["macos"]["jobs"]["app"]
    step = next(step for step in job["steps"] if "export.py" in step)
    words = shlex.split(step.replace("${params.config}", "release"))

    args = export.parse_arguments(words[words.index("build"):])

    assert args.app and args.chat and not args.play
    assert job["artifacts"]["package"] == f"{args.out.as_posix()}/{args.zip_name}"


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
