"""launch(editor=True): the flag `--editor` reaches the game and the header of a recording, so a scenario replays in the editor.

editor_state and launch(content_overlay=...): the answer of the method, the refusal outside the editor and the flag that points the editor's writes into a copy.
"""

import json
import os
from pathlib import Path

import pytest

import scenario
from bagi_control_client import ControlError
from bagi_play import EXIT_PASSED, main
from bagi_session import AppSession, SessionError, selected_app

TESTS_DIR = Path(__file__).resolve().parent


def test_editor_reaches_the_game_and_its_run_mode(fake_game_exe):
    game = AppSession()
    try:
        game.launch(str(fake_game_exe), editor=True)
        assert game.call("status")["runMode"] == "Editor"
        game.call("play")
        assert "--editor" in game.call("get_state")["state"]["flags"]
    finally:
        game.close()


def test_an_editor_that_edits_runs_no_game_and_the_description_still_names_it(fake_game_exe):
    game = AppSession()
    try:
        description = game.launch(str(fake_game_exe), editor=True)
        assert (description["app"], description["activeApp"]) == ("Fake", None)
        assert description["status"]["playState"] == "Edit"
    finally:
        game.close()


@pytest.mark.parametrize(
    "answer, expected",
    [
        ({"active": "B", "apps": [{"name": "A"}, {"name": "B"}]}, "B"),
        ({"apps": [{"name": "A"}]}, "A"),
        ({"apps": [{"name": "A"}, {"name": "B"}]}, None),  # nothing says which one an editor is on
        ({"apps": []}, None),
    ],
)
def test_the_selected_app_of_a_list_apps_answer(answer, expected):
    assert selected_app(answer) == expected


def test_a_launch_without_editor_does_not_ask_for_it(fake_game_exe):
    game = AppSession()
    try:
        game.launch(str(fake_game_exe))
        assert "--editor" not in game.call("get_state")["state"]["flags"]
    finally:
        game.close()


def test_a_recording_keeps_editor_in_its_flags_and_replays_in_the_editor(fake_game_exe, tmp_path, capsys):
    path = tmp_path / "editor.jsonl"
    recorder = AppSession()
    try:
        recorder.launch(str(fake_game_exe), editor=True, record=str(path))  # while editing: the header names the game all the same
        with pytest.raises(ControlError, match="no_active_app"):
            recorder.call("get_state")
        recorder.call("play")
        recorder.call("get_state")
        recorder.quit()
    finally:
        recorder.close()

    header, _ = scenario.load(path)
    assert header.app == "Fake" and "--editor" in header.flags

    assert main([str(fake_game_exe), str(path)]) == EXIT_PASSED
    assert "PASSED" in capsys.readouterr().out


def test_editor_state_answers_the_documents_and_turns_dirty_after_an_edit(fake_game_exe):
    game = AppSession()
    try:
        game.launch(str(fake_game_exe), editor=True)
        game.call("play")
        clean = game.editor_state()
        assert clean["anyDirty"] is False
        assert [(document["id"], document["kind"], document["dirty"]) for document in clean["documents"]] == [("scene:Fake", "scene", False)]
        game.call("perform_action", {"type": "edit_scene"})
        assert game.editor_state()["anyDirty"] is True
    finally:
        game.close()


def test_editor_state_outside_the_editor_says_to_launch_with_editor(fake_game_exe):
    game = AppSession()
    try:
        game.launch(str(fake_game_exe))
        with pytest.raises(SessionError, match="editor=True"):
            game.editor_state()
    finally:
        game.close()


def test_content_overlay_reaches_the_game_and_not_the_header_of_a_recording(fake_game_exe, tmp_path):
    overlay = tmp_path / "overlay"
    target = tmp_path / "editor.jsonl"
    game = AppSession()
    try:
        game.launch(str(fake_game_exe), editor=True, content_overlay=str(overlay), record=str(target))
        assert game.editor_state()["documents"][0]["file"] == f"{overlay}/config/SceneConfig.xml"
        game.quit()
    finally:
        game.close()
    assert json.loads(target.read_text().splitlines()[0])["flags"] == ["--headless", "--manual-clock", "--editor"]


def test_content_overlay_inside_a_git_work_tree_is_refused_before_the_game_starts(fake_game_exe):
    game = AppSession()
    with pytest.raises(SessionError, match="git work tree"):
        game.launch(str(fake_game_exe), editor=True, content_overlay=str(TESTS_DIR / "overlay-that-must-not-be-made"))
    assert not game.is_connected
    assert not (TESTS_DIR / "overlay-that-must-not-be-made").exists()


def test_launch_app_tool_takes_the_overlay_folder():
    pytest.importorskip("mcp")  # the server module needs the package
    import bagi_mcp

    launch = next(tool for tool in bagi_mcp.server._tool_manager.list_tools() if tool.name == "launch_app")  # no public list outside the async protocol
    assert "content_overlay" in launch.parameters["properties"]


def editor_dir_seen_by_a_launch(fake_game_exe, tmp_path, monkeypatch, **launch):
    """Launches the fake game and gives the BAGI_EDITOR_DIR it saw, whether that was a folder while it ran and whether it still is after `quit`."""
    out = tmp_path / "editor-dir.txt"
    monkeypatch.setenv("FAKE_GAME_EDITOR_DIR_OUT", str(out))
    session = AppSession()
    try:
        session.launch(str(fake_game_exe), **launch)
        seen = out.read_text(encoding="utf-8")
        during = bool(seen) and Path(seen).is_dir()
        session.quit()
        return seen, during, bool(seen) and Path(seen).is_dir()
    finally:
        session.close()


def test_an_editor_in_a_window_gets_an_editor_folder_of_the_session(fake_game_exe, tmp_path, monkeypatch):
    monkeypatch.delenv("BAGI_EDITOR_DIR", raising=False)
    seen, during, after = editor_dir_seen_by_a_launch(fake_game_exe, tmp_path, monkeypatch, headless=False, editor=True)
    assert seen and during and not after
    assert "BAGI_EDITOR_DIR" not in os.environ


def test_a_set_editor_folder_is_kept_and_no_other_launch_sets_one(fake_game_exe, tmp_path, monkeypatch):
    own = tmp_path / "own"
    own.mkdir()
    monkeypatch.setenv("BAGI_EDITOR_DIR", str(own))
    assert editor_dir_seen_by_a_launch(fake_game_exe, tmp_path, monkeypatch, headless=False, editor=True) == (str(own), True, True)
    monkeypatch.delenv("BAGI_EDITOR_DIR")
    assert editor_dir_seen_by_a_launch(fake_game_exe, tmp_path, monkeypatch, editor=True)[0] == ""  # headless: the engine makes a folder itself
    assert editor_dir_seen_by_a_launch(fake_game_exe, tmp_path, monkeypatch, headless=False)[0] == ""
