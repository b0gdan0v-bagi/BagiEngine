import sys
from pathlib import Path

CONTROL_TESTS = Path(__file__).resolve().parents[2] / "control" / "tests"

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(CONTROL_TESTS))

import pytest
from fake_executable import run_script, write_executable

FAKE_GAME = CONTROL_TESTS / "fake_game.py"


@pytest.fixture
def fake_bin(tmp_path):
    """A folder with an executable `FakeGame` that runs the control tests' fake game."""
    folder = tmp_path / "bin"
    write_executable(folder / "FakeGame", run_script(FAKE_GAME))
    return folder
