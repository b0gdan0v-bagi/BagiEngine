"""The ledger and the guards of nocpp.py, with no engine build: the app of a session is a pid that has gone or another process."""

import shutil
import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import nocpp  # noqa: E402

pytestmark = pytest.mark.skipif(not Path("/bin/ps").exists(), reason="the app of a session is found with /bin/ps")


def run_with_app(out: Path, pid: int) -> None:
    """A run whose start held, with an app that is the process `pid`."""
    out.mkdir()
    nocpp.record(out, "start", True, "the app runs")
    nocpp.write_session(out, nocpp.App(pid=pid, port=1, executable=str(out / "BagiPlayer"), start_folder=str(out),
                                       project=str(out / "project"), log=str(out / "app.log")))


def gone_pid() -> int:
    process = subprocess.Popen([sys.executable, "-c", ""])
    process.wait()
    return process.pid


def test_the_report_names_the_first_step_that_broke(tmp_path: Path) -> None:
    out = tmp_path / "run"
    run_with_app(out, gone_pid())

    assert nocpp.main(["click", "--out", str(out), "Up"]) == 1
    assert nocpp.main(["play", "--out", str(out)]) == 1
    assert nocpp.main(["finish", "--out", str(out)]) == 1

    report = (out / nocpp.REPORT_FILE).read_text(encoding="utf-8")
    assert "**It broke at step 2, `click Up`:** the app is no longer running" in report
    assert [line.split(":")[0] for line in report.splitlines() if line[:1].isdigit()] == [
        "1. ok `start`", "2. BROKE `click Up`", "3. BROKE `play`", "4. BROKE `finish`"]


@pytest.mark.skipif(shutil.which("git") is None, reason="needs git")
def test_an_out_folder_inside_a_git_work_tree_is_refused(tmp_path: Path) -> None:
    subprocess.run(["git", "init", "--quiet", str(tmp_path)], check=True)
    out = tmp_path / "run"

    assert nocpp.main(["start", "--out", str(out), "--exe", str(tmp_path / "BagiPlayer")]) == 1
    assert not out.exists()


def test_finish_stops_no_process_but_the_app_of_the_session(tmp_path: Path) -> None:
    other = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"])
    try:
        out = tmp_path / "run"
        run_with_app(out, other.pid)  # the pid of the app, given to another program since

        nocpp.main(["finish", "--out", str(out)])

        assert other.poll() is None
    finally:
        other.kill()
        other.wait()


def test_the_judge_refuses_a_project_that_holds_code_of_another_language(tmp_path: Path) -> None:
    out = tmp_path / "run"
    run_with_app(out, gone_pid())
    scripts = out / "project" / "assets" / "scripts"
    scripts.mkdir(parents=True)
    (out / "project" / "project.xml").write_text("<project/>", encoding="utf-8")
    (scripts / "snake.luau").write_text("return {}", encoding="utf-8")
    (scripts / "native.cpp").write_text("", encoding="utf-8")

    assert nocpp.main(["judge", "--out", str(out)]) == 1

    assert "more than content: assets/scripts/native.cpp" in nocpp.read_steps(out)[-1]["message"]
