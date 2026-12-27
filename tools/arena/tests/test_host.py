"""What the runner asks of the OS. Locks and processes are real; what only one system has is reached on every system through
injected calls, and the calls of Windows also run for real there."""

import os
import subprocess
import sys
from pathlib import Path

import pytest

import arena_host
import arena_run
from conftest import ARENA_DIR, process_alive, wait_until

WINDOWS_ONLY = pytest.mark.skipif(os.name != "nt", reason="calls of Windows")
# Every process these tests start ends by itself, whatever becomes of the test.
LIFE_SECONDS = 60
# Of one that a test waits to see killed: longer than the wait, which it must not end inside by itself.
CHILD_SECONDS = 5 * LIFE_SECONDS

IMPORTS = f"""
import os, subprocess, sys, time
from pathlib import Path
sys.path.insert(0, {str(ARENA_DIR)!r})
import arena_host
folder = Path(sys.argv[1])

def wait_for(name):
    deadline = time.monotonic() + {LIFE_SECONDS}
    while not (folder / name).exists() and time.monotonic() < deadline:
        time.sleep(0.05)
"""
# Holds a lock and writes to its stderr before and after others have written to the same file, until it is told to end.
HOLDS = IMPORTS + """
arena_host.append_errors(folder / "log.txt")
with arena_host.FileLock(folder / "held.lock") as lock:
    assert lock.take()
    print("before", file=sys.stderr, flush=True)
    (folder / "holding").write_text(str(os.getpid()))
    wait_for("write")
    print("after ünï", file=sys.stderr, flush=True)
    (folder / "wrote").write_text("")
    wait_for("end")
"""
STARTS_DETACHED = IMPORTS + """
arena_host.start_detached([sys.executable, str(folder / "holds.py"), str(folder)], folder, folder / "log.txt")
print("started")
"""
# A program with a program of its own.
HAS_A_CHILD = IMPORTS + f"""
child = subprocess.Popen([sys.executable, "-c", "import time; time.sleep({CHILD_SECONDS})"])
(folder / "child.tmp").write_text(str(child.pid))
os.replace(folder / "child.tmp", folder / "child")
time.sleep({LIFE_SECONDS})
"""


def script(folder: Path, name: str, code: str) -> list[str]:
    (folder / name).write_text(code, encoding="utf-8")
    return [sys.executable, str(folder / name), str(folder)]


def test_a_lock_of_a_process_is_held_until_the_process_is_gone(tmp_path):
    lock = tmp_path / "held.lock"
    process = subprocess.Popen(script(tmp_path, "holds.py", HOLDS), stderr=subprocess.DEVNULL, **arena_host.portion_options())
    try:
        wait_until((tmp_path / "holding").exists, "the lock to be taken")
        assert arena_host.is_held(lock)
        assert not arena_host.FileLock(lock).take(wait=0.1)
    finally:
        arena_host.kill_tree(process)
    wait_until(lambda: not arena_host.is_held(lock), "the lock of a killed process to be free")
    with arena_host.FileLock(lock) as mine:
        assert mine.take()
        assert arena_host.is_held(lock) and not arena_host.FileLock(lock).take()
    assert not arena_host.is_held(lock)
    assert lock.read_bytes() == b""


def test_a_lock_without_a_file_is_held_by_nobody_and_asking_writes_nothing(tmp_path):
    assert not arena_host.is_held(tmp_path / "none.lock")
    assert list(tmp_path.iterdir()) == []


def test_a_detached_process_keeps_nothing_of_its_starter(tmp_path):
    script(tmp_path, "holds.py", HOLDS)
    arena_run.append_log(tmp_path, "made")
    try:
        # A process that had the starter's pipes would keep this waiting until it ends itself, and its lock would be free.
        done = subprocess.run(script(tmp_path, "starts.py", STARTS_DETACHED), capture_output=True, timeout=LIFE_SECONDS * 2)
        assert done.returncode == 0 and done.stdout.strip() == b"started", done.stderr
        wait_until((tmp_path / "holding").exists, "the detached process")
        assert arena_host.is_held(tmp_path / "held.lock")
        arena_run.append_log(tmp_path, "between")
        (tmp_path / "write").write_text("")
        wait_until((tmp_path / "wrote").exists, "the second line")
        arena_run.append_log(tmp_path, "last")
    finally:
        (tmp_path / "write").write_text("")
        (tmp_path / "end").write_text("")
    wait_until(lambda: not arena_host.is_held(tmp_path / "held.lock"), "the detached process to end")
    lines = (tmp_path / "log.txt").read_text(encoding="utf-8").splitlines()
    assert [line.split(" ", 2)[-1] if line.startswith("2") else line for line in lines] == ["made", "before", "between", "after ünï", "last"]


def test_a_stopped_portion_ends_with_what_it_started(tmp_path):
    child = tmp_path / "child"
    assert arena_host.run_portion(script(tmp_path, "program.py", HAS_A_CHILD), tmp_path, child.exists) is None
    pid = int(child.read_text())
    wait_until(lambda: not process_alive(pid), "the program's own program to end")


class Recorded:
    """Stands for `Popen`: keeps what it was asked to start and refuses the first `refusals` times."""

    def __init__(self, refusals: int = 0):
        self.calls = []
        self.refusals = refusals

    def __call__(self, argv, **options):
        self.calls.append((argv, options))
        if len(self.calls) <= self.refusals:
            raise PermissionError("the job does not let go")
        return "process"


def test_a_detached_start_on_windows_leaves_the_job_when_the_job_lets_it(tmp_path):
    spawn = Recorded()
    assert arena_host.start_detached(["program"], tmp_path, tmp_path / "log.txt", "Windows", spawn) == "process"
    options = spawn.calls[0][1]
    # Normal, whatever the starter's: the worker lowers its own once it is up
    quiet = arena_host.CREATE_NO_WINDOW | arena_host.CREATE_NEW_PROCESS_GROUP | arena_host.NORMAL_PRIORITY_CLASS
    assert len(spawn.calls) == 1 and options["creationflags"] == quiet | arena_host.CREATE_BREAKAWAY_FROM_JOB
    assert (options["stdin"], options["stdout"]) == (subprocess.DEVNULL, subprocess.DEVNULL)
    assert options["stderr"].name == str(tmp_path / "log.txt")
    refused = Recorded(refusals=1)
    assert arena_host.start_detached(["program"], tmp_path, tmp_path / "log.txt", "Windows", refused) == "process"
    assert [options["creationflags"] for _, options in refused.calls] == [quiet | arena_host.CREATE_BREAKAWAY_FROM_JOB, quiet]


def test_a_detached_start_elsewhere_is_a_session_of_its_own(tmp_path):
    spawn = Recorded()
    arena_host.start_detached(["program"], tmp_path, tmp_path / "log.txt", "Darwin", spawn)
    options = spawn.calls[0][1]
    assert options["start_new_session"] and "creationflags" not in options
    assert (options["stdin"], options["stdout"]) == (subprocess.DEVNULL, subprocess.DEVNULL)


def test_a_portion_is_quiet_and_low_on_windows_and_a_group_elsewhere():
    assert arena_host.portion_options("Windows") == {"creationflags": arena_host.CREATE_NO_WINDOW | arena_host.BELOW_NORMAL_PRIORITY_CLASS}
    assert arena_host.portion_options("Darwin") == {"start_new_session": True}


@WINDOWS_ONLY
def test_the_flags_are_those_of_windows():
    for name in ("CREATE_NEW_PROCESS_GROUP", "NORMAL_PRIORITY_CLASS", "BELOW_NORMAL_PRIORITY_CLASS", "CREATE_BREAKAWAY_FROM_JOB",
                 "CREATE_NO_WINDOW"):
        assert getattr(arena_host, name) == getattr(subprocess, name)


class Process:
    """A process that ends when its tree is ended, or only when it is killed itself."""

    pid = 4242

    def __init__(self):
        self.ended = False
        self.killed = False

    def wait(self, timeout=None):
        if not self.ended:
            raise subprocess.TimeoutExpired("program", timeout)

    def poll(self):
        return 0 if self.ended else None

    def kill(self):
        self.killed = self.ended = True


def test_the_tree_of_a_process_is_ended_by_the_means_of_the_system():
    process, calls = Process(), []

    def taskkill(argv, **options):
        calls.append(argv)
        process.ended = True

    arena_host.kill_tree(process, "Windows", run=taskkill)
    assert calls[0][0].endswith("taskkill.exe") and calls[0][1:] == ["/T", "/F", "/PID", "4242"] and not process.killed

    process, groups = Process(), []

    def killpg(group, number):
        groups.append(group)
        process.ended = True

    arena_host.kill_tree(process, "Darwin", killpg=killpg)
    assert groups == [4242] and not process.killed


@pytest.mark.parametrize("system", ["Windows", "Darwin"])
def test_a_tree_that_cannot_be_ended_loses_the_process(system):
    def refuses(*arguments, **options):
        raise OSError("no")

    process = Process()
    arena_host.kill_tree(process, system, run=refuses, killpg=refuses)
    assert process.killed


def test_windows_is_asked_to_stay_awake_for_the_block_only():
    asked, lines = [], []

    def set_state(flags):
        asked.append(flags)
        return 1

    with pytest.raises(KeyError):
        with arena_host.keep_awake(lines.append, "Windows", set_state=set_state):
            assert asked == [arena_host.ES_CONTINUOUS | arena_host.ES_SYSTEM_REQUIRED]
            raise KeyError()
    assert asked[1:] == [arena_host.ES_CONTINUOUS] and lines == []


def test_a_pc_that_cannot_be_kept_awake_costs_a_line():
    def refuses(flags):
        return 0

    def fails(flags):
        raise OSError("no such call")

    for set_state, said in ((refuses, "Windows refused"), (fails, "no such call")):
        lines, ran = [], []
        with arena_host.keep_awake(lines.append, "Windows", set_state=set_state):
            ran.append(True)
        assert ran and len(lines) == 1 and lines[0].startswith("arena:") and said in lines[0]


class Helper:
    def __init__(self, argv, **options):
        self.argv, self.ended = argv, False

    def terminate(self):
        self.ended = True

    def wait(self, timeout=None):
        return 0


def test_a_mac_is_kept_awake_by_a_helper_that_ends_with_the_block():
    helpers, lines = [], []

    def spawn(argv, **options):
        helpers.append(Helper(argv, **options))
        return helpers[-1]

    with arena_host.keep_awake(lines.append, "Darwin", spawn=spawn):
        assert not helpers[0].ended
    assert helpers[0].argv[1:] == ["-i", "-w", str(os.getpid())] and helpers[0].ended and lines == []

    def fails(argv, **options):
        raise OSError("no helper")

    with arena_host.keep_awake(lines.append, "Darwin", spawn=fails):
        pass
    assert len(lines) == 1 and lines[0].startswith("arena:") and "no helper" in lines[0]


def test_another_system_is_asked_nothing():
    def never(*arguments, **options):
        raise AssertionError()

    lines = []
    with arena_host.keep_awake(lines.append, "Linux", set_state=never, spawn=never):
        pass
    assert lines == []


@WINDOWS_ONLY
def test_windows_takes_the_request_and_gives_it_back():
    returned, lines = [], []

    def recorded(flags):
        returned.append(arena_host._set_execution_state(flags))
        return returned[-1]

    with arena_host.keep_awake(lines.append, set_state=recorded):
        pass
    # Each answer is the state before the call: the second one is what the first had asked for.
    assert lines == [] and returned[0] and returned[1] == arena_host.ES_CONTINUOUS | arena_host.ES_SYSTEM_REQUIRED


def test_the_load_on_windows_is_between_two_samples():
    # idle, kernel (the idle time included), user
    answers = iter([(100, 200, 100), (125, 260, 140), (125, 260, 140), (125, 360, 140)])
    load = arena_host.CpuLoad("Windows", times=lambda: next(answers))
    assert load.sample() is None
    assert load.sample() == 75.0
    assert load.sample() is None  # no time has passed
    assert load.sample() == 100.0


def test_the_load_on_a_mac_is_that_of_all_processes_over_the_processors():
    answers = iter([" 50.0\n 30,0\n  0.0\n", "900.0\n", "", "nonsense"])
    commands = []

    def call(command):
        commands.append(command)
        return next(answers)

    load = arena_host.CpuLoad("Darwin", call=call, processors=lambda: 2)
    assert [load.sample() for _ in range(4)] == [40.0, 100.0, None, None]
    assert commands[0] == [arena_host.PS, "-A", "-o", "%cpu="]


@pytest.mark.parametrize("system", ["Windows", "Darwin", "Linux"])
def test_a_load_that_cannot_be_read_is_unknown(system):
    def fails(*arguments):
        raise OSError("no")

    load = arena_host.CpuLoad(system, times=fails, call=fails)
    assert load.sample() is None and load.sample() is None


@WINDOWS_ONLY
def test_windows_tells_its_load():
    load = arena_host.CpuLoad()
    load.sample()
    value = wait_until(lambda: [found for found in [load.sample()] if found is not None], "a load")[0]
    assert 0.0 <= value <= 100.0


def test_a_mac_leaves_the_background_band_and_says_so_in_the_log():
    priorities = iter([4, 4])
    lines, restarted, environ = [], [], {}
    arena_host.leave_background_band(["python", "worker"], lines.append, "Darwin", priority=lambda pid: next(priorities),
                                     own=lambda: None, outside=lambda: None, restart=restarted.append, environ=environ)
    assert restarted == [["python", "worker"]] and lines == []
    # The process that took its place, with the same pid
    arena_host.leave_background_band(["python", "worker"], lines.append, "Darwin", priority=lambda pid: 31, restart=restarted.append,
                                     environ=environ)
    assert len(restarted) == 1 and len(lines) == 1 and lines[0].startswith("arena: priority 4 before, 31 after")


def test_only_a_mac_has_a_background_band():
    def never(*arguments):
        raise AssertionError()

    arena_host.leave_background_band(["python"], never, "Windows", priority=never)


def test_a_process_lowers_its_own_priority_by_the_means_of_the_system():
    steps, classes, lines = [], [], []
    arena_host.lower_priority(lines.append, "Darwin", nice=steps.append, set_class=classes.append)
    assert steps == [arena_host.NICE_STEP] and classes == []
    arena_host.lower_priority(lines.append, "Windows", nice=steps.append, set_class=classes.append)
    assert steps == [arena_host.NICE_STEP] and classes == [arena_host.BELOW_NORMAL_PRIORITY_CLASS] and lines == []

    def refuses(value):
        raise OSError("not allowed")

    arena_host.lower_priority(lines.append, "Darwin", nice=refuses)
    arena_host.lower_priority(lines.append, "Windows", set_class=refuses)
    assert len(lines) == 2 and all("not allowed" in line for line in lines)


@pytest.mark.parametrize("processors, threads", [(14, 12), (3, 1), (1, 1), (None, 1)])
def test_a_run_leaves_two_processors_to_the_owner(processors, threads):
    assert arena_host.default_threads(lambda: processors) == threads
