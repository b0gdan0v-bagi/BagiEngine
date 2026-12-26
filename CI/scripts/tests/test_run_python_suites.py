"""run_python_suites.py over a temporary repository: what the exit code and the last lines say about the suites."""

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import run_python_suites as runner  # noqa: E402

GREEN = "def test_passes():\n    pass\n"
RED = "def test_fails():\n    assert False\n"


@pytest.fixture
def run(tmp_path, monkeypatch, capfd):
    """Runs the script over tmp_path with two suites of the given test files (None: no folder); the exit code and the result lines."""
    # Two stand-ins for the engine's list: every suite is a pytest start of its own, seconds each on Windows
    monkeypatch.setattr(runner, "SUITES", ("first", "second"))
    monkeypatch.setattr(sys, "argv", ["run_python_suites.py", "--root", str(tmp_path)])

    def run(*bodies):
        for suite, body in zip(runner.SUITES, bodies):
            if body is not None:
                (tmp_path / suite).mkdir()
                (tmp_path / suite / f"test_{suite}.py").write_text(body, encoding="utf-8")
        code = runner.main()
        return code, capfd.readouterr().out.splitlines()[-len(runner.SUITES):]

    return run


def test_green_suites_exit_with_0(run):
    assert run(GREEN, GREEN) == (0, ["first: passed", "second: passed"])


def test_a_red_suite_does_not_stop_the_next_one(run):
    assert run(RED, GREEN) == (1, ["first: FAILED (pytest exit code 1)", "second: passed"])


def test_a_missing_suite_folder_is_red(run):
    code, lines = run(GREEN, None)
    assert code == 1
    assert lines[-1].startswith("second: FAILED")


def test_the_venv_of_the_repository_runs_the_suites_when_there_is_one(tmp_path):
    assert runner.interpreter(tmp_path) == sys.executable
    python = tmp_path / ".venv" / "Scripts" / "python.exe"
    python.parent.mkdir(parents=True)
    python.write_bytes(b"")
    assert runner.interpreter(tmp_path) == str(python)
