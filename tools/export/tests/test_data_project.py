"""A project folder of data made into an app: how it is named, what is refused, what of the folder ships, and that the folder is only
read. The player and the system's tools are stood in for, so these run on any host."""

import json
import zipfile
from pathlib import Path

import pytest

from export_support import ico_file, pe_file, read_resources, read_version_info, tree, write
from test_package_app import FakeOtool, FakeTools, MacGame
from test_package_windows import FakeCook, WindowsGame, files_of, imports_of

import data_project
import scenes
from package_desktop import PackageError

SCENES = '<SceneManager><scenes><scene type="Scene" name="Menu"/><scene type="Scene" name="Level"/></scenes></SceneManager>'
NAME = "My Game"


def make_project(folder: Path, name: str = NAME, start_scene: str = "Menu", config: str = SCENES) -> Path:
    write(folder / "project.xml", f'<?xml version="1.0"?>\n<!-- mine -->\n<project name="{name}" startScene="{start_scene}"/>\n')
    write(folder / "config" / "SceneConfig.xml", config)
    write(folder / "assets" / "art" / "hero.png")
    return folder


class ProjectTools(FakeTools):
    """FakeTools that keeps what the player was asked to open."""

    def __init__(self, fail: str = ""):
        super().__init__(fail=fail)
        self.opened = None

    def __call__(self, command, cwd):
        opened = next((argument for argument in command if argument.startswith("--project=")), None)
        if opened:
            self.opened = tree(Path(opened.removeprefix("--project=")))
        return super().__call__(command, cwd)


def built_player(root: Path) -> MacGame:
    built = MacGame(root)
    # The project has no application config of its own, so the app takes the engine's
    write(built.engine_root / "config" / "ApplicationConfig.xml", '<root mode="Editor"/>')
    return built


def make(built: MacGame, project: Path, out: Path, tools: FakeTools, **extra) -> Path:
    read = data_project.read_project(project)
    return data_project.package(read, built.manifest, out, release=False, runner=tools, otool=FakeOtool(executable=read.name),
                                build_number=lambda _root: 7, **extra)


# Shared with tests/BECore/ExportProjectTest.cpp: the editor's own exporter must name a project as this script does
NAME_CASES = json.loads((Path(__file__).parent / "name_cases.json").read_text(encoding="utf-8"))


@pytest.mark.parametrize("case", NAME_CASES, ids=lambda case: ascii(case["name"]))
def test_the_program_name_and_the_bundle_id_of_a_projects_name(case):
    if case.get("refused"):
        with pytest.raises(PackageError):
            data_project.program_name(case["name"])
        return
    assert data_project.program_name(case["name"]) == case["program"]
    assert data_project.bundle_id(case["program"]) == case["bundleId"]


@pytest.mark.parametrize("break_it, reason", [
    (lambda folder: (folder / "project.xml").unlink(), "no project.xml"),
    (lambda folder: write(folder / "project.xml", '<game name="A" startScene="Menu"/>'), "root element must be <project>"),
    (lambda folder: write(folder / "project.xml", '<project name="A" startScene="Menu"'), "root element must be <project>"),
    (lambda folder: write(folder / "project.xml", '<project name="A" startScene=""/>'), "name and startScene"),
    (lambda folder: write(folder / "project.xml", '<project startScene="Menu"/>'), "name and startScene"),
    (lambda folder: (folder / "config" / "SceneConfig.xml").unlink(), "no config/SceneConfig.xml"),
    (lambda folder: write(folder / "project.xml", '<project name="A" startScene="Shop"/>'), "which has Menu, Level"),
    (lambda folder: write(folder / "config" / "SceneConfig.xml", "<SceneManager/>"), "which has none"),
    (lambda folder: write(folder / "permissions.json", "{"), "permissions.json"),
])
def test_a_folder_that_can_be_no_app_is_refused_with_the_reason(tmp_path, break_it, reason):
    project = make_project(tmp_path / "project")
    break_it(project)

    with pytest.raises(PackageError, match=reason):
        data_project.read_project(project)


def test_a_scene_config_that_does_not_parse_is_refused(tmp_path):
    with pytest.raises(scenes.SceneError):
        data_project.read_project(make_project(tmp_path / "project", config="<SceneManager><scenes>"))


def test_an_app_holds_the_project_under_its_name_and_the_project_stays_as_it_was(tmp_path):
    built = built_player(tmp_path)
    project = make_project(tmp_path / "my project")
    for kept_out in ("AGENTS.md", "PROJECT_NOTES.md", ".mcp.json", "assets/.DS_Store", "config/imgui.ini", "dist/old/file", ".bagi-backup/content-1/config/A.xml", "sources/rock.blend"):
        write(project / kept_out)
    write(project / "macos" / "AppIcon.icns", "the project's icon")
    write(project / "permissions.json", '{"apple": {"usage": {"NSMicrophoneUsageDescription": "To sing."}}}')
    before = tree(project)
    tools = ProjectTools()

    out = make(built, project, tmp_path / "out", tools)

    staged = {name for name, data in tools.opened.items() if data is not None}
    assert staged == {"project.xml", "config/SceneConfig.xml", "assets/art/hero.png", "macos/AppIcon.icns", "permissions.json"}
    contents = out / f"{NAME}.app" / "Contents"
    assert (out / "bagi-package.txt").read_text(encoding="utf-8") == f"{NAME}.app/Contents/MacOS/{NAME}\n"
    assert (out / f"{NAME}-macos-arm64.zip").is_file()
    assert (contents / "MacOS" / NAME).is_file()
    assert (contents / "Resources" / "AppIcon.icns").read_bytes() == b"the project's icon"
    app = contents / "Resources" / "content" / "app"
    assert (app / "project.xml").read_bytes() == before["project.xml"]
    assert (app / "assets" / "art" / "hero.png").is_file()
    assert not (app / "config" / "App.xml").exists(), "the content of the player's own root stays out"
    assert 'mode="Play"' in (contents / "Resources/content/platform/config/ApplicationConfig.xml").read_text(encoding="utf-8")
    plist = (contents / "Info.plist").read_text(encoding="utf-8")
    assert f"<string>{data_project.bundle_id(NAME)}</string>" in plist
    assert "<string>To sing.</string>" in plist
    assert tree(project) == before


def test_a_project_the_player_refuses_makes_nothing(tmp_path):
    built = built_player(tmp_path)
    project = make_project(tmp_path / "project")
    before = tree(project)

    with pytest.raises(PackageError, match="refused the project"):
        make(built, project, tmp_path / "out", ProjectTools(fail="--cook-verify"))

    assert not (tmp_path / "out").exists()
    assert tree(project) == before


@pytest.mark.parametrize("out", ["assets/app", "config", "."])
def test_an_output_folder_that_would_be_read_as_content_or_replaces_the_project_is_refused(tmp_path, out):
    # Not MacGame's `project`, which is the player's build
    project = make_project(tmp_path / "data")
    read = data_project.read_project(project)
    before = tree(project)

    with pytest.raises(PackageError):
        data_project.check_output(read, (project / out).resolve(), tmp_path / "engine", tmp_path / "build")
    with pytest.raises(PackageError):
        make(built_player(tmp_path), project, project / out, ProjectTools())

    assert tree(project) == before


# --- the Windows app ----------------------------------------------------------------------------------------

PLAYER_RESOURCES = {3: {1: {1033: b"the engine's icon"}}, 14: {1: {1033: b"its group"}}, 16: {1: {1033: b"BagiPlayer"}}}


def windows_player(root: Path, preset: str = "preset") -> WindowsGame:
    built = WindowsGame(root, preset, target=data_project.PLAYER_TARGET)
    built.executable.write_bytes(pe_file(["KERNEL32.dll"], resources=PLAYER_RESOURCES))
    write(built.engine_root / "config" / "ApplicationConfig.xml", '<root path="config/Engine.xml" mode="Editor"/>')
    return built


class ProjectCook(FakeCook):
    """FakeCook that keeps what the player was asked to open; `fail_call` is the number of the call that fails."""

    def __init__(self, fail_call: int = 0):
        super().__init__()
        self.fail_call = fail_call
        self.opened = None

    def __call__(self, command, cwd):
        opened = next((argument for argument in command if argument.startswith("--project=")), None)
        if opened:
            self.opened = tree(Path(opened.removeprefix("--project=")))
        code = super().__call__(command, cwd)
        return 1 if len(self.calls) == self.fail_call else code


def make_windows(built: WindowsGame, project: Path, out: Path, cook: FakeCook | None = None, *, release: bool = True, imports=None) -> Path:
    read = data_project.read_project(project)
    return data_project.package_windows_app(read, built.manifest, out, release=release, runner=cook or ProjectCook(),
                                            imports=imports or imports_of())


def application_config(folder: Path) -> dict[str, str]:
    return scenes.root_attributes((folder / "content/platform/config/ApplicationConfig.xml").read_bytes())


def test_a_release_windows_app_holds_the_project_under_its_name(tmp_path):
    built = windows_player(tmp_path)
    project = make_project(tmp_path / "my project")
    write(project / "config" / "ApplicationConfig.xml", '<root path="config/Own.xml"/>')
    for kept_out in ("AGENTS.md", "PROJECT_NOTES.md", "assets/.DS_Store", "dist/old/file", "sources/make_rock.py"):
        write(project / kept_out)
    before = tree(project)
    built_before = built.executable.read_bytes()
    cook = ProjectCook()

    out = make_windows(built, project, tmp_path / "out", cook)

    files = {f"{NAME}.exe", "vulkan-1.dll", "bagi-package.txt", "THIRD_PARTY_NOTICES.txt", "content/engine/config/App.bin",
             "content/engine/config/shaders/Layer0.shaderbin", "content/engine/assets/art/engine.png", "content/app/project.xml",
             "content/app/config/App.bin", "content/app/config/shaders/Layer1.shaderbin", "content/app/assets/art/hero.png",
             "content/platform/config/ApplicationConfig.xml"}
    archive = f"{NAME}-windows-x64.zip"
    assert files_of(out) == {"bagi-package.txt", archive, *(f"{NAME}/{name}" for name in files)}
    assert (out / "bagi-package.txt").read_text(encoding="utf-8") == f"{NAME}/{NAME}.exe\n"
    assert (out / NAME / "bagi-package.txt").read_text(encoding="utf-8") == f"{NAME}.exe\napp\n"
    with zipfile.ZipFile(out / archive) as packed:
        assert packed.namelist() == sorted(f"{NAME}/{name}" for name in files)
    assert (out / NAME / "content/app/project.xml").read_bytes() == before["project.xml"]
    config = application_config(out / NAME)
    assert (config["path"], config["mode"]) == ("config/Own.xml", "Play")
    # The player checks a copy, then the program under the project's name cooks the package
    assert [Path(command[0]).name for command in cook.calls] == ["BagiPlayer.exe", f"{NAME}.exe"]
    assert {name for name, data in cook.opened.items() if data is not None} == {
        "project.xml", "config/SceneConfig.xml", "config/ApplicationConfig.xml", "assets/art/hero.png"}
    assert tree(project) == before
    assert built.executable.read_bytes() == built_before


def test_a_debug_windows_app_ships_the_xml_and_keeps_its_writes_in_its_folder(tmp_path):
    built = windows_player(tmp_path)

    out = make_windows(built, make_project(tmp_path / "data"), tmp_path / "out", release=False)

    assert (out / NAME / "bagi-package.txt").read_text(encoding="utf-8") == f"{NAME}.exe\n"
    assert (out / NAME / "content/app/config/SceneConfig.xml").is_file()
    assert not (out / NAME / "content/app/config/App.bin").exists()
    assert application_config(out / NAME)["path"] == "config/Engine.xml"


@pytest.mark.parametrize("own_icon", [True, False])
def test_the_windows_program_carries_the_projects_name_the_engines_version_and_its_icon(tmp_path, own_icon):
    project = make_project(tmp_path / "data")
    if own_icon:
        (project / "windows").mkdir()
        (project / "windows" / "AppIcon.ico").write_bytes(ico_file((32, b"the project's image")))

    out = make_windows(windows_player(tmp_path), project, tmp_path / "out")

    resources = read_resources((out / NAME / f"{NAME}.exe").read_bytes())
    _, strings, _ = read_version_info(resources[16][1][1033])
    assert (strings["ProductName"], strings["ProductVersion"]) == (NAME, "1.2.3")
    assert resources[3][1][1033] == (b"the project's image" if own_icon else b"the engine's icon")


def test_a_name_with_a_dot_stays_whole_in_the_windows_app(tmp_path):
    out = make_windows(windows_player(tmp_path), make_project(tmp_path / "data", name="Dr. Game"), tmp_path / "out")

    assert (out / "Dr. Game" / "Dr. Game.exe").is_file()
    assert (out / "Dr. Game-windows-x64.zip").is_file()


def test_a_library_of_the_players_build_folder_that_the_app_lacks_is_refused(tmp_path):
    built = windows_player(tmp_path)
    write(built.executable.with_name("loose.dll"))

    with pytest.raises(PackageError, match="loose.dll, which is no part of Windows"):
        make_windows(built, make_project(tmp_path / "data"), tmp_path / "out", imports=lambda _binary: ["loose.dll"])

    assert not (tmp_path / "out").exists()


@pytest.mark.parametrize("fail_call, reason", [(1, "refused the project"), (2, "cook failed")])
def test_a_failed_cook_keeps_the_old_windows_app(tmp_path, fail_call, reason):
    built = windows_player(tmp_path)
    project = make_project(tmp_path / "data")
    out = make_windows(built, project, tmp_path / "out")
    write(project / "assets" / "art" / "new.png")
    before = tree(tmp_path)

    with pytest.raises(PackageError, match=reason):
        make_windows(built, project, out, ProjectCook(fail_call=fail_call))

    assert tree(tmp_path) == before


@pytest.mark.parametrize("name", ["CON", "con", "Nul.game", "AUX .old", "PRN", "COM1", "lpt9.x", "COM¹", "lpt³.x"])
def test_a_project_named_as_a_windows_device_can_be_no_windows_app(tmp_path, name):
    project = data_project.read_project(make_project(tmp_path / "data", name=name))

    with pytest.raises(PackageError, match="for a device"):
        data_project.check_windows(project)


@pytest.mark.parametrize("name", ["Console", "My Con", "COM0", "COM10", "Game.con"])
def test_a_name_that_only_looks_like_a_device_is_taken(tmp_path, name):
    data_project.check_windows(data_project.read_project(make_project(tmp_path / "data", name=name)))
