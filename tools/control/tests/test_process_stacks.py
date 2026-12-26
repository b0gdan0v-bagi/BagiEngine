"""The threads of a process that did not exit: process_stacks.py and AppProcess.stop."""

import subprocess
import sys
import time

import pytest

import process_stacks
from app_process import AppProcess, process_stacks as stacks_of

# The venv's python.exe on Windows is a launcher that runs the interpreter as a child of its own
PYTHON = getattr(sys, "_base_executable", sys.executable)
SLEEPER = [PYTHON, "-c", "import time; print('up', flush=True); time.sleep(60)"]
SHORT_TIMEOUT = 0.5
EXIT_CODE = 3

needs_tool = pytest.mark.skipif(not process_stacks.has_tool(), reason=process_stacks.NO_TOOL_LINE)


def wait_until_up(process: AppProcess) -> None:
    deadline = time.monotonic() + 30
    while "up" not in process.log_tail():
        assert time.monotonic() < deadline, "the child did not start"
        time.sleep(0.05)


@needs_tool
def test_the_dump_of_a_sleeping_process_has_a_thread_and_a_frame():
    child = subprocess.Popen(SLEEPER, stdout=subprocess.PIPE)
    try:
        assert child.stdout.readline().strip() == b"up"
        dump = stacks_of(child.pid)
    finally:
        child.kill()
        child.wait()
        child.stdout.close()
    if sys.platform == "win32":
        assert "thread " in dump and "ntdll.dll!" in dump, dump
    else:
        assert "Thread_" in dump, dump


@pytest.mark.skipif(sys.platform != "win32", reason="only dbghelp needs the module list of the process")
def test_a_process_that_is_ending_is_said_to_be_so_instead_of_failing_the_walker():
    child = subprocess.Popen([PYTHON, "-c", "pass"])
    child.wait()  # its handle, which `child` holds, keeps the pid: a process whose modules are gone
    dump = stacks_of(child.pid)
    assert "it is ending" in dump and "Traceback" not in dump, dump


def test_an_app_killed_at_the_limit_is_reported_as_killed_with_its_threads():
    process = AppProcess(SLEEPER)
    process.start()
    wait_until_up(process)
    process.stop(SHORT_TIMEOUT)
    assert process.killed_after == SHORT_TIMEOUT
    report = process.exit_report("the game")
    assert report.startswith(f"the game did not exit within {SHORT_TIMEOUT} s after quit and was killed")
    if sys.platform == "win32":
        assert "ntdll.dll!" in report, report


def test_an_app_that_exits_by_itself_is_reported_by_its_code_alone():
    process = AppProcess([PYTHON, "-c", f"import sys; sys.exit({EXIT_CODE})"])
    process.start()
    process.stop(30)
    assert process.killed_after is None
    assert process.exit_report() == f"the app exited with code {EXIT_CODE} after quit"
