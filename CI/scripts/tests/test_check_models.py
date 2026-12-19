"""check_models.py over temp content roots, with the engine's verdict replaced."""

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import check_models as check  # noqa: E402

READ = {"passed": True, "failed": [], "metrics": {"warnings": []}}


class Judge:
    """Stands for artgen_model.check_model: a verdict by file name (read without warnings when none is set)."""

    def __init__(self):
        self.verdicts = {}
        self.asked = []

    def __call__(self, program, path):
        self.asked.append(Path(path).name)
        return self.verdicts.get(Path(path).name, READ)


@pytest.fixture
def judge(monkeypatch):
    stand_in = Judge()
    monkeypatch.setattr(check.artgen_model, "check_model", stand_in)
    return stand_in


def write(path: Path) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"x")
    return path


def run(tmp_path, *roots):
    program = write(tmp_path / "program")
    return check.main(["--exe", str(program), *[part for root in roots for part in ("--root", str(root))]])


def test_refused_file_fails_and_the_others_are_still_checked(tmp_path, judge, capsys):
    bad = write(tmp_path / "assets" / "bad.glb")
    write(tmp_path / "assets" / "good.glb")
    judge.verdicts["bad.glb"] = {"passed": False, "failed": ["import"], "error": "not a GLB file", "metrics": {}}

    assert run(tmp_path, tmp_path) == 1
    assert judge.asked == ["bad.glb", "good.glb"]
    out = capsys.readouterr().out
    assert f"{bad}: not a GLB file" in out
    assert "good.glb" not in out


def test_file_without_a_verdict_fails(tmp_path, judge, capsys):
    model = write(tmp_path / "assets" / "slow.glb")
    judge.verdicts["slow.glb"] = {"passed": None, "error": "gave no verdict in 60 s"}

    assert run(tmp_path, tmp_path) == 1
    assert f"{model}: gave no verdict in 60 s" in capsys.readouterr().out


def test_warnings_are_printed_and_do_not_fail(tmp_path, judge, capsys):
    model = write(tmp_path / "assets" / "odd.glb")
    judge.verdicts["odd.glb"] = {"passed": True, "failed": [], "metrics": {"warnings": ["morph targets are ignored"]}}

    assert run(tmp_path, tmp_path) == 0
    assert f"warning: {model}: morph targets are ignored" in capsys.readouterr().out


def test_every_model_under_assets_of_every_root_is_checked_once(tmp_path, judge):
    write(tmp_path / "engine" / "assets" / "a.glb")
    write(tmp_path / "game" / "assets" / "deep" / "er" / "B.GLB")
    write(tmp_path / "game" / "assets" / "picture.png")
    write(tmp_path / "game" / "tests" / "fixture.glb")

    assert run(tmp_path, tmp_path / "engine", tmp_path / "game", tmp_path / "engine") == 0
    assert judge.asked == ["a.glb", "B.GLB"]


def test_root_without_models_is_no_error(tmp_path, judge):
    assert run(tmp_path, tmp_path / "empty") == 0
    assert judge.asked == []


def test_missing_executable_is_a_skip(tmp_path, judge):
    write(tmp_path / "assets" / "a.glb")

    assert check.main(["--exe", str(tmp_path / "not_built"), "--root", str(tmp_path)]) == 77
    assert judge.asked == []
