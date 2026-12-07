"""ci_generate.py: the generation step of the CI pipeline, over the fake generator (the contract is its docstring)."""

import json
import os
import re
import socket
import subprocess
import sys
from pathlib import Path

import pytest

ARTGEN_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ARTGEN_DIR))

import ci_generate  # noqa: E402

PROGRESS_LINE = re.compile(r"^\[(\d+)/(\d+)\] ", re.MULTILINE)
SUBJECT = 'a "rook"; rm -rf x $HOME'


def write_preset(root, name, data):
    folder = root / "artgen" / "presets"
    folder.mkdir(parents=True, exist_ok=True)
    (folder / f"{name}.json").write_text(json.dumps(data) if not isinstance(data, str) else data, encoding="utf-8")


@pytest.fixture
def game(tmp_path):
    root = tmp_path / "game"
    write_preset(root, "wood", {"preset": 1, "title": "Wood", "workflow": "sdxl_basic", "prompt": "{subject}, carved wood", "size": [64, 64]})
    write_preset(root, "paid", {"preset": 1, "title": "Paid", "provider": "gemini", "prompt": "{subject}"})
    write_preset(root, "broken", "{ not json")
    return root


@pytest.fixture
def subject(monkeypatch):
    monkeypatch.setenv(ci_generate.SUBJECT_ENV, "white knight")


def run(game, *extra, preset="wood", count="3"):
    return ci_generate.main(["--game-root", str(game), "--preset", preset, "--count", count, "--generator", "fake", *extra])


def out_of(game):
    return game / "artgen" / "out" / "ci"


def test_progress_lines_count_the_finished_images(game, subject, capsys):
    assert run(game, "--seed", "5") == ci_generate.EXIT_OK
    out = capsys.readouterr().out
    assert PROGRESS_LINE.findall(out) == [("1", "3"), ("2", "3"), ("3", "3")]
    assert re.search(r"^\[1/3\] white_knight_5\.png$", out, re.MULTILINE)
    assert out.splitlines()[-1] == "made 3 images, 3 pass their checks"
    assert sorted(path.name for path in out_of(game).glob("*.png")) == ["white_knight_5.png", "white_knight_6.png", "white_knight_7.png"]
    assert len(list(out_of(game).glob("*.artgen.json"))) == 3


def test_extra_images_grow_the_total_only(game, subject, capsys, monkeypatch):
    # Every image fails its check (a transparent picture with nothing drawn is no piece), so the preset's regenerate makes extras
    write_preset(game, "again", {"preset": 1, "title": "Again", "workflow": "sdxl_basic", "prompt": "{subject}", "size": [64, 64],
                                 "regenerate": {"extra": 2, "minPass": 2}})
    import artgen_service

    monkeypatch.setattr(artgen_service, "is_failing", lambda result: True)
    assert run(game, preset="again", count="2") == ci_generate.EXIT_OK
    pairs = [(int(k), int(n)) for k, n in PROGRESS_LINE.findall(capsys.readouterr().out)]
    assert pairs == [(1, 2), (2, 2), (3, 3), (4, 4)]
    assert all(0 < total and done <= total for done, total in pairs)


def test_the_subject_reaches_the_provenance_verbatim_from_a_subprocess(game, tmp_path):
    env = dict(os.environ, **{ci_generate.SUBJECT_ENV: SUBJECT})
    done = subprocess.run(
        [sys.executable, str(ARTGEN_DIR / "ci_generate.py"), "--game-root", str(game), "--preset", "wood", "--count", "1",
         "--seed", "1", "--generator", "fake"],
        env=env, capture_output=True, text=True, timeout=120,
    )
    assert done.returncode == 0, done.stderr
    provenance = json.loads(next(out_of(game).glob("*.artgen.json")).read_text(encoding="utf-8"))
    assert provenance["subject"] == SUBJECT


@pytest.mark.parametrize("value", [None, "", "   ", "two\nlines", "tab\there", "bell\x07", "x" * (ci_generate.MAX_SUBJECT + 1)])
def test_a_bad_subject_is_refused_and_writes_nothing(game, monkeypatch, capsys, value):
    monkeypatch.delenv(ci_generate.SUBJECT_ENV, raising=False)
    if value is not None:
        monkeypatch.setenv(ci_generate.SUBJECT_ENV, value)
    assert run(game) == ci_generate.EXIT_REFUSED
    assert capsys.readouterr().err.startswith("error: ") and not (game / "artgen" / "out").exists()


def test_a_subject_of_the_most_characters_is_taken(game, monkeypatch):
    monkeypatch.setenv(ci_generate.SUBJECT_ENV, "x" * ci_generate.MAX_SUBJECT)
    assert run(game, count="1") == ci_generate.EXIT_OK


@pytest.mark.parametrize("count", ["0", "17", "abc", "4; x", "", "-1", "2.5", " 4", "1e1", "٣"])
def test_a_bad_count_is_refused_and_writes_nothing(game, subject, capsys, count):
    assert run(game, count=count) == ci_generate.EXIT_REFUSED
    assert "--count" in capsys.readouterr().err and not (game / "artgen" / "out").exists()


@pytest.mark.parametrize("name", ["nope", "../wood", "wo od", "broken", ""])
def test_an_unknown_or_broken_preset_is_refused(game, subject, capsys, name):
    assert run(game, preset=name) == ci_generate.EXIT_REFUSED
    assert capsys.readouterr().err.startswith("error: ") and not (game / "artgen" / "out").exists()


def test_a_paid_preset_is_refused_even_on_the_fake_generator(game, subject, capsys):
    assert run(game, preset="paid") == ci_generate.EXIT_REFUSED
    assert "paid provider cannot run from the CI" in capsys.readouterr().err
    assert not (game / "artgen" / "out").exists()


def test_the_engine_starter_for_gemini_is_paid_too(game, subject, capsys):
    assert run(game, preset="sprite_gemini") == ci_generate.EXIT_REFUSED
    assert "paid" in capsys.readouterr().err


def test_a_folder_that_holds_files_is_refused(game, subject, tmp_path, capsys):
    folder = tmp_path / "taken"
    folder.mkdir()
    (folder / "earlier.png").write_bytes(b"x")
    assert run(game, "--out", str(folder)) == ci_generate.EXIT_REFUSED
    assert "not empty" in capsys.readouterr().err
    assert [path.name for path in folder.iterdir()] == ["earlier.png"]
    empty = tmp_path / "empty"
    empty.mkdir()
    assert run(game, "--out", str(empty)) == ci_generate.EXIT_OK
    assert run(game, "--out", str(empty)) == ci_generate.EXIT_REFUSED


def test_a_second_run_in_the_default_folder_is_refused(game, subject):
    assert run(game, count="1") == ci_generate.EXIT_OK
    assert run(game, count="1") == ci_generate.EXIT_REFUSED


def test_comfyui_not_running_exits_1_with_a_clear_line(game, subject, capsys):
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
    code = ci_generate.main(["--game-root", str(game), "--preset", "wood", "--count", "2", "--url", f"http://127.0.0.1:{port}"])
    assert code == ci_generate.EXIT_FAILED
    captured = capsys.readouterr()
    assert "ComfyUI" in captured.err and "labelled comfyui" in captured.err
    assert not PROGRESS_LINE.search(captured.out) and not (game / "artgen" / "out").exists()
