"""The environment a GameProcess gives its program: game_process.py."""

import os

from fake_executable import write_executable
from game_process import GameProcess

REPORT_SOURCE = "import os\nprint('seen=' + os.environ.get('BAGI_TEST_MARK', 'none'), flush=True)\n"
MARK = "BAGI_TEST_MARK"


def run_and_read_log(exe, env=None) -> str:
    process = GameProcess([str(exe)], env=env)
    process.start()
    process.stop(timeout=10)
    return process.log_tail()


def test_a_process_with_no_env_keeps_the_environment_of_its_parent(tmp_path, monkeypatch):
    monkeypatch.setenv(MARK, "parent")
    exe = write_executable(tmp_path / "Report", REPORT_SOURCE)
    assert "seen=parent" in run_and_read_log(exe)


def test_an_env_replaces_the_environment_whole(tmp_path, monkeypatch):
    monkeypatch.setenv(MARK, "parent")
    exe = write_executable(tmp_path / "Report", REPORT_SOURCE)
    env = {name: value for name, value in os.environ.items() if name != MARK}
    assert "seen=none" in run_and_read_log(exe, env)
    assert "seen=given" in run_and_read_log(exe, {**env, MARK: "given"})
