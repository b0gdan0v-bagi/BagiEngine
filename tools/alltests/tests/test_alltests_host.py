"""alltests_host.py over a fake machine; the tests marked macOS-only start real processes. Run: .venv/bin/python -m pytest
tools/alltests/tests"""

import os
import subprocess
import sys
from pathlib import Path

import pytest

ALLTESTS_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ALLTESTS_DIR))

import alltests_host as host  # noqa: E402

COMMAND = ["/usr/bin/python3", "alltests.py", "--wait"]
# A real child starts slowly in the background band of a loaded machine
CHILD_TIMEOUT_S = 120
macos_only = pytest.mark.skipif(sys.platform != "darwin", reason="the background band is macOS's")


class Machine:
    """The readings `priority` gives in turn (an exception is raised), and the calls made."""

    def __init__(self, *readings, failing: tuple[str, ...] = ()):
        self.readings = list(readings)
        self.failing = failing
        self.calls: list = []
        self.environ: dict[str, str] = {}

    def priority(self, pid: int) -> int:
        assert pid == os.getpid()
        reading = self.readings.pop(0)
        if isinstance(reading, Exception):
            raise reading
        return reading

    def act(self, name: str, detail=None) -> None:
        self.calls.append(name if detail is None else (name, detail))
        if name in self.failing:
            raise OSError(f"{name} refused")

    def leave(self, command: list[str] | None = None, system: str = "Darwin") -> None:
        host.leave_background_band(command, system=system, priority=self.priority, own=lambda: self.act("own"),
                                   outside=lambda: self.act("outside"), restart=lambda again: self.act("restart", again),
                                   environ=self.environ)


def said(capsys) -> list[str]:
    return capsys.readouterr().out.splitlines()


def test_another_system_is_left_alone(capsys):
    machine = Machine()
    machine.leave(COMMAND, system="Linux")
    assert machine.calls == [] and said(capsys) == []


def test_an_ordinary_priority_is_said_and_nothing_is_changed(capsys):
    machine = Machine(31)
    machine.leave(COMMAND)
    assert machine.calls == []
    assert said(capsys) == ["alltests: priority 31, not in the background band"]


def test_a_run_the_two_calls_take_out_of_the_band_is_not_restarted(capsys):
    machine = Machine(host.BACKGROUND_PRIORITY, 31)
    machine.leave(COMMAND)
    assert machine.calls == ["own", "outside"]
    assert said(capsys) == ["alltests: priority 4 before, 31 after: left the background band"]


def test_a_run_still_in_the_band_restarts_and_its_next_self_says_the_priority_it_came_from(capsys):
    first = Machine(4, 4)
    first.leave(COMMAND)
    assert first.calls == ["own", "outside", ("restart", COMMAND)]
    assert said(capsys) == []
    second = Machine(46)
    second.environ = dict(first.environ)
    second.leave(COMMAND)
    assert second.calls == [] and second.environ == {}
    assert said(capsys) == ["alltests: priority 4 before, 46 after: left the background band by a restart through taskpolicy -a"]


def test_a_restart_that_does_not_help_is_not_repeated(capsys):
    machine = Machine(4)
    machine.environ[host.RESTARTED_VARIABLE] = f"{os.getpid()} 4"
    machine.leave(COMMAND)
    assert machine.calls == []
    assert said(capsys) == ["alltests: priority 4 before, 4 after: still in the background band"]


def test_the_restart_mark_of_another_process_does_not_count(capsys):
    machine = Machine(4, 31)
    machine.environ[host.RESTARTED_VARIABLE] = f"{os.getpid() + 1} 4"
    machine.leave(COMMAND)
    assert machine.calls == ["own", "outside"] and machine.environ == {}


def test_without_a_command_to_run_again_the_process_is_never_replaced(capsys):
    machine = Machine(4, 4)
    machine.leave()
    assert machine.calls == ["own", "outside"]
    assert said(capsys) == ["alltests: priority 4 before, 4 after: still in the background band"]


def test_every_refused_call_is_named_and_the_others_are_still_made(capsys):
    machine = Machine(4, 4, failing=("own", "outside", "restart"))
    machine.leave(COMMAND)
    assert machine.calls == ["own", "outside", ("restart", COMMAND)] and machine.environ == {}
    assert said(capsys) == ["alltests: priority 4 before, 4 after: still in the background band "
                            "(own refused; outside refused; restart refused)"]


def test_a_priority_that_cannot_be_read_is_said_and_the_calls_are_made_anyway(capsys):
    machine = Machine(OSError("no ps"), OSError("no ps"))
    machine.leave()
    assert machine.calls == ["own", "outside"]
    assert said(capsys) == ["alltests: priority unknown before, unknown after: whether it left the background band is unknown (no ps)"]


@pytest.mark.parametrize("answer", [subprocess.CompletedProcess([], 1, "", "not permitted"), FileNotFoundError("no such tool"),
                                    subprocess.TimeoutExpired("tool", 1)])
def test_a_system_tool_that_fails_neither_stops_nor_replaces_the_run(monkeypatch, capsys, answer):
    def run(*args, **kwargs):
        if isinstance(answer, Exception):
            raise answer
        return answer

    monkeypatch.setattr(host.subprocess, "run", run)
    monkeypatch.setattr(host.os, "execv", lambda *args: pytest.fail("replaced although taskpolicy does not work"))
    host.leave_background_band(COMMAND, system="Darwin", own=lambda: None, environ={})
    lines = said(capsys)
    assert len(lines) == 1 and lines[0].startswith("alltests: priority unknown before, unknown after")


def test_a_ps_that_prints_no_number_is_an_unreadable_priority(monkeypatch):
    monkeypatch.setattr(host.subprocess, "run", lambda *args, **kwargs: subprocess.CompletedProcess([], 0, "PRI\n", ""))
    with pytest.raises(OSError, match="no priority"):
        host.read_priority(os.getpid())


class Helper:
    """A fake `Popen`: how it was started and how it was ended."""

    def __init__(self, stubborn: bool = False):
        self.stubborn = stubborn
        self.started: list = []
        self.ended: list[str] = []

    def spawn(self, command: list[str], **streams):
        self.started.append((command, streams))
        return self

    def terminate(self) -> None:
        self.ended.append("terminate")

    def kill(self) -> None:
        self.ended.append("kill")

    def wait(self, timeout: float | None = None) -> int:
        self.ended.append("wait")
        if self.stubborn and "kill" not in self.ended:
            raise subprocess.TimeoutExpired("caffeinate", timeout)
        return 0


def test_a_helper_holds_off_idle_sleep_for_this_process_and_holds_none_of_its_streams():
    helper = Helper()
    with host.keep_awake(system="Darwin", spawn=helper.spawn):
        assert helper.ended == []
    null = subprocess.DEVNULL
    assert helper.started == [([host.CAFFEINATE, "-i", "-w", str(os.getpid())], {"stdin": null, "stdout": null, "stderr": null})]
    assert helper.ended == ["terminate", "wait"]


def test_the_helper_is_ended_when_the_block_raises():
    helper = Helper()
    with pytest.raises(KeyboardInterrupt):
        with host.keep_awake(system="Darwin", spawn=helper.spawn):
            raise KeyboardInterrupt
    assert helper.ended == ["terminate", "wait"]


def test_a_helper_that_does_not_end_when_asked_is_killed_and_reaped():
    helper = Helper(stubborn=True)
    with host.keep_awake(system="Darwin", spawn=helper.spawn):
        pass
    assert helper.ended == ["terminate", "wait", "kill", "wait"]


def test_a_helper_that_cannot_start_is_said_and_the_block_runs(capsys):
    def spawn(*args, **kwargs):
        raise FileNotFoundError("no such tool")

    ran = []
    with host.keep_awake(system="Darwin", spawn=spawn):
        ran.append(True)
    assert ran == [True]
    lines = said(capsys)
    assert len(lines) == 1 and lines[0].startswith("alltests: the Mac is not kept awake") and "no such tool" in lines[0]


def test_no_helper_is_started_on_another_system(capsys):
    helper = Helper()
    with host.keep_awake(system="Windows", spawn=helper.spawn):
        pass
    assert helper.started == [] and said(capsys) == []


@macos_only
def test_a_child_started_in_the_background_leaves_it_and_so_do_its_children():
    code = f"""
import os, subprocess, sys
sys.path.insert(0, {str(ALLTESTS_DIR)!r})
import alltests_host as host
own = "import os, subprocess; print(subprocess.check_output([{host.PS!r}, '-o', 'pri=', '-p', str(os.getpid())], text=True))"
def priorities():
    return host.read_priority(os.getpid()), int(subprocess.check_output([sys.executable, "-c", own], text=True))
print(*priorities())
host.leave_background_band()
print(*priorities())
"""
    done = subprocess.run([host.TASKPOLICY, "-b", sys.executable, "-B", "-c", code], capture_output=True, text=True, check=True,
                          timeout=CHILD_TIMEOUT_S)
    before, line, after = done.stdout.splitlines()
    assert all(int(value) <= host.BACKGROUND_PRIORITY for value in before.split()), done.stdout
    assert "left the background band" in line
    assert all(int(value) > host.BACKGROUND_PRIORITY for value in after.split()), done.stdout


@macos_only
def test_a_restart_keeps_the_pid_which_the_lock_of_a_run_holds():
    code = f"""
import os, sys
sys.path.insert(0, {str(ALLTESTS_DIR)!r})
import alltests_host as host
print(os.getpid())
host.restart_as_application([sys.executable, "-c", "import os; print(os.getpid())"])
"""
    done = subprocess.run([sys.executable, "-B", "-c", code], capture_output=True, text=True, check=True, timeout=CHILD_TIMEOUT_S)
    first, second = done.stdout.split()
    assert first == second
