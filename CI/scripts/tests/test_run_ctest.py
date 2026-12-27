"""run_ctest.py with a fake `ctest` script and a stub for the scan: no real hang is made."""

import os
import signal
import stat
import subprocess
import sys
import time
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import run_ctest  # noqa: E402
import stuck_processes  # noqa: E402

pytestmark = pytest.mark.skipif(sys.platform == "win32", reason="the fake ctest is a sh script")

FAKE_EXIT_0 = '#!/bin/sh\necho "args: $*"\necho "folder: $(pwd -P)"\nexit 0\n'
FAKE_EXIT_3 = '#!/bin/sh\necho "1 test failed" >&2\nexit 3\n'
FAKE_SLEEP = '#!/bin/sh\necho started\nsleep 30\nexit 0\n'
HANG_LIMIT_S = 60.0  # ends a hung test only
STUCK = stuck_processes.Stuck(4242, 1, "UE", 3725, "build/macos-debug/bin/DemoTests --gtest_filter=A.*")


def fake_ctest(tmp_path: Path, body: str) -> str:
    path = tmp_path / "ctest"
    path.write_text(body, encoding="utf-8", newline="\n")
    path.chmod(path.stat().st_mode | stat.S_IXUSR)
    return str(path)


def never_scan(_root):
    raise AssertionError("the scan runs only after a deadline")


def test_the_exit_code_of_ctest_and_its_arguments_and_folder_pass_through(tmp_path, capfd):
    ctest = fake_ctest(tmp_path, FAKE_EXIT_0)
    assert run_ctest.main(["--ctest", ctest, "--root", str(tmp_path), "--", "--preset", "macos-debug", "-R", "A B"],
                          scan=never_scan) == 0
    out = capfd.readouterr().out
    assert "args: --preset macos-debug -R A B" in out
    assert f"folder: {tmp_path.resolve()}" in out


def test_a_failing_ctest_keeps_its_code(tmp_path, capfd):
    ctest = fake_ctest(tmp_path, FAKE_EXIT_3)
    assert run_ctest.main(["--ctest", ctest, "--root", str(tmp_path), "--"], scan=never_scan) == 3
    assert "1 test failed" in capfd.readouterr().err


def test_a_deadline_kills_the_group_and_exits_124_when_nothing_is_stuck(tmp_path, capfd):
    ctest = fake_ctest(tmp_path, FAKE_SLEEP)
    scanned = []
    code = run_ctest.main(["--ctest", ctest, "--root", str(tmp_path), "--deadline", "1", "--"],
                          scan=lambda root: scanned.append(root) or [])
    assert code == run_ctest.EXIT_DEADLINE
    assert scanned == [tmp_path.resolve()]
    assert "the deadline of 1 s passed" in capfd.readouterr().err


def test_a_deadline_with_stuck_children_names_them_and_exits_125(tmp_path, capfd):
    ctest = fake_ctest(tmp_path, FAKE_SLEEP)
    code = run_ctest.main(["--ctest", ctest, "--root", str(tmp_path), "--deadline", "1", "--"], scan=lambda root: [STUCK])
    assert code == run_ctest.EXIT_STUCK
    err = capfd.readouterr().err
    assert "stuck: 4242 01:02:05 build/macos-debug/bin/DemoTests --gtest_filter=A.*" in err
    assert "only a reboot" in err


def test_the_killed_ctest_leaves_no_child_of_its_group(tmp_path, monkeypatch):
    pid_file = tmp_path / "child.pid"
    ctest = fake_ctest(tmp_path, f'#!/bin/sh\nsleep 600 &\necho $! > "{pid_file}"\nwait\n')
    deadline = 4321.0  # a value no other wait of the script uses
    real_wait = subprocess.Popen.wait

    def wait(self, timeout=None):
        if timeout != deadline:
            return real_wait(self, timeout)
        wait_for_pid(pid_file)  # the deadline passes once ctest has its child
        raise subprocess.TimeoutExpired(self.args, timeout)

    monkeypatch.setattr(subprocess.Popen, "wait", wait)
    code = run_ctest.main(["--ctest", ctest, "--root", str(tmp_path), "--deadline", str(deadline), "--"], scan=lambda root: [])
    assert code == run_ctest.EXIT_DEADLINE
    child = wait_for_pid(pid_file)
    try:
        assert wait_until_gone(child)
    finally:
        if not pid_is_gone(child):
            os.kill(child, signal.SIGKILL)


def test_a_missing_ctest_and_a_bad_deadline_are_errors(tmp_path):
    assert run_ctest.main(["--ctest", str(tmp_path / "nope"), "--root", str(tmp_path), "--"], scan=never_scan) == run_ctest.EXIT_ERROR
    assert run_ctest.main(["--ctest", "ctest", "--deadline", "0", "--"], scan=never_scan) == run_ctest.EXIT_ERROR


def test_a_ctest_killed_by_a_signal_gives_128_plus_the_signal(tmp_path):
    ctest = fake_ctest(tmp_path, "#!/bin/sh\nkill -9 $$\n")
    assert run_ctest.main(["--ctest", ctest, "--root", str(tmp_path), "--"], scan=never_scan) == 128 + signal.SIGKILL


def pid_is_gone(pid: int) -> bool:
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return True
    return False


def wait_until_gone(pid: int) -> bool:
    until = time.monotonic() + HANG_LIMIT_S
    while time.monotonic() < until and not pid_is_gone(pid):
        time.sleep(0.05)
    return pid_is_gone(pid)


def start_wrapper(script: Path, ctest: str, root: Path, signum: int, disposition) -> subprocess.Popen:
    """The script in a process of its own that starts with `disposition` for `signum`, whatever the test run itself inherited."""
    return subprocess.Popen([sys.executable, str(script), "--ctest", ctest, "--root", str(root), "--"], stderr=subprocess.PIPE,
                            text=True, preexec_fn=lambda: signal.signal(signum, disposition))


def wait_for_pid(pid_file: Path) -> int:
    until = time.monotonic() + HANG_LIMIT_S
    while time.monotonic() < until and not (pid_file.exists() and pid_file.read_text().strip()):
        time.sleep(0.05)
    return int(pid_file.read_text().strip())


def test_an_ignored_hangup_stays_ignored_and_ctest_runs_to_its_end(tmp_path):
    pid_file, release = tmp_path / "ctest.pid", tmp_path / "release"
    ctest = fake_ctest(tmp_path, f'#!/bin/sh\necho $$ > "{pid_file}"\nwhile [ ! -f "{release}" ]; do sleep 0.05; done\nexit 3\n')
    wrapper = start_wrapper(Path(run_ctest.__file__), ctest, tmp_path, signal.SIGHUP, signal.SIG_IGN)
    try:
        wait_for_pid(pid_file)
        wrapper.send_signal(signal.SIGHUP)
        release.touch()  # the signal is already pending: a script that heeds it cannot end with the code of ctest
        assert wrapper.wait(timeout=HANG_LIMIT_S) == 3
    finally:
        release.touch()
        if wrapper.poll() is None:
            wrapper.kill()


@pytest.mark.parametrize("name", ["SIGTERM", "SIGHUP"])  # names: Windows, where the module is skipped, has no SIGHUP to read here
def test_a_signal_to_the_script_kills_ctest_and_its_group(tmp_path, name):
    signum = getattr(signal, name)
    pid_file = tmp_path / "ctest.pid"
    ctest = fake_ctest(tmp_path, f'#!/bin/sh\necho $$ > "{pid_file}"\nsleep 60\n')
    script = Path(run_ctest.__file__)
    wrapper = start_wrapper(script, ctest, tmp_path, signum, signal.SIG_DFL)
    fake_pid = None
    try:
        fake_pid = wait_for_pid(pid_file)
        wrapper.send_signal(signum)
        assert wrapper.wait(timeout=HANG_LIMIT_S) == 128 + signum
        assert signum.name in wrapper.stderr.read()
        assert wait_until_gone(fake_pid)
    finally:
        if wrapper.poll() is None:
            wrapper.kill()
        if fake_pid is not None and not pid_is_gone(fake_pid):
            os.kill(fake_pid, signal.SIGKILL)
