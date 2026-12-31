"""The project folder `project_new` makes (bagi_project.py) and `launch(project=)`, which hands it to the game. That the real program plays such a
project is BagiPlayerControlSmoke's."""

import json
import re
import shutil
import xml.etree.ElementTree as ElementTree
from pathlib import Path

import pytest

import bagi_guide
from bagi_project import AGENT_FILES, CONTENT_VERSION_HEADER, PROJECT_AGENT_HEADER, TEMPLATES_DIR, ProjectError, content_version, create_project, engine_version, template_ids
from bagi_session import AppSession, SessionError


@pytest.fixture(name="session")
def game_session():
    session = AppSession()
    yield session
    session.close()


def test_a_new_project_has_a_manifest_its_scenes_and_a_bindings_document(tmp_path):
    made = create_project(tmp_path / "game", 'Jump & "Run"', ["Menu", "Level"])

    folder = Path(made["folder"])
    assert [Path(file).relative_to(folder).as_posix() for file in made["files"]] == ["project.xml", "config/SceneConfig.xml", "config/AppBindings.xml", *AGENT_FILES]
    manifest = ElementTree.parse(folder / "project.xml").getroot()
    assert manifest.attrib == {"name": 'Jump & "Run"', "startScene": "Menu", "engineVersion": engine_version(), "contentVersion": str(content_version())}
    scenes = ElementTree.parse(folder / "config" / "SceneConfig.xml").getroot()
    assert [scene.get("name") for scene in scenes.iter("scene")] == ["Menu", "Level"]
    for scene in scenes.iter("scene"):
        assert {node.get("name"): node.find("components/component").get("type") for node in scene.iter("node")} == {"Bindings": "BindingsComponent", "Screen": "UICanvasComponent"}
    assert ElementTree.parse(folder / "config" / "AppBindings.xml").getroot().tag == "Bindings"


def test_the_scenes_carry_the_content_version_of_the_engine(tmp_path):
    made = create_project(tmp_path, "Game")

    engine = re.search(r"kContentVersion = (\d+);", CONTENT_VERSION_HEADER.read_text(encoding="utf-8"))[1]
    assert ElementTree.parse(Path(made["folder"]) / "config" / "SceneConfig.xml").getroot().get("contentVersion") == engine
    assert made["scenes"] == ["Main"]


@pytest.mark.parametrize(
    "name, scenes, reason",
    [
        ("", ["Main"], "name of an app"),
        ("two\nlines", ["Main"], "name of an app"),
        ("Game", [], "at least one scene"),
        ("Game", ["Main", "1st"], "'1st'"),
        ("Game", ["A B"], "'A B'"),
        ("Game", ["Main", "Main"], "one name"),
    ],
)
def test_a_project_that_could_not_be_opened_is_refused_and_writes_nothing(tmp_path, name, scenes, reason):
    with pytest.raises(ProjectError, match=reason):
        create_project(tmp_path / "game", name, scenes)

    assert not (tmp_path / "game").exists()


def test_a_folder_that_holds_something_is_left_alone(tmp_path):
    (tmp_path / "notes.txt").write_text("mine")

    with pytest.raises(ProjectError, match="not an empty folder"):
        create_project(tmp_path, "Game")
    with pytest.raises(ProjectError, match="not an empty folder"):
        create_project(tmp_path / "notes.txt", "Game")
    with pytest.raises(ProjectError, match="name the folder"):
        create_project("", "Game")
    assert [path.name for path in tmp_path.iterdir()] == ["notes.txt"]


def read_project(folder: Path) -> dict[str, bytes]:
    return {path.relative_to(folder).as_posix(): path.read_bytes() for path in folder.rglob("*") if path.is_file()}


@pytest.mark.parametrize("template", [None, *template_ids()])
def test_the_bindings_of_a_new_project_can_call_the_ui(tmp_path, template):
    made = create_project(tmp_path, "Game", template=template)

    context = ElementTree.parse(Path(made["folder"]) / "config" / "AppBindings.xml").getroot().find("context")
    assert context.get("ui") == "BindingUi"


def test_the_empty_template_is_what_a_project_is_without_one(tmp_path):
    plain = create_project(tmp_path / "plain", "Game")
    templated = create_project(tmp_path / "templated", "Game", template="empty")

    assert read_project(Path(templated["folder"])) == read_project(Path(plain["folder"]))
    assert templated["scenes"] == plain["scenes"]


def test_a_template_is_copied_with_a_manifest_of_the_new_project(tmp_path):
    made = create_project(tmp_path / "game", "Mine", template="lanterns")

    folder = Path(made["folder"])
    manifest = ElementTree.parse(folder / "project.xml").getroot()
    assert manifest.attrib == {"name": "Mine", "startScene": "Main", "engineVersion": engine_version(), "contentVersion": str(content_version())}
    copied = read_project(folder)
    assert sorted(copied) == sorted(Path(file).relative_to(folder).as_posix() for file in made["files"])
    shipped = read_project(TEMPLATES_DIR / "lanterns")
    del copied["project.xml"], shipped["project.xml"]
    assert {path: text for path, text in copied.items() if path not in AGENT_FILES} == shipped
    assert {path: copied[path] for path in AGENT_FILES} == {path: text.encode() for path, text in AGENT_FILES.items()}
    assert made["files"][-1].endswith("project.xml"), "the manifest is written last"


def test_a_file_a_template_has_itself_is_not_replaced(tmp_path, monkeypatch):
    import bagi_project

    template = tmp_path / "templates" / "own"
    shutil.copytree(TEMPLATES_DIR / "empty", template)
    (template / "opencode.json").write_text("{}\n")
    (template / "AGENTS.md").write_text("mine\n")
    monkeypatch.setattr(bagi_project, "TEMPLATES_DIR", tmp_path / "templates")
    monkeypatch.setattr(bagi_project, "template_ids", lambda: ["own"])  # its default argument is bound at import

    made = create_project(tmp_path / "game", "Mine", template="own")

    assert (Path(made["folder"]) / "opencode.json").read_text() == "{}\n"
    assert (Path(made["folder"]) / "AGENTS.md").read_text() == "mine\n"
    assert (Path(made["folder"]) / ".mcp.json").read_text() == AGENT_FILES[".mcp.json"]


@pytest.mark.parametrize(
    "template, scenes, reason",
    [("nowhere", None, "there is no template 'nowhere': there are .*empty"), ("empty", ["Main"], "leave scenes out")],
)
def test_a_template_that_cannot_be_used_is_refused_and_writes_nothing(tmp_path, template, scenes, reason):
    with pytest.raises(ProjectError, match=reason):
        create_project(tmp_path / "game", "Game", scenes, template)

    assert not (tmp_path / "game").exists()


def test_a_write_that_fails_leaves_no_half_project(tmp_path, monkeypatch):
    write = Path.write_bytes

    def fail_at_the_manifest(path, data):
        if path.name == "project.xml":
            raise OSError("disk full")
        return write(path, data)

    monkeypatch.setattr(Path, "write_bytes", fail_at_the_manifest)
    (tmp_path / "kept").mkdir()

    with pytest.raises(ProjectError, match="disk full"):
        create_project(tmp_path / "game", "Game", template="lanterns")
    with pytest.raises(ProjectError, match="disk full"):
        create_project(tmp_path / "kept", "Game")

    assert not (tmp_path / "game").exists()
    assert list((tmp_path / "kept").iterdir()) == []


def test_the_agent_files_parse_and_hold_no_secret(tmp_path):
    made = create_project(tmp_path / "game", "Game")

    for path, text in AGENT_FILES.items():
        written = (Path(made["folder"]) / path).read_text(encoding="utf-8")
        assert written == text
        if not path.endswith(".json"):
            continue
        config = json.loads(written)
        servers = config["mcp"]["servers"] if path == "opencode.json" else config["mcpServers"]
        assert list(servers) == ["bagi-editor"]
        assert "BAGI_MCP_TOKEN" in text
        assert not re.search(r"[A-Za-z0-9_-]{16,}", text.replace("BAGI_MCP_TOKEN", "").replace("BAGI_MCP_URL", "")), path


def test_the_agent_files_are_the_text_of_the_cpp_header():
    header = PROJECT_AGENT_HEADER.read_text(encoding="utf-8")

    texts = re.findall(r'R"(json|md)\((.*?)\)\1"', header, re.DOTALL)
    assert [text for _, text in texts] == list(AGENT_FILES.values())
    assert re.findall(r'\{"([^"]+)", k\w+\}', header) == list(AGENT_FILES)


def test_the_notes_tell_the_agent_what_the_folder_is_and_hold_no_secret():
    note = AGENT_FILES["AGENTS.md"]

    assert note.isascii() and note.endswith("\n")
    assert "bagi-editor" in note and "guide(" in note
    assert "project_notes" in note and "project_note_write" in note
    # The long names a note may hold: two variables and a tool
    assert not re.search(r"[A-Za-z0-9_-]{16,}", note.replace("BAGI_MCP_TOKEN", "").replace("BAGI_MCP_URL", "").replace("project_note_write", ""))
    assert AGENT_FILES["CLAUDE.md"] == "@AGENTS.md\n"
    assert json.loads(AGENT_FILES[".gemini/settings.json"])["context"]["fileName"][0] == "AGENTS.md"


def test_the_engines_own_mcp_file_is_the_claude_text():
    root_file = (PROJECT_AGENT_HEADER.parents[4] / ".mcp.json").read_text(encoding="utf-8")

    assert root_file == AGENT_FILES[".mcp.json"]
    assert json.loads(root_file)["mcpServers"]["bagi-editor"]["type"] == "http"


def test_the_guide_names_every_template():
    text = bagi_guide.read("project", bagi_guide.LOCAL)

    assert [template for template in template_ids() if f"`{template}`" not in text] == []


def test_launch_hands_the_project_to_the_game_and_keeps_it_out_of_a_recording(session, fake_game_exe, tmp_path, monkeypatch):
    create_project(tmp_path / "game", "Game")
    monkeypatch.chdir(tmp_path)  # the game runs in its own folder, so a relative path has to arrive resolved
    recording = tmp_path / "run.jsonl"

    session.launch(str(fake_game_exe), project="game", record=str(recording))
    assert f"--project={tmp_path.resolve() / 'game'}" in session._app.command  # the fake game does not echo a flag with a value
    session.quit()

    assert json.loads(recording.read_text().splitlines()[0])["flags"] == ["--headless", "--manual-clock"]


def test_launch_refuses_a_folder_without_a_manifest_and_keeps_the_running_game(session, fake_game_exe, tmp_path):
    session.launch(str(fake_game_exe))

    with pytest.raises(SessionError, match="project_new"):
        session.launch(str(fake_game_exe), project=str(tmp_path))
    assert session.is_connected


def test_the_server_offers_project_new_and_the_project_of_a_launch():
    pytest.importorskip("mcp")
    import bagi_mcp

    tools = {tool.name: tool for tool in bagi_mcp.server._tool_manager.list_tools()}  # no public list outside the async protocol

    assert "project" in tools["launch_app"].parameters["properties"]
    assert set(tools["project_new"].parameters["required"]) == {"folder", "name"}
    assert all(f'"{template}"' in tools["project_new"].description for template in template_ids())
