"""`import` gets the schema of the game from a file, from a game given by its path or from a game found by its preset; every failure is exit 2."""

from pathlib import Path

import pytest
from conftest import FIXTURES, TOOL_DIR, Workspace
from fake_executable import run_script, write_executable
from tables import main

FAKE_GAME = TOOL_DIR.parent / "schema" / "tests" / "fake_schema_game.py"


@pytest.fixture
def fake_game(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> Path:
    monkeypatch.setenv("FAKE_SCHEMA_FILE", str(FIXTURES / "schema.json"))
    return write_executable(tmp_path / "FakeGame", run_script(FAKE_GAME))


def import_args(workspace: Workspace, *schema_args: str) -> list[str]:
    return ["import", "--manifest", str(workspace.manifest), "--csv-dir", str(workspace.csv_dir), "--out-dir", str(workspace.out_dir), *schema_args]


def test_the_game_given_by_its_path_gives_the_same_config_as_the_schema_file(workspace: Workspace, fake_game: Path) -> None:
    assert main(import_args(workspace, "--schema", str(workspace.schema))) == 0
    from_file = workspace.heroes_xml.read_bytes()
    workspace.heroes_xml.unlink()
    assert main(import_args(workspace, "--exe", str(fake_game))) == 0
    assert workspace.heroes_xml.read_bytes() == from_file


def test_the_game_found_by_its_preset_gives_the_same_config(workspace: Workspace, tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setenv("FAKE_SCHEMA_FILE", str(workspace.schema))
    write_executable(tmp_path / "repo" / "build" / "debug" / "bin" / "Game", run_script(FAKE_GAME))
    assert main(import_args(workspace, "--preset", "debug", "--app", "Game", "--root", str(tmp_path / "repo"), "--startup-timeout", "20")) == 0
    assert workspace.heroes_xml.read_bytes() == (FIXTURES / "expected" / "Heroes.xml").read_bytes()


@pytest.mark.parametrize(
    ("variable", "messages"),
    [
        ("FAKE_SCHEMA_VERSION=2", ("the schema has version 2",)),
        ("FAKE_SCHEMA_REFUSE=1", ("the app refused 'schema'", "without the control method `schema`: update the engine and build the app again")),
    ],
)
def test_a_game_that_cannot_give_the_schema_is_exit_2_and_writes_nothing(
    workspace: Workspace, fake_game: Path, monkeypatch: pytest.MonkeyPatch, capsys: pytest.CaptureFixture[str], variable: str, messages: tuple[str, ...]
) -> None:
    monkeypatch.setenv(*variable.split("="))
    assert main(import_args(workspace, "--exe", str(fake_game))) == 2
    error = capsys.readouterr().err
    for message in messages:
        assert message in error
    assert not workspace.out_dir.exists()


def test_a_game_that_fails_the_schema_for_another_reason_gets_no_hint_about_the_engine(
    workspace: Workspace, fake_game: Path, monkeypatch: pytest.MonkeyPatch, capsys: pytest.CaptureFixture[str]
) -> None:
    monkeypatch.setenv("FAKE_SCHEMA_ERROR", "illegal_action")
    assert main(import_args(workspace, "--exe", str(fake_game))) == 2
    error = capsys.readouterr().err
    assert "the app refused 'schema': illegal_action" in error
    assert "control method" not in error


def test_a_game_that_is_not_built_is_exit_2_and_names_the_build_command(workspace: Workspace, tmp_path: Path, capsys: pytest.CaptureFixture[str]) -> None:
    assert main(import_args(workspace, "--preset", "debug", "--app", "Game", "--root", str(tmp_path))) == 2
    assert "is not built, build it first (cmake --build --preset debug --target Game)" in capsys.readouterr().err
    assert main(import_args(workspace, "--exe", str(tmp_path / "Nothing"))) == 2
    assert "does not exist, build it first" in capsys.readouterr().err
    assert not workspace.out_dir.exists()


@pytest.mark.parametrize(
    "schema_args",
    [
        [],
        ["--schema", "s.json", "--exe", "game"],
        ["--exe", "game", "--preset", "debug", "--app", "Game"],
        ["--preset", "debug"],
        ["--app", "Game"],
        ["--root", "repo"],
    ],
)
def test_a_command_line_that_names_no_schema_or_two_is_a_usage_error(
    workspace: Workspace, capsys: pytest.CaptureFixture[str], schema_args: list[str]
) -> None:
    assert main(import_args(workspace, *schema_args)) == 2
    assert "usage:" in capsys.readouterr().err
    assert not workspace.out_dir.exists()


def test_an_unreadable_schema_file_is_exit_2_with_the_old_message(workspace: Workspace, capsys: pytest.CaptureFixture[str]) -> None:
    workspace.schema.write_text("{", encoding="utf-8")
    assert main(import_args(workspace, "--schema", str(workspace.schema))) == 2
    assert f"the schema {workspace.schema} is not JSON" in capsys.readouterr().err
