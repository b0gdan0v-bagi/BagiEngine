"""The fixtures that the tests of more than one script of tools/perf share."""

import sys
from pathlib import Path

import pytest

FAKE_STRESS_GAME = Path(__file__).resolve().parent / "fake_stress_game.py"


@pytest.fixture
def fake_stress_exe(tmp_path):
    """An executable that runs fake_stress_game.py with the flags it is given (a script with a shebang, a .bat on Windows)."""
    if sys.platform == "win32":
        exe = tmp_path / "FakeStress.bat"
        exe.write_text(f'@"{sys.executable}" "{FAKE_STRESS_GAME}" %*\r\n@exit /b %ERRORLEVEL%\r\n')
        return exe
    exe = tmp_path / "FakeStress"
    exe.write_text(f"#!{sys.executable}\nimport runpy\nrunpy.run_path({str(FAKE_STRESS_GAME)!r}, run_name='__main__')\n")
    exe.chmod(0o755)
    return exe
