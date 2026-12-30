"""What a tool asks of `Popen` for a process group or a detached process, and what `kill_tree` does when the system's means
work, hang, are missing or leave the process alive."""

import os
import signal
import subprocess

import pytest

import bagi_process

PID = 4242
BOUND = 3.0


class Process:
    """A child that ends when `end` is called, or on `kill` unless it is `stubborn`; keeps the bound of every wait."""

    def __init__(self, stubborn: bool = False):
        self.pid = PID
        self.stubborn = stubborn
        self.ended = self.killed = False
        self.waits: list = []

    def end(self) -> None:
        self.ended = not self.stubborn

    def wait(self, timeout=None):
        self.waits.append(timeout)
        if not self.ended:
            raise subprocess.TimeoutExpired("program", timeout)

    def poll(self):
        return 0 if self.ended else None

    def kill(self):
        self.killed = True
        self.end()


def test_windows_is_asked_for_the_callers_flags_and_the_others_for_a_group():
    assert bagi_process.group_options(5, "Windows") == {"creationflags": 5}
    assert bagi_process.group_options(system="Windows") == {"creationflags": 0}
    assert bagi_process.group_options(5, "Darwin") == {"start_new_session": True}


def test_a_detached_process_has_a_hidden_console_and_a_group_of_its_own_on_windows():
    flags = bagi_process.CREATE_NO_WINDOW | bagi_process.CREATE_NEW_PROCESS_GROUP
    assert bagi_process.detached_options("Windows") == {"creationflags": flags}
    assert bagi_process.detached_options("Linux") == {"start_new_session": True}


def test_windows_takes_the_tree_down_with_taskkill_by_its_full_path_within_the_bound():
    process, calls = Process(), []

    def taskkill(argv, **options):
        calls.append((argv, options["timeout"]))
        process.end()

    assert bagi_process.kill_tree(process, BOUND, "Windows", run=taskkill) is None
    [(argv, timeout)] = calls
    assert argv[0].endswith(os.path.join("System32", "taskkill.exe")) and argv[1:] == ["/T", "/F", "/PID", str(PID)]
    assert timeout == BOUND and process.waits == [BOUND] and not process.killed


def test_the_others_kill_the_group():
    process, calls = Process(), []

    def killpg(group, number):
        calls.append((group, number))
        process.end()

    assert bagi_process.kill_tree(process, BOUND, "Darwin", killpg=killpg) is None
    assert calls == [(PID, getattr(signal, "SIGKILL", signal.SIGTERM))] and not process.killed


@pytest.mark.parametrize("system", ["Windows", "Darwin"])
@pytest.mark.parametrize("error", [subprocess.TimeoutExpired("taskkill", BOUND), FileNotFoundError("no taskkill")])
def test_when_the_tree_cannot_be_killed_the_process_is_and_the_reason_is_returned(system, error):
    def fails(*arguments, **options):
        raise error

    process = Process()
    assert bagi_process.kill_tree(process, BOUND, system, run=fails, killpg=fails) is error
    assert process.killed and process.waits == [BOUND]


def test_a_group_that_is_gone_is_no_failure():
    def gone(group, number):
        raise ProcessLookupError

    process = Process()
    process.end()
    assert bagi_process.kill_tree(process, BOUND, "Darwin", killpg=gone) is None
    assert not process.killed


def refused(group, number):
    raise PermissionError("operation not permitted")


def test_a_refusal_for_an_ended_group_is_no_failure():
    process = Process()
    process.end()
    assert bagi_process.kill_tree(process, BOUND, "Darwin", killpg=refused) is None
    assert not process.killed


def test_a_refusal_for_a_running_group_is_returned_though_the_process_is_then_killed():
    process = Process()
    assert isinstance(bagi_process.kill_tree(process, BOUND, "Darwin", killpg=refused), PermissionError)
    assert process.killed


def test_a_process_that_survives_is_left_behind_after_bounded_waits():
    process = Process(stubborn=True)
    bagi_process.kill_tree(process, BOUND, "Darwin", killpg=lambda group, number: None)
    assert process.killed and process.poll() is None and process.waits == [BOUND, BOUND]


@pytest.mark.parametrize("stubborn", [False, True])
def test_a_caller_that_waits_itself_is_not_made_to_wait(stubborn):
    process = Process(stubborn)
    bagi_process.kill_tree(process, BOUND, "Windows", run=lambda argv, **options: None, wait=False)
    assert process.killed and process.waits == []
