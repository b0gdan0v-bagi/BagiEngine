"""A project folder of data made into an app: how it is named, what is refused, what of the folder ships, and that the folder is only
read. The player and the system's tools are stood in for, so these run on any host."""

from pathlib import Path

import pytest

from export_support import tree, write
from test_package_app import FakeOtool, FakeTools, MacGame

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


@pytest.mark.parametrize("manifest_name, expected", [
    ("Sample", "Sample"),
    ('  A/B\\C:D*E?F"G<H>I|J\x01\x7f ', "ABCDEFGHIJ"),
    ("Rain \t\n Barrel / 2", "Rain Barrel 2"),
    (". .Dots and spaces. .", "Dots and spaces"),
    ("x" * 63 + " and more", "x" * 63),
    ("Эхо: колокола", "Эхо колокола"),
])
def test_the_program_name_is_the_projects_name_as_a_file_name(manifest_name, expected):
    assert data_project.program_name(manifest_name) == expected


@pytest.mark.parametrize("manifest_name", ["", "///", " .. ", "Player", "PLAYER", "Editor", "shader-cache", "bagiEngine", "Bagi*Engine"])
def test_a_name_that_leaves_no_file_name_or_takes_the_engines_is_refused(manifest_name):
    with pytest.raises(PackageError):
        data_project.program_name(manifest_name)


def test_names_outside_ascii_keep_their_bundle_ids_apart():
    assert data_project.bundle_id("My Game") == "dev.bagiengine.mygame"
    # FNV-1a 32 of the UTF-8 bytes: an exporter in another language must give the same id
    assert data_project.bundle_id("é") == "dev.bagiengine.game1e9de8c1"
    assert data_project.bundle_id("Игра") != data_project.bundle_id("Мост")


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
    for kept_out in ("AGENTS.md", ".mcp.json", "assets/.DS_Store", "config/imgui.ini", "dist/old/file", ".bagi-backup/content-1/config/A.xml"):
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
