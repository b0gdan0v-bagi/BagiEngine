"""runlog.py build with a fake cmake and ccache on PATH: what passes through and what is recorded."""

import json
import os
import stat
import sys
import time
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

import runlog  # noqa: E402

pytestmark = pytest.mark.skipif(os.name == "nt", reason="the fake tools are POSIX scripts")

FAKE_CMAKE = """#!{python}
import json, os, shutil, sys
from pathlib import Path
state = Path(os.environ["FAKE_STATE"])
with open(state / "calls.jsonl", "a") as log:
    log.write(json.dumps({{"argv": sys.argv[1:], "statslog": os.environ.get("CCACHE_STATSLOG")}}) + "\\n")
args = sys.argv[1:]
if args[0] == "--preset":
    preset = args[1]
    print("configuring", preset)
    if os.environ.get("FAKE_CONFIGURE_RC", "0") == "0":
        Path("build", preset).mkdir(parents=True, exist_ok=True)
        Path("build", preset, "CMakeCache.txt").write_text("")
    sys.exit(int(os.environ.get("FAKE_CONFIGURE_RC", "0")))
preset = args[args.index("--preset") + 1]
print("building", preset)
if os.environ.get("CCACHE_STATSLOG"):
    Path(os.environ["CCACHE_STATSLOG"]).write_text("a compile\\n")
if "--clean-first" in args:
    shutil.rmtree(Path("build", preset, ".ninja_log"), ignore_errors=True)
source = state / "ninja_log"
if source.exists():
    Path("build", preset).mkdir(parents=True, exist_ok=True)
    shutil.copy(source, Path("build", preset, ".ninja_log"))
sys.exit(int(os.environ.get("FAKE_BUILD_RC", "0")))
"""

FAKE_CCACHE = """#!{python}
import os, sys
from pathlib import Path
if Path(os.environ["FAKE_STATE"], "ccache_json").exists():
    print(Path(os.environ["FAKE_STATE"], "ccache_json").read_text())
    sys.exit(0)
sys.exit(1)
"""


def write_tool(folder, name, template):
    path = folder / name
    path.write_text(template.format(python=sys.executable))
    path.chmod(path.stat().st_mode | stat.S_IEXEC)


@pytest.fixture
def world(tmp_path, monkeypatch):
    tools = tmp_path / "tools"
    state = tmp_path / "state"
    repo = tmp_path / "BagiEngine"
    for folder in (tools, state, repo):
        folder.mkdir()
    write_tool(tools, "cmake", FAKE_CMAKE)
    write_tool(tools, "ccache", FAKE_CCACHE)
    monkeypatch.chdir(repo)
    monkeypatch.setenv("PATH", f"{tools}{os.pathsep}{os.environ['PATH']}")
    monkeypatch.setenv("FAKE_STATE", str(state))
    monkeypatch.setenv("TODO_RUNS", "0")
    monkeypatch.setenv("TODO_LOGIN_FILE", str(tmp_path / "no-login.json"))
    monkeypatch.delenv("CCACHE_STATSLOG", raising=False)
    for name in ("FAKE_CONFIGURE_RC", "FAKE_BUILD_RC", "TODO_API_URL"):
        monkeypatch.delenv(name, raising=False)
    return type("World", (), {"repo": repo, "state": state, "tools": tools, "out": tmp_path / "run.json"})


def calls(world):
    path = world.state / "calls.jsonl"
    return [json.loads(text) for text in path.read_text().splitlines()] if path.exists() else []


def ninja_log(world, version=7):
    now_ns = time.time_ns()
    stale_ns = now_ns - 3600 * 10**9
    lines = [
        f"# ninja log v{version}",
        f"0\t2000\t{stale_ns}\told/stale.o\ta",
        f"0\t3000\t{now_ns}\tsrc/slow.cpp.o\tb",
        f"0\t400\t{now_ns}\tsrc/fast.cpp.o\tc",
        f"3000\t4000\t{now_ns}\tbin/App\td",
    ]
    (world.state / "ninja_log").write_text("\n".join(lines) + "\n")


def build(world, *args, extra=()):
    argv = ["build", "--preset", "p", "--save-json", str(world.out), *args]
    if extra:
        argv += ["--", *extra]
    code = runlog.main(argv)
    return code, json.loads(world.out.read_text())


def test_the_exit_code_and_the_build_arguments_pass_through(world, monkeypatch, capfd):
    ninja_log(world)
    (world.repo / "build" / "p").mkdir(parents=True)
    (world.repo / "build" / "p" / "CMakeCache.txt").write_text("")
    monkeypatch.setenv("FAKE_BUILD_RC", "3")
    code, run = build(world, "--target", "A", "B", "--verbose", extra=["-j", "4"])
    assert code == 3
    assert calls(world)[-1]["argv"] == ["--build", "--preset", "p", "--target", "A", "B", "--verbose", "-j", "4"]
    assert run["result"] == "failed" and run["failed"] == 1
    assert "building p" in capfd.readouterr().out


def test_a_good_incremental_build_records_the_steps_of_this_run_only(world):
    ninja_log(world)
    (world.repo / "build" / "p").mkdir(parents=True)
    (world.repo / "build" / "p" / "CMakeCache.txt").write_text("")
    (world.repo / "build" / "p" / ".ninja_log").write_text("# ninja log v7\n0\t1\t1\told.o\th\n")
    code, run = build(world)
    assert code == 0 and run["result"] == "passed" and run["kind"] == "build"
    assert run["passed"] == 3
    assert "mode=incremental" in run["command"] and "steps=3" in run["command"] and "configure=none" in run["command"]
    assert "targets=all" in run["command"]
    names = [item["name"] for item in run["items"]]
    assert names == ["p:src/slow.cpp.o", "p:src/fast.cpp.o", "p:bin/App"]
    assert run["repository"] == "BagiEngine"


def test_v5_logs_are_read_too(world):
    ninja_log(world, version=5)
    (world.repo / "build" / "p").mkdir(parents=True)
    (world.repo / "build" / "p" / "CMakeCache.txt").write_text("")
    assert build(world)[1]["passed"] == 3


def test_an_empty_log_before_the_build_is_a_full_build(world):
    ninja_log(world)
    (world.repo / "build" / "p").mkdir(parents=True)
    (world.repo / "build" / "p" / "CMakeCache.txt").write_text("")
    assert "mode=full" in build(world)[1]["command"]


def test_clean_first_is_a_full_build_and_is_passed_on(world):
    ninja_log(world)
    (world.repo / "build" / "p").mkdir(parents=True)
    (world.repo / "build" / "p" / "CMakeCache.txt").write_text("")
    (world.repo / "build" / "p" / ".ninja_log").write_text("# ninja log v7\n0\t1\t1\told.o\th\n")
    _, run = build(world, "--clean-first")
    assert "mode=full" in run["command"]
    assert "--clean-first" in calls(world)[-1]["argv"]


def test_a_missing_cache_configures_first_and_times_it(world):
    ninja_log(world)
    code, run = build(world)
    assert code == 0
    assert [c["argv"][:2] for c in calls(world)] == [["--preset", "p"], ["--build", "--preset"]]
    assert run["items"][0]["name"] == "p:configure"
    assert "configure=none" not in run["command"]


def test_configure_and_fresh_flags(world):
    ninja_log(world)
    (world.repo / "build" / "p").mkdir(parents=True)
    (world.repo / "build" / "p" / "CMakeCache.txt").write_text("")
    _, run = build(world, "--fresh")
    assert calls(world)[0]["argv"] == ["--preset", "p", "--fresh"]
    assert "mode=full" in run["command"]
    _, run = build(world, "--configure")
    assert calls(world)[2]["argv"] == ["--preset", "p"]


def test_a_failed_configure_is_an_error_run_without_a_build(world, monkeypatch):
    monkeypatch.setenv("FAKE_CONFIGURE_RC", "5")
    code, run = build(world)
    assert code == 5
    assert run["result"] == "error" and run["passed"] == 0
    assert [c["argv"][0] for c in calls(world)] == ["--preset"]
    assert run["items"] == [{"name": "p:configure", "durationMs": run["items"][0]["durationMs"], "result": "failed"}]


def test_ccache_counts_are_read_from_the_runs_own_log(world):
    ninja_log(world)
    (world.state / "ccache_json").write_text(json.dumps({"direct_cache_hit": 6, "preprocessed_cache_hit": 1, "cache_miss": 3}))
    _, run = build(world)
    assert "ccache=7/10 (70%)" in run["command"]
    assert calls(world)[-1]["statslog"]


def test_without_ccache_the_field_is_n_a(world, monkeypatch):
    ninja_log(world)
    (world.tools / "ccache").unlink()
    monkeypatch.setenv("PATH", str(world.tools) + os.pathsep + "/usr/bin" + os.pathsep + "/bin")
    _, run = build(world)
    assert "ccache=n/a" in run["command"]
    assert calls(world)[-1]["statslog"] is None


def test_a_failing_statslog_setup_still_runs_the_build_and_keeps_its_exit_code(world, monkeypatch):
    ninja_log(world)

    def broken(*args, **kwargs):
        raise OSError("no space left")

    monkeypatch.setattr(runlog.tempfile, "mkdtemp", broken)
    monkeypatch.setenv("FAKE_BUILD_RC", "5")
    code, run = build(world)
    assert code == 5 and run["result"] == "failed"
    assert calls(world)[-1]["argv"][0] == "--build"
    assert calls(world)[-1]["statslog"] is None
    assert "ccache=n/a" in run["command"]


def test_the_owners_own_statslog_is_left_alone(world, monkeypatch):
    ninja_log(world)
    monkeypatch.setenv("CCACHE_STATSLOG", "/owner/log")
    _, run = build(world)
    assert "ccache=n/a" in run["command"]
    assert calls(world)[-1]["statslog"] == "/owner/log"


def test_nothing_is_sent_with_runs_off_and_a_send_does_not_change_the_exit_code(world, monkeypatch):
    ninja_log(world)
    sent = []
    monkeypatch.setattr(runlog.record, "send", lambda *a, **k: sent.append(a) or "queued")
    assert runlog.main(["build", "--preset", "p"]) == 0
    assert len(sent) == 1
    monkeypatch.setattr(runlog.record, "send", lambda *a, **k: 1 / 0)
    monkeypatch.setenv("FAKE_BUILD_RC", "2")
    assert runlog.main(["build", "--preset", "p"]) == 2


def test_runs_off_starts_no_helper_and_runs_on_does(world, monkeypatch, tmp_path):
    ninja_log(world)
    helpers = []
    real = runlog.subprocess.Popen

    def popen(args, **kwargs):
        if "--helper" in args:
            helpers.append(args)
            return None
        return real(args, **kwargs)

    monkeypatch.setattr(runlog.subprocess, "Popen", popen)
    monkeypatch.setenv("TODO_API_URL", "http://x")
    assert runlog.main(["build", "--preset", "p"]) == 0
    assert helpers == []
    monkeypatch.setenv("TODO_RUNS", "1")
    assert runlog.main(["build", "--preset", "p"]) == 0
    assert len(helpers) == 1
    Path(helpers[0][-1]).unlink()
