"""runlog.py test with a fake ctest on PATH: what is passed to ctest, what passes through and what is recorded."""

import json
import os
import stat
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import runlog  # noqa: E402
from junit_fixture import JUNIT, STOPPED_JUNIT  # noqa: E402

pytestmark = pytest.mark.skipif(os.name == "nt", reason="the fake tools are POSIX scripts")

FAKE_CTEST = """#!{python}
import json, os, sys
from pathlib import Path
state = Path(os.environ["FAKE_STATE"])
with open(state / "calls.jsonl", "a") as log:
    log.write(json.dumps(sys.argv[1:]) + "\\n")
print("ctest output")
junit = sys.argv[sys.argv.index("--output-junit") + 1] if "--output-junit" in sys.argv else None
source = state / "junit.xml"
if junit and source.exists():
    Path(junit).write_text(source.read_text())
sys.exit(int(os.environ.get("FAKE_CTEST_RC", "0")))
"""


@pytest.fixture
def world(tmp_path, monkeypatch):
    tools, state, repo = tmp_path / "tools", tmp_path / "state", tmp_path / "BagiEngine"
    for folder in (tools, state, repo):
        folder.mkdir()
    path = tools / "ctest"
    path.write_text(FAKE_CTEST.format(python=sys.executable))
    path.chmod(path.stat().st_mode | stat.S_IEXEC)
    (state / "junit.xml").write_text(JUNIT)
    monkeypatch.chdir(repo)
    monkeypatch.setenv("PATH", f"{tools}{os.pathsep}{os.environ['PATH']}")
    monkeypatch.setenv("FAKE_STATE", str(state))
    monkeypatch.setenv("TODO_RUNS", "0")
    monkeypatch.setenv("TODO_LOGIN_FILE", str(tmp_path / "no-login.json"))
    for name in ("FAKE_CTEST_RC", "TODO_API_URL"):
        monkeypatch.delenv(name, raising=False)
    return type("World", (), {"repo": repo, "state": state, "out": tmp_path / "run.json"})


def calls(world):
    return [json.loads(text) for text in (world.state / "calls.jsonl").read_text().splitlines()]


def run_test(world, *args, extra=()):
    argv = ["test", *args, "--save-json", str(world.out)]
    if extra:
        argv += ["--", *extra]
    code = runlog.main(argv)
    return code, json.loads(world.out.read_text())


def test_ctest_gets_the_junit_and_size_options_and_its_exit_code_and_output_pass_through(world, monkeypatch, capfd):
    monkeypatch.setenv("FAKE_CTEST_RC", "8")
    code, run = run_test(world, "--preset", "p", extra=["-R", "Alpha"])
    argv = calls(world)[0]
    assert code == 8
    assert argv[:2] == ["--preset", "p"] and argv[-2:] == ["-R", "Alpha"]
    assert argv[argv.index("--output-junit") + 1].endswith("ctest.xml")
    assert "--test-output-size-passed" in argv and "--test-output-size-failed" in argv
    assert "ctest output" in capfd.readouterr().out
    assert run["kind"] == "test" and run["result"] == "failed"
    assert run["command"] == "test p entries=6 cases=7 crash=1"


def test_the_counts_are_over_the_items(world):
    _, run = run_test(world, "--preset", "p")
    kinds = [item["result"] for item in run["items"]]
    assert run["result"] == "passed"
    assert (run["passed"], run["failed"], run["skipped"]) == (kinds.count("passed"), kinds.count("failed"), kinds.count("skipped"))
    assert run["failed"] == 3 and run["skipped"] == 2


def test_the_temp_folder_with_the_junit_file_is_removed(world):
    run_test(world, "--preset", "p")
    junit = Path(calls(world)[0][calls(world)[0].index("--output-junit") + 1])
    assert not junit.parent.exists()


def test_a_test_dir_names_the_items_by_its_folder_and_options_the_caller_gave_are_kept(world):
    code, run = run_test(world, "--test-dir", "build/macos-debug", extra=["--output-junit", "mine.xml", "--test-output-size-passed", "5"])
    argv = calls(world)[0]
    assert argv[:2] == ["--test-dir", "build/macos-debug"]
    assert argv.count("--output-junit") == 1 and argv.count("--test-output-size-passed") == 1
    assert "--test-output-size-failed" in argv
    assert run["command"] == "test macos-debug junit=missing" and run["items"] == []
    assert code == 0 and run["result"] == "passed"


def test_a_missing_junit_file_is_recorded_without_items(world):
    (world.state / "junit.xml").unlink()
    code, run = run_test(world, "--preset", "p")
    assert code == 0 and run["items"] == [] and run["command"] == "test p junit=missing"


def test_the_deadline_goes_through_run_ctest(world):
    code, run = run_test(world, "--preset", "p", "--deadline", "60")
    assert code == 0 and calls(world)[0][:2] == ["--preset", "p"] and run["command"] == "test p entries=6 cases=7 crash=1"
    argv = runlog.test_command(
        runlog.make_parser().parse_args(["test", "--preset", "p", "--deadline", "60"]), ["-R", "x"], Path("j.xml")
    )
    assert argv[1].endswith(os.path.join("CI", "scripts", "run_ctest.py"))
    assert argv[2:5] == ["--deadline", "60", "--"] and argv[5:7] == ["--preset", "p"] and argv[-2:] == ["-R", "x"]
    assert Path(argv[1]).is_file()


def test_a_failed_run_keeps_its_junit_file_and_names_it_and_a_green_one_leaves_none(world, monkeypatch, capfd):
    (world.state / "junit.xml").write_text(STOPPED_JUNIT)
    monkeypatch.setenv("FAKE_CTEST_RC", "8")
    _, run = run_test(world, "--preset", "p-all")
    kept = world.repo / "build" / "p" / runlog.KEPT_JUNIT_NAME
    assert kept.read_text() == STOPPED_JUNIT
    assert f"junit: {kept.resolve()}" in capfd.readouterr().err
    assert run["command"] == "test p-all entries=3 cases=4 timeout=1 crash=2 notrun=6"
    monkeypatch.setenv("FAKE_CTEST_RC", "0")
    run_test(world, "--preset", "p")
    assert not kept.exists()


def test_a_failed_run_names_the_junit_file_the_caller_asked_for(world, monkeypatch, capfd):
    monkeypatch.setenv("FAKE_CTEST_RC", "8")
    mine = world.repo / "mine.xml"
    assert runlog.main(["test", "--preset", "p", "--", "--output-junit", str(mine)]) == 8
    assert f"junit: {mine}" in capfd.readouterr().err
    assert not (world.repo / "build" / "p" / runlog.KEPT_JUNIT_NAME).exists()


def test_a_recorder_failure_does_not_change_the_exit_code(world, monkeypatch):
    monkeypatch.setenv("FAKE_CTEST_RC", "2")
    monkeypatch.setattr(runlog.parsers, "parse_junit", lambda text: 1 / 0)
    assert runlog.main(["test", "--preset", "p"]) == 2


def test_nothing_is_sent_with_runs_off(world, monkeypatch):
    sent = []
    monkeypatch.setattr(runlog.record, "send", lambda *a, **k: sent.append(a) or "queued")
    assert runlog.main(["test", "--preset", "p"]) == 0
    assert len(sent) == 1
