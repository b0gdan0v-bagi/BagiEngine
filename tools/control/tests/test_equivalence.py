"""The equivalence command (bagi_equivalence.py) against the fake game executable: two sides differ by their setup or their flags."""

import json
from pathlib import Path

import pytest

from bagi_equivalence import comparable, main
from bagi_play import EXIT_FAILED, EXIT_PASSED, EXIT_SKIPPED, EXIT_USAGE
from png_reader import PngImage

import png_ops  # noqa: E402

HEADER = {"scenario": 1, "game": "Fake", "flags": ["--headless", "--manual-clock"]}
STATE = {"method": "get_state"}
NOOP = {"method": "perform_action", "params": {"type": "noop"}}
STEP = {"method": "step"}


def write(tmp_path: Path, name: str, *lines: dict, header: dict = HEADER) -> Path:
    path = tmp_path / f"{name}.jsonl"
    path.write_text("\n".join(json.dumps(line) for line in [header, *lines]) + "\n", encoding="utf-8")
    return path


def user_scale(value: float) -> dict:
    return {"method": "set_window", "params": {"width": 800, "height": 600, "userScale": value}}


def run(fake_game_exe, scenario_path, *extra):
    return main([str(fake_game_exe), str(scenario_path), *[str(argument) for argument in extra]])


def test_equal_sides_pass_and_the_expectations_are_ignored(fake_game_exe, tmp_path, capsys):
    path = write(tmp_path, "same", {**STATE, "expect": {"equal": {"version": 99}}}, STEP, NOOP, STATE)
    assert run(fake_game_exe, path) == EXIT_PASSED
    assert "3 answers are the same" in capsys.readouterr().out


def test_the_setup_is_played_on_its_side_alone_and_the_difference_is_named(fake_game_exe, tmp_path, capsys):
    path = write(tmp_path, "read", STEP, STATE)
    setup = write(tmp_path, "setup", NOOP)
    assert run(fake_game_exe, path, "--b-setup", setup) == EXIT_FAILED
    output = capsys.readouterr().out
    assert f"DIFFERENT {path}:3  get_state" in output and "at /version\n  A: 1\n  B: 2" in output
    assert run(fake_game_exe, path, "--a-setup", setup, "--b-setup", setup) == EXIT_PASSED


def test_an_ignored_pointer_is_not_compared(fake_game_exe, tmp_path):
    path = write(tmp_path, "read", STATE)
    setup = write(tmp_path, "setup", NOOP)
    assert run(fake_game_exe, path, "--b-setup", setup, "--ignore", "/version") == EXIT_PASSED


@pytest.mark.parametrize(
    "scale, tolerance, code",
    [(1.0 + 1e-7, [], EXIT_PASSED), (1.25, [], EXIT_FAILED), (1.25, ["--tolerance", "0.5"], EXIT_PASSED), (1.0 + 1e-7, ["--tolerance", "0"], EXIT_FAILED)],
)
def test_numbers_are_the_same_within_the_tolerance(fake_game_exe, tmp_path, scale, tolerance, code):
    path = write(tmp_path, "scale", {"method": "status"})
    a, b = write(tmp_path, "a", user_scale(1.0)), write(tmp_path, "b", user_scale(scale))
    assert run(fake_game_exe, path, "--a-setup", a, "--b-setup", b, *tolerance) == code


def test_a_call_that_one_side_refuses_is_a_difference(fake_game_exe, tmp_path, capsys):
    path = write(tmp_path, "needs", {"method": "perform_action", "params": {"type": "needs_noop"}})
    assert run(fake_game_exe, path, "--b-setup", write(tmp_path, "setup", NOOP)) == EXIT_FAILED
    assert "A: error illegal_action" in capsys.readouterr().out


def test_a_warning_in_the_log_of_a_side_fails(fake_game_exe, tmp_path, capsys):
    path = write(tmp_path, "read", STATE)
    setup = write(tmp_path, "setup", {"method": "warn", "params": {"text": "a port that complains"}})
    assert run(fake_game_exe, path, "--b-setup", setup) == EXIT_FAILED
    output = capsys.readouterr().out
    assert "FAILED side B: log: [Warning]" in output and "a port that complains" in output and "FAILED side A" not in output


def test_a_refused_setup_fails(fake_game_exe, tmp_path, capsys):
    path = write(tmp_path, "read", STATE)
    setup = write(tmp_path, "setup", {"method": "perform_action", "params": {"type": "bad"}})
    assert run(fake_game_exe, path, "--b-setup", setup) == EXIT_FAILED
    assert f"FAILED side B: setup {setup}:2" in capsys.readouterr().out


def test_the_flags_of_a_side_reach_its_game(fake_game_exe, tmp_path, capsys):
    path = write(tmp_path, "read", STATE)
    assert run(fake_game_exe, path, "--b-flag=--ported") == EXIT_FAILED
    assert "at /state/flags/" in capsys.readouterr().out


def test_screenshots_are_compared_as_pictures(fake_game_exe, tmp_path, monkeypatch, capsys):
    picture = tmp_path / "other.png"
    picture.write_bytes(png_ops.encode_png(PngImage(2, 1, 3, [bytes([255, 0, 0, 0, 0, 9])])))
    monkeypatch.setenv("FAKE_GAME_WINDOW_PICTURE", str(picture))  # what a side without --headless shows
    path = write(tmp_path, "shot", {"method": "screenshot"}, header={**HEADER, "flags": ["--manual-clock"]})
    assert run(fake_game_exe, path, "--a-flag=--headless") == EXIT_FAILED
    assert "1 of 2 px differ" in capsys.readouterr().out


@pytest.mark.parametrize(
    "calls, code, message",
    [
        ([STEP, STEP], EXIT_USAGE, "nothing to compare"),
        ([{"method": "no_such_method"}], EXIT_FAILED, "refused on both sides"),
    ],
)
def test_a_scenario_that_compares_nothing_does_not_pass(fake_game_exe, tmp_path, capsys, calls, code, message):
    assert run(fake_game_exe, write(tmp_path, "empty", *calls)) == code
    assert message in capsys.readouterr().out


def test_bad_input_is_told_apart_from_a_difference(fake_game_exe, tmp_path, capsys):
    path = write(tmp_path, "read", STATE)
    other_game = write(tmp_path, "other", NOOP, header={**HEADER, "game": "Other"})
    other_flags = write(tmp_path, "flags", NOOP, header={**HEADER, "flags": ["--ported"]})
    for arguments in (["--b-setup", other_game], ["--b-setup", other_flags], [f"--b-flag=--content-overlay={tmp_path / 'absent'}"], ["--b-setup", tmp_path / "absent.jsonl"]):
        assert run(fake_game_exe, path, *arguments) == EXIT_USAGE, arguments
    assert main([str(tmp_path / "no-such-game"), str(path)]) == EXIT_SKIPPED


def test_the_runtime_ids_of_scene_answers_are_not_compared():
    answer = {"id": 7, "nodes": [{"id": 8, "path": "Gem"}], "fields": {"id": "kept"}}
    assert comparable("scene_tree", None, answer) == {"nodes": [{"path": "Gem"}], "fields": {"id": "kept"}}
    assert comparable("get_state", None, answer) == answer
    batch = {"calls": [{"method": "scene_get"}, {"method": "get_state"}]}
    assert comparable("batch", batch, {"results": [{"ok": True, "result": {"id": 1}}, {"ok": True, "result": {"id": 2}}]}) == {
        "results": [{"ok": True, "result": {}}, {"ok": True, "result": {"id": 2}}]
    }
