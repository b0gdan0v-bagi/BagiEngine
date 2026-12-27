"""Tests of tools/mobile/compile_limit.py on commands that are Python one-liners, without an NDK.
Run: .venv/bin/python -m pytest tools/mobile/tests"""

import json
import os
import shlex
import subprocess
import sys
import time
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import compile_limit  # noqa: E402

LIMIT = "4321"  # a value no other wait uses, so the test can tell the waits for the compilers
HANG_LIMIT_S = 60.0  # ends a hung test only
FAST = "import pathlib, sys; pathlib.Path(sys.argv[sys.argv.index('-o') + 1]).write_text('object')"
ENDLESS = "import time; time.sleep(600)"
BROKEN = "import sys; print('a.cpp:3:1: error: no such name', file=sys.stderr); sys.exit(1)"


def entry(build: Path, name: str, code: str, *extra: str) -> dict:
    return {"directory": str(build), "file": f"/src/{name}",
            "arguments": [sys.executable, "-c", code, *extra, "-o", f"{name}.o", "-c", f"/src/{name}"]}


def write_database(build: Path, entries: list) -> Path:
    build.mkdir(parents=True, exist_ok=True)
    (build / "compile_commands.json").write_text(json.dumps(entries), encoding="utf-8")
    return build


def run(build: Path, *options: str) -> int:
    return compile_limit.main(["--build", str(build), *options])


def hanging(ready: Path) -> str:
    """A compile that says it is up and never ends."""
    return f"import pathlib, time; pathlib.Path({str(ready)!r}).write_text('up'); time.sleep(600)"


def limit_passes_once_ready(monkeypatch, ready: Path) -> None:
    """The limit of `hangs.cpp` passes once its compile has written `ready`; the other compiles are waited for without one."""
    real_wait = subprocess.Popen.wait

    def wait(self, timeout=None):
        if timeout != float(LIMIT):
            return real_wait(self, timeout)
        if not self.args[-1].endswith("hangs.cpp"):
            return real_wait(self, HANG_LIMIT_S)
        deadline = time.monotonic() + HANG_LIMIT_S
        while not (ready.exists() and ready.read_text(encoding="utf-8")) and time.monotonic() < deadline:
            time.sleep(0.05)
        raise subprocess.TimeoutExpired(self.args, timeout)

    monkeypatch.setattr(subprocess.Popen, "wait", wait)


def test_a_tree_that_compiles_in_time_passes_and_its_build_is_not_written(tmp_path, capsys):
    build = tmp_path / "build"
    as_command = entry(build, "b.cpp", FAST)
    join = subprocess.list2cmdline if os.name == "nt" else shlex.join
    as_command["command"] = join(as_command.pop("arguments"))
    write_database(build, [entry(build, "a.cpp", FAST), as_command])
    (build / "a.cpp.o").write_text("of the build", encoding="utf-8")

    assert run(build) == 0

    assert "0 over the limit, 0 failed" in capsys.readouterr().out
    assert (build / "a.cpp.o").read_text(encoding="utf-8") == "of the build"
    assert sorted(path.name for path in build.iterdir()) == ["a.cpp.o", "compile_commands.json"]


def test_a_source_over_the_limit_and_a_failed_compile_are_named_apart(tmp_path, capsys, monkeypatch):
    build = tmp_path / "build"
    ready = tmp_path / "ready"
    write_database(build, [entry(build, "fast.cpp", FAST), entry(build, "hangs.cpp", hanging(ready)), entry(build, "broken.cpp", BROKEN)])
    limit_passes_once_ready(monkeypatch, ready)

    assert run(build, "--limit", LIMIT, "--jobs", "3") == 1

    lines = capsys.readouterr().out.splitlines()
    assert [line for line in lines if line.startswith("over the limit")] == [f"over the limit of {LIMIT} s: /src/hangs.cpp"]
    assert [line for line in lines if line.startswith("failed to compile")] == [
        "failed to compile: /src/broken.cpp: a.cpp:3:1: error: no such name"]
    assert "1 over the limit, 1 failed" in lines[-1]


def alive(pid: int) -> bool:
    if os.name == "nt":  # os.kill(pid, 0) is a Ctrl+C there
        listing = subprocess.run(["tasklist", "/NH", "/FI", f"PID eq {pid}"], capture_output=True, text=True)
        return str(pid) in listing.stdout.split()
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    return True


def test_the_children_of_a_compiler_over_the_limit_are_killed_with_it(tmp_path, monkeypatch):
    build = tmp_path / "build"
    pid_file = tmp_path / "child.pid"
    driver = ("import pathlib, subprocess, sys, time; "
              f"child = subprocess.Popen([sys.executable, '-c', {ENDLESS!r}]); "
              f"pathlib.Path({str(pid_file)!r}).write_text(str(child.pid)); time.sleep(600)")
    write_database(build, [entry(build, "hangs.cpp", driver)])

    limit_passes_once_ready(monkeypatch, pid_file)

    assert run(build, "--limit", LIMIT) == 1

    child = int(pid_file.read_text(encoding="utf-8"))
    deadline = time.monotonic() + HANG_LIMIT_S
    while time.monotonic() < deadline:
        if not alive(child):
            return
        time.sleep(0.05)
    os.kill(child, 9)
    pytest.fail("the child of the killed compiler still runs")


def test_only_the_matching_sources_are_compiled(tmp_path):
    build = tmp_path / "build"
    write_database(build, [entry(build, "wanted.cpp", FAST), entry(build, "other.cpp", BROKEN)])

    assert run(build, "--match", "wanted") == 0
    assert run(build, "--match", "nothing-like-it") == 2


def test_a_missing_precompiled_header_is_one_line_before_any_compile(tmp_path, capsys):
    build = tmp_path / "build"
    pch = ("-Xclang", "-include-pch", "-Xclang", "pch/cmake_pch.hxx.pch")
    write_database(build, [entry(build, "a.cpp", BROKEN, *pch)])

    assert run(build) == 1

    captured = capsys.readouterr()
    assert captured.out == ""
    assert len(captured.err.splitlines()) == 1
    assert "build the preset first" in captured.err

    (build / "pch").mkdir()
    (build / "pch" / "cmake_pch.hxx.pch").write_bytes(b"pch")
    assert run(build) == 1
    assert "failed to compile" in capsys.readouterr().out


def test_a_folder_without_compile_commands_is_a_skip(tmp_path):
    assert run(tmp_path) == 77


@pytest.mark.parametrize("option", [("--limit", "0"), ("--jobs", "0"), ("--limit", "soon")])
def test_a_limit_or_a_job_count_that_cannot_work_is_a_bad_argument(tmp_path, option):
    with pytest.raises(SystemExit) as raised:
        run(tmp_path, *option)
    assert raised.value.code == 2
