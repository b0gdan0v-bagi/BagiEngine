"""The background worker, the queue and the commands, with real processes: the command line as the service's agent calls it,
the runs of the invented game and portions that last until a test lets them end (`tests/invented/program.py`, `--gate`)."""

import contextlib
import ctypes
import gzip
import json
import os
import signal
import subprocess
import sys
import threading
import time
from pathlib import Path

import pytest

import arena_host
import arena_project
import arena_run
import arena_worker
from arena_api import ArenaError
from conftest import ARENA_DIR, WAIT_SECONDS, InventedGame, compare_task, journal_of, process_alive, results_of, sweep_task, wait_until

ARENA = str(ARENA_DIR / "arena.py")
PORTION_SEEDS = 20  # of a `compare` task of two players of the invented game
FIRST, SECOND, THIRD = (1000 + number * PORTION_SEEDS for number in range(3))


def end_process(pid: int) -> None:
    """Ends a process a test has started, from outside and without a word to it; on Windows with what it started."""
    if os.name == "nt":
        taskkill = os.path.join(os.environ["SystemRoot"], "System32", "taskkill.exe")
        subprocess.run([taskkill, "/T", "/F", "/PID", str(pid)], capture_output=True, check=False, timeout=WAIT_SECONDS)
    else:
        os.kill(pid, signal.SIGKILL)


def wait_looked_again(*runs) -> None:
    """Until each run's worker has written its state twice. Its heartbeats are further apart than a waiting worker's looks at
    the queue, so one that was going to take the PC has done so."""
    for run in runs:
        for _ in range(2):
            written = run.status()["updatedAt"]
            wait_until(lambda: run.status()["updatedAt"] != written, f"a new state of {run.id}")


class Gate:
    """Where the portions of a task wait until the test lets them end."""

    def __init__(self, folder: Path):
        folder.mkdir(parents=True)
        self.folder = folder

    def task(self, portions: int = 2, **changes) -> dict:
        """A task of `portions` portions from `FIRST` on that wait here."""
        ranges = [{"name": "only", "first": FIRST, "seeds": portions * PORTION_SEEDS}]
        return compare_task(ranges=ranges, verdict=None, gate=str(self.folder), **changes)

    def started(self, first: int | str = FIRST) -> bool:
        return (self.folder / f"{first}.started").exists()

    def wait_started(self, first: int | str = FIRST) -> dict:
        """The process and the threads of the portion from `first`, or of the case of that mark, once it is in flight."""
        path = self.folder / f"{first}.started"
        wait_until(path.exists, f"the portion from {first}")
        return json.loads(arena_host.read_text(path))

    def open(self, first: int | str | None = None) -> None:
        (self.folder / ("open" if first is None else f"{first}.open")).write_text("", encoding="utf-8")

    def processes(self) -> list[int]:
        return [json.loads(arena_host.read_text(path))["pid"] for path in self.folder.glob("*.started")]


@pytest.fixture
def gates(tmp_path):
    """Makes gates; afterwards every one is opened and no portion that came to it is left."""
    made = []

    def make(name: str = "gate") -> Gate:
        made.append(Gate(tmp_path / "gates" / name))
        return made[-1]

    yield make
    for gate in made:
        gate.open()
    for gate in made:
        for pid in gate.processes():
            wait_until(lambda: not process_alive(pid), f"the portion's process {pid}")


@pytest.fixture(autouse=True)
def no_worker_left(isolation, gates):
    """Ends every worker of the test's runs: by `stop`'s own means, and from outside the one that does not follow."""
    yield
    folders = [folder for game in arena_project.arena_home().glob("*") for folder in arena_worker.run_folders(game)]
    for folder in folders:
        if (folder / "control.json").exists():
            arena_host.write_atomic(folder / "control.json", '{"want": "stop"}')
    for folder in folders:
        lock = folder / arena_worker.ALIVE_LOCK
        with contextlib.suppress(AssertionError):
            wait_until(lambda: not arena_host.is_held(lock), "a worker to end")
        if arena_host.is_held(lock):  # held, so the pid of the state is still that of this test's worker
            end_process(arena_worker.read_status(folder)["pid"])
        wait_until(lambda: not arena_host.is_held(lock), f"the worker of {folder.name} to end")


def command(game: InventedGame, *arguments) -> subprocess.CompletedProcess:
    return subprocess.run([sys.executable, ARENA, "--root", str(game.root), *map(str, arguments)], capture_output=True,
                          timeout=WAIT_SECONDS * 2)


def done(game: InventedGame, *arguments) -> str:
    """The output of a command that must succeed."""
    result = command(game, *arguments)
    assert result.returncode == 0, result.stdout + result.stderr
    return result.stdout.decode("utf-8")


def refused(game: InventedGame, *arguments) -> str:
    result = command(game, *arguments)
    assert result.returncode == 2, result.stdout + result.stderr
    return result.stderr.decode("utf-8")


class Run:
    def __init__(self, game: InventedGame, run: str):
        self.game, self.id = game, run
        self.folder = arena_project.arena_home() / game.block["app"] / run

    def status(self) -> dict:
        return arena_worker.read_status(self.folder)

    def state(self) -> str:
        return self.status()["state"]

    def wait(self, state: str) -> dict:
        def reached():
            status = self.status()
            assert status["state"] != "failed" or state == "failed", status["error"] + "\n" + self.log()
            return status if status["state"] == state else None

        return wait_until(reached, f"the run {self.id} to be {state}")

    def wait_gone(self) -> None:
        """Until the worker's process holds nothing: a run says how it ended shortly before."""
        wait_until(lambda: not arena_host.is_held(self.folder / arena_worker.ALIVE_LOCK), f"the worker of {self.id} to end")

    def log(self) -> str:
        return (self.folder / "log.txt").read_text(encoding="utf-8")

    def files(self) -> tuple:
        return tuple((self.folder / name).read_bytes() for name in ("state.json", "control.json"))

    def do(self, name: str, *arguments) -> str:
        return done(self.game, name, self.id, *arguments)

    def refuses(self, name: str, *arguments) -> str:
        return refused(self.game, name, self.id, *arguments)


def start(game: InventedGame, task: dict, name: str = "task", *arguments) -> Run:
    game.write_task(name, task)
    output = done(game, "start", name, *arguments)
    run = Run(game, output.strip())
    assert output.splitlines() == [run.id] and run.id.startswith(f"{name}-")
    return run


def uninterrupted(game: InventedGame, run: Run) -> tuple:
    """What the same task gives when nothing stops it, played in this process."""
    folder = arena_run.create(game.catalog(), arena_run.read_info(run.folder)["name"])
    arena_run.execute(folder)
    return results_of(folder)


def second_game(tmp_path) -> InventedGame:
    game = InventedGame(tmp_path / "second")
    game.block["app"] = "other"
    game.write_rules()
    return game


def pc_is_free() -> bool:
    return not arena_host.is_held(arena_project.arena_home() / arena_worker.PC_LOCK)


def test_a_started_run_plays_to_its_end_in_the_background(game):
    run = start(game, compare_task(title="Прогон ünï"))
    status = run.wait("done")
    run.wait_gone()
    assert pc_is_free()
    assert status["run"] == run.id and status["task"] == "task" and status["error"] is None
    assert status["progress"] == 1.0 and status["stage"] == {"name": "side", "index": 2, "count": 2}
    assert [table["title"] for table in status["tables"]] and status["tables"][0]["rows"]
    assert status["speed"]["value"] > 0 and status["speed"]["unit"] == "plays/s"
    assert status["etaSeconds"] is None and status["cpuPercent"] is None
    assert status["threads"] == arena_host.default_threads()
    assert status["startedAt"].endswith("Z") and status["updatedAt"] >= status["startedAt"]
    speed = json.loads((run.folder.parent / "speed.json").read_text(encoding="utf-8"))
    assert speed["value"] > 0 and speed["unit"] == "plays/s"
    log = run.log()
    assert log.index("queued") < log.index("started") < log.index("done")
    assert results_of(run.folder) == uninterrupted(game, run)


def test_a_run_is_played_by_the_copy_of_the_runner_in_its_folder(game, gates):
    gate = gates()
    run = start(game, gate.task())
    gate.wait_started()
    assert arena_worker.worker_argv(run.folder)[1] == str(run.folder / "tool" / "arena" / "arena.py")
    # What controls a run needs no adapter: one that is broken in the checkout cannot keep a run going.
    game.adapter_file.write_text("broken(", encoding="utf-8")
    run.do("stop")
    assert run.state() == "stopped"


def test_one_run_of_the_pc_plays_at_a_time_in_the_order_of_the_starts(game, gates, tmp_path):
    other = second_game(tmp_path)
    first_gate, second_gate, third_gate = gates("a"), gates("b"), gates("c")
    first = start(game, first_gate.task(portions=1), "a")
    first_gate.wait_started()
    second = start(other, second_gate.task(portions=1), "b")
    third = start(game, third_gate.task(portions=1), "c")
    wait_looked_again(second, third)
    assert [run.state() for run in (first, second, third)] == ["running", "queued", "queued"]
    assert not second_gate.started() and not third_gate.started()
    assert second.status()["progress"] == 0.0 and second.status()["speed"] is None
    first_gate.open()
    second_gate.wait_started()
    assert first.state() == "done" and third.state() == "queued" and not third_gate.started()
    second_gate.open()
    third_gate.wait_started()
    third_gate.open()
    third.wait("done")
    assert second.state() == "done"


def test_a_run_paused_in_the_queue_is_passed_over_and_keeps_its_place(game, gates):
    made = {name: gates(name) for name in "abcd"}
    runs = {"a": start(game, made["a"].task(portions=1), "a")}
    made["a"].wait_started()
    for name in "bc":
        runs[name] = start(game, made[name].task(portions=1), name)
    runs["b"].do("pause")
    runs["b"].wait("paused")
    made["a"].open()
    made["c"].wait_started()
    assert runs["b"].state() == "paused" and not made["b"].started()
    runs["d"] = start(game, made["d"].task(portions=1), "d")
    runs["b"].do("resume")
    runs["b"].wait("queued")
    made["c"].open()
    made["b"].wait_started()  # before the run that was started while it was paused
    assert runs["d"].state() == "queued" and not made["d"].started()
    made["b"].open()
    made["d"].open()
    runs["d"].wait("done")
    assert "paused" in runs["b"].log() and "resumed" in runs["b"].log()


def test_a_pause_takes_effect_after_the_portion_in_flight(game, gates):
    gate, next_gate = gates(), gates("next")
    run = start(game, gate.task(portions=3))
    gate.wait_started()
    run.do("pause")
    assert run.state() == "running"
    run.do("pause")  # again, before the worker has paused
    gate.open(FIRST)
    status = run.wait("paused")
    assert status["progress"] == pytest.approx(1 / 3) and status["tables"][0]["rows"] and status["speed"]["value"] > 0
    assert status["etaSeconds"] > 0
    assert [line["portion"]["first"] for line in journal_of(run.folder)] == [FIRST]
    # A paused run that was playing keeps the PC's one slot, and a task has one live run at a time.
    waiting = start(game, next_gate.task(portions=1), "next")
    assert "has a run that is paused" in refused(game, "start", "task")
    wait_looked_again(waiting)
    assert run.state() == "paused" and waiting.state() == "queued" and not gate.started(SECOND) and not next_gate.started()
    run.do("pause")
    updated = run.status()["updatedAt"]
    wait_until(lambda: run.status()["updatedAt"] != updated, "a paused worker to say it lives")
    load = wait_until(lambda: [found for found in [run.status()["cpuPercent"]] if found is not None], "the load of the PC")[0]
    assert 0.0 <= load <= 100.0
    gate.open()
    run.do("resume")
    run.wait("done")
    next_gate.open()
    waiting.wait("done")
    assert results_of(run.folder) == uninterrupted(game, run)


def test_a_stop_ends_a_long_portion_within_seconds(game, gates):
    gate, next_gate = gates(), gates("next")
    run = start(game, gate.task())
    portion = gate.wait_started()["pid"]
    waiting = start(game, next_gate.task(), "next")
    assert "has a run that is running" in refused(game, "start", "task")
    for living in (run, waiting):  # a worker says that it lives while it plays and while it waits
        written = living.status()["updatedAt"]
        wait_until(lambda: living.status()["updatedAt"] != written, f"a new state of {living.id}")
    run.do("stop")
    status = run.status()
    assert status["state"] == "stopped" and status["error"] is None and status["cpuPercent"] is None
    assert not (run.folder / "journal.jsonl").exists()
    wait_until(lambda: not process_alive(portion), "the portion's process to be gone")
    next_gate.wait_started()  # the PC's slot went to the queue
    run.do("stop")
    run.refuses("pause")
    run.do("resume")
    assert run.state() == "queued"
    run.do("resume")
    next_gate.open()
    waiting.wait("done")
    gate.open()
    run.wait("done")
    assert results_of(run.folder) == uninterrupted(game, run)


def test_a_run_is_packed_while_it_plays_and_after_a_stop(game, gates):
    gate = gates()
    run = start(game, gate.task())
    gate.open(FIRST)
    gate.wait_started(SECOND)

    def packed() -> tuple[list, list]:
        """The first seeds of the portions in the run's pack, and the seeds the pack says the run took."""
        pack = Path(run.do("pack").strip())
        assert pack == run.folder / "pack"
        journal = gzip.decompress((pack / "journal.jsonl.gz").read_bytes())
        ranges = json.loads((pack / "seed_ranges.json").read_bytes())["ranges"]
        return ([json.loads(line)["portion"]["first"] for line in journal.splitlines()],
                [(held["first"], held["seeds"]) for held in ranges])

    assert packed() == ([FIRST], [(FIRST, PORTION_SEEDS)])
    assert run.state() == "running"
    run.do("stop")
    assert packed() == ([FIRST], [(FIRST, PORTION_SEEDS)])


def test_a_stop_reaches_a_run_that_waits_and_one_that_is_paused(game, gates):
    gate, next_gate, last_gate = gates(), gates("next"), gates("last")
    run = start(game, gate.task())
    gate.wait_started()
    waiting = start(game, next_gate.task(), "next")
    last = start(game, last_gate.task(), "last")
    waiting.do("stop")
    assert waiting.state() == "stopped" and not next_gate.started()
    assert "stopped" in waiting.log()
    run.do("pause")
    gate.open(FIRST)
    run.wait("paused")
    run.do("stop")
    assert run.state() == "stopped"
    last_gate.wait_started()
    assert not next_gate.started()
    last.do("stop")
    run.wait_gone()
    last.wait_gone()
    assert pc_is_free()


def test_two_runs_of_a_task_never_live_at_once(game, gates):
    gate = gates()
    old = start(game, gate.task())
    old.do("stop")
    new = start(game, gate.task())
    assert "has a run that is" in old.refuses("resume")
    new.do("stop")
    old.do("resume")
    assert "has a run that is" in refused(game, "start", "task")


def test_a_change_of_threads_reaches_the_program_from_the_next_portion(game, gates):
    gate = gates()
    run = start(game, gate.task(portions=3))
    before = gate.wait_started()["threads"]
    assert before == arena_host.default_threads()
    after = 1 if before != 1 else 2
    run.do("threads", after)
    assert run.status()["threads"] == after
    gate.open(FIRST)
    assert gate.wait_started(SECOND)["threads"] == after
    gate.open()
    run.wait("done")
    assert [line["threads"] for line in journal_of(run.folder)] == [before, after, after]


def test_a_worker_that_is_killed_leaves_a_stopped_run_that_goes_on(game, gates):
    gate, next_gate = gates(), gates("next")
    run = start(game, gate.task(portions=3))
    gate.open(FIRST)
    portion = gate.wait_started(SECOND)["pid"]
    waiting = start(game, next_gate.task(), "next")
    worker = run.status()["pid"]
    end_process(worker)
    run.wait_gone()
    written = (run.folder / "state.json").read_bytes()
    status = run.status()
    assert status["state"] == "stopped" and status["error"] == arena_worker.GONE
    assert status["etaSeconds"] is None and status["cpuPercent"] is None
    # Reading writes nothing: the file still says what the worker said last.
    assert (run.folder / "state.json").read_bytes() == written and json.loads(written)["state"] == "running"
    next_gate.wait_started()  # the queue goes on without it
    next_gate.open()
    waiting.wait("done")
    gate.open()
    wait_until(lambda: not process_alive(portion), "the portion the worker left")
    run.do("resume")
    run.wait("done")
    assert [line["portion"]["first"] for line in journal_of(run.folder)] == [FIRST, SECOND, THIRD]
    assert results_of(run.folder) == uninterrupted(game, run)


# Starts a run as a person in a terminal does, then tells which processes share the terminal's console and stays.
TERMINAL = """
import ctypes, json, os, subprocess, sys, time
from pathlib import Path
folder = Path(sys.argv[3])

def tell(name, value):
    (folder / "telling").write_text(json.dumps(value))
    os.replace(folder / "telling", folder / name)

started = subprocess.run([sys.executable, sys.argv[1], "--root", sys.argv[2], "start", "task"], capture_output=True, timeout=60)
tell("started", [started.returncode, started.stdout.decode(), started.stderr.decode()])
deadline = time.monotonic() + 60
while not (folder / "list").exists() and time.monotonic() < deadline:
    time.sleep(0.05)
attached = []
if os.name == "nt":
    pids = (ctypes.c_uint32 * 64)()
    attached = list(pids[:ctypes.WinDLL("kernel32").GetConsoleProcessList(pids, 64)])
tell("attached", [os.getpid(), attached])
time.sleep(60)
"""


def test_a_run_goes_on_when_the_terminal_it_was_started_from_is_closed(game, gates, tmp_path):
    gate = gates()
    game.write_task("task", gate.task())
    said = tmp_path / "terminal"
    said.mkdir()
    own = {"creationflags": subprocess.CREATE_NO_WINDOW | subprocess.CREATE_NEW_PROCESS_GROUP} if os.name == "nt" else {"start_new_session": True}
    terminal = subprocess.Popen([sys.executable, "-c", TERMINAL, ARENA, str(game.root), str(said)], stdin=subprocess.DEVNULL,
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **own)
    try:
        wait_until((said / "started").exists, "the start from the terminal")
        code, output, errors = json.loads((said / "started").read_text())
        assert code == 0, errors
        run = Run(game, output.strip())
        portion = gate.wait_started()["pid"]
        worker = run.status()["pid"]
        (said / "list").write_text("")
        wait_until((said / "attached").exists, "the processes of the terminal")
        shell, attached = json.loads((said / "attached").read_text())
        if os.name == "nt":
            # Closing a console ends the processes attached to it.
            assert shell in attached and worker not in attached and portion not in attached
            arena_host.kill_tree(terminal)
        else:
            os.killpg(terminal.pid, signal.SIGHUP)
            os.killpg(terminal.pid, signal.SIGKILL)
        terminal.wait(WAIT_SECONDS)
    finally:
        if terminal.poll() is None:
            arena_host.kill_tree(terminal) if os.name == "nt" else terminal.kill()
    wait_looked_again(run)
    assert run.state() == "running" and process_alive(worker) and process_alive(portion)
    gate.open()
    run.wait("done")


def test_a_failed_run_says_why_and_resume_tries_it_again(game):
    run = start(game, compare_task(failFrom=1030))
    status = run.wait("failed")
    assert "the program exited with 3" in status["error"] and status["progress"] > 0 and status["tables"]
    assert "cannot be played" in run.log()
    run.wait_gone()
    assert pc_is_free()
    run.refuses("pause")
    run.refuses("stop")
    run.do("threads", 1)
    assert run.status()["threads"] == 1
    ticket = run.status()["ticket"]
    run.do("resume")
    wait_until(lambda: run.state() == "failed", "the second failure")
    assert run.status()["ticket"] > ticket and run.log().count("failed: ") == 2
    assert [line["portion"]["first"] for line in journal_of(run.folder)] == [1000]


def test_a_finished_run_takes_no_command(game):
    run = start(game, compare_task())
    run.wait("done")
    run.wait_gone()
    kept = run.files()
    for name, arguments in (("pause", ()), ("resume", ()), ("stop", ()), ("threads", (1,))):
        assert "is done" in run.refuses(name, *arguments)
    assert run.files() == kept
    assert start(game, compare_task()).id != run.id  # the task may be run again


def test_commands_that_are_refused_change_nothing(game, gates):
    gate = gates()
    run = start(game, gate.task())
    gate.wait_started()
    control = (run.folder / "control.json").read_bytes()
    for threads in (0, (os.cpu_count() or 1) + 1, -1):
        assert "threads: a number from 1" in run.refuses("threads", threads)
    run.refuses("threads", "many")
    for name in ("pause", "resume", "stop"):
        assert "no run" in refused(game, name, "task-20000101-000000")
        assert "no run" in refused(game, name, "..")
    assert "no run" in refused(game, "threads", "nothing", 1)
    assert (run.folder / "control.json").read_bytes() == control
    run.do("resume")  # of a running one: nothing to do
    assert run.state() == "running"
    run.do("stop")
    run.do("threads", 1)
    assert run.status()["threads"] == 1 and run.state() == "stopped"


def test_a_start_that_is_refused_makes_no_run(game):
    game.write_task("task", compare_task(players=["a"]))
    assert "players" in refused(game, "start", "task")
    game.write_task("task", compare_task())
    assert "scale" in refused(game, "start", "task", "--scale", "2")
    refused(game, "start", "task", "--scale", "most")
    refused(game, "start", "nothing")
    (game.root / "build" / "program.py").unlink()
    assert "not built" in refused(game, "start", "task")
    assert arena_worker.run_folders(arena_project.arena_home() / "invented") == []


def test_a_scaled_run_is_started_with_its_scale(game):
    run = start(game, compare_task(), "task", "--scale", "0.1")
    run.wait("done")
    assert arena_run.read_info(run.folder)["scale"] == 0.1


def made_run(game: InventedGame, **state) -> Run:
    """A run nobody has started, with a state file of `state` when there is one."""
    folder = game.new_run(compare_task())
    if state:
        arena_host.write_atomic(folder / "state.json", json.dumps({"run": folder.name, "task": "task", **state}))
    return Run(game, folder.name)


def test_a_launched_run_counts_as_alive_until_its_worker_is_too_late(game):
    run = made_run(game, state="queued", ticket=1, launchedAt=time.time() - arena_worker.LAUNCH_SECONDS - 1)
    assert run.state() == "queued" and arena_worker.first_in_queue(arena_project.arena_home()) == run.folder
    late = made_run(game, state="queued", ticket=0, launchedAt=time.time() - arena_worker.TAKEOVER_SECONDS - 1)
    assert late.status()["state"] == "stopped" and late.status()["error"] == arena_worker.GONE
    assert arena_worker.first_in_queue(arena_project.arena_home()) == run.folder
    # What has read as stopped stays so: a worker that comes after all leaves it.
    written = (late.folder / "state.json").read_bytes()
    assert arena_worker.take_over(late.folder) == 0
    assert (late.folder / "state.json").read_bytes() == written and not (late.folder / "journal.jsonl").exists()
    assert "leaves the run" in late.log()


# Stays away until the file of its first argument is there, then is the worker of the other arguments. It comes by itself
# after `WAIT_SECONDS`, whatever becomes of the test.
HELD_BACK = f"""
import os, runpy, sys, time
come, sys.argv = sys.argv[1], sys.argv[2:]
deadline = time.monotonic() + {WAIT_SECONDS}
while not os.path.exists(come) and time.monotonic() < deadline:
    time.sleep(0.05)
runpy.run_path(sys.argv[0], run_name="__main__")
"""


class HeldBack:
    """The workers launched in this process, which a busy PC keeps from their runs until `come`."""

    def __init__(self, signal_file: Path):
        self.signal_file = signal_file
        self.workers: list[subprocess.Popen] = []

    def come(self) -> None:
        self.signal_file.write_text("", encoding="utf-8")


@pytest.fixture
def held_back(tmp_path, monkeypatch):
    """Holds every worker back past the time a command launched in this process waits for it."""
    held = HeldBack(tmp_path / "come")
    real = arena_host.start_detached

    def start_late(argv, cwd, log):
        held.workers.append(real([argv[0], "-c", HELD_BACK, str(held.signal_file), *argv[1:]], cwd, log))
        return held.workers[-1]

    monkeypatch.setattr(arena_host, "start_detached", start_late)
    monkeypatch.setattr(arena_worker, "LAUNCH_SECONDS", 0.5)
    yield held
    held.come()
    for worker in held.workers:
        try:
            worker.wait(WAIT_SECONDS)
        except subprocess.TimeoutExpired:
            arena_host.kill_tree(worker)


def test_a_worker_that_is_late_leaves_its_run_queued_and_plays_it(game, held_back):
    game.write_task("task", compare_task())
    run = Run(game, arena_worker.start(game.catalog(), "task"))
    worker, = held_back.workers
    assert worker.poll() is None  # nobody ends it for being late
    assert run.state() == "queued" and run.status()["pid"] is None and "stays queued" in run.log()
    assert "has a run that is queued" in refused(game, "start", "task")
    held_back.come()
    run.wait("done")
    assert results_of(run.folder) == uninterrupted(game, run)


def test_a_stop_does_not_wait_for_a_worker_that_is_late(game, held_back):
    game.write_task("task", compare_task())
    run = Run(game, arena_worker.start(game.catalog(), "task"))
    run.do("stop")
    worker, = held_back.workers
    assert worker.poll() is None and run.state() == "stopped" and run.status()["error"] is None
    held_back.come()
    assert worker.wait(WAIT_SECONDS) == 0
    assert run.state() == "stopped" and not (run.folder / "journal.jsonl").exists()


def gives_way(pid: int) -> bool:
    """Whether the process runs at a lower priority than a process of the tests is started with."""
    if os.name != "nt":
        return os.getpriority(os.PRIO_PROCESS, pid) >= min(os.getpriority(os.PRIO_PROCESS, 0) + arena_host.NICE_STEP, 19)
    query_limited_information = 0x1000
    kernel32 = ctypes.WinDLL("kernel32")
    kernel32.OpenProcess.restype = ctypes.c_void_p
    kernel32.GetPriorityClass.argtypes = [ctypes.c_void_p]
    kernel32.CloseHandle.argtypes = [ctypes.c_void_p]
    handle = kernel32.OpenProcess(query_limited_information, False, pid)
    assert handle, f"no process {pid}"
    try:
        return kernel32.GetPriorityClass(handle) == arena_host.BELOW_NORMAL_PRIORITY_CLASS
    finally:
        kernel32.CloseHandle(handle)


def test_a_worker_and_its_portion_give_way_to_the_other_work_of_the_pc(game, gates):
    gate = gates()
    run = start(game, gate.task(portions=1))
    portion = gate.wait_started()["pid"]
    assert gives_way(run.status()["pid"]) and gives_way(portion)
    gate.open()
    run.wait("done")


def test_a_stop_of_a_run_whose_worker_is_gone_writes_it(game):
    run = made_run(game, state="paused", pid=1, progress=0.5)
    run.refuses("pause")
    run.do("stop")
    kept = json.loads((run.folder / "state.json").read_text(encoding="utf-8"))
    assert (kept["state"], kept["error"], kept["progress"]) == ("stopped", None, 0.5)
    # A worker that comes after all finds nothing to do.
    assert arena_worker.take_over(run.folder) == 0
    assert not (run.folder / "journal.jsonl").exists()


@pytest.mark.parametrize("text", ["{", "[]", '{"state": "sleeping"}'])
def test_a_damaged_state_reads_as_a_stopped_run_that_says_so(game, text):
    run = made_run(game)
    assert run.status()["state"] == "stopped" and "never started" in run.status()["error"]
    (run.folder / "state.json").write_text(text, encoding="utf-8")
    status = run.status()
    assert status["state"] == "stopped" and "cannot be read" in status["error"] and status["task"] == "task"


def test_a_worker_that_ends_before_it_takes_its_run_fails_the_start(game, monkeypatch):
    real = arena_host.start_detached

    def dies(argv, cwd, log):
        return real([sys.executable, "-c", "import sys; sys.exit('no worker today')"], cwd, log)

    monkeypatch.setattr(arena_host, "start_detached", dies)
    game.write_task("task", compare_task())
    with pytest.raises(ArenaError, match="the worker did not start: it ended with 1"):
        arena_worker.start(game.catalog(), "task")
    folder, = arena_worker.run_folders(arena_project.arena_home() / "invented")
    status = arena_worker.read_status(folder)
    assert status["state"] == "failed" and "did not start" in status["error"]
    assert "no worker today" in (folder / "log.txt").read_text(encoding="utf-8")


def once_paused(run: Run, act) -> threading.Thread:
    """Calls `act` from a thread of its own once the run says it is paused: the worker runs in the thread of the case. A run
    that never says so gets `act` too, so that the case ends and its asserts show what it saw."""
    def poll():
        deadline = time.monotonic() + WAIT_SECONDS
        while run.state() != "paused" and time.monotonic() < deadline:
            time.sleep(0.05)
        act()

    thread = threading.Thread(target=poll)
    thread.start()
    return thread


def test_a_worker_keeps_the_pc_awake_only_while_it_plays(game, monkeypatch):
    run = made_run(game, state="queued", ticket=1)
    seen = []
    portions = []
    waiters = []
    real = arena_host.run_portion

    @contextlib.contextmanager
    def keep_awake(log):
        seen.append("awake")
        try:
            yield
        finally:
            seen.append("may sleep")

    def resume():
        seen.append(("paused", arena_host.is_held(arena_project.arena_home() / arena_worker.PC_LOCK), run.state()))
        arena_host.write_atomic(run.folder / "control.json", '{"want": "run"}')

    def played(argv, cwd, stop_requested):
        finished = real(argv, cwd, stop_requested)
        portions.append(finished)
        if len(portions) == 1:
            arena_host.write_atomic(run.folder / "control.json", '{"want": "pause"}')
            waiters.append(once_paused(run, resume))
        return finished

    monkeypatch.setattr(arena_host, "keep_awake", keep_awake)
    monkeypatch.setattr(arena_host, "run_portion", played)
    with arena_host.FileLock(run.folder / arena_worker.ALIVE_LOCK) as alive:
        assert alive.take()
        assert arena_worker.take_over(run.folder) == 0
    for waiter in waiters:
        waiter.join()
    assert seen == ["awake", "may sleep", ("paused", True, "paused"), "awake", "may sleep"]
    assert run.state() == "done" and pc_is_free()


def test_a_worker_that_replays_its_journal_holds_a_pause_and_a_stop(game, monkeypatch):
    run = made_run(game, state="queued", ticket=1)
    arena_run.execute(run.folder)  # a full journal
    begin = arena_worker._Worker.begin
    seen = []
    waiters = []

    def want(value):
        arena_host.write_atomic(run.folder / "control.json", json.dumps({"want": value}))

    def stop():
        seen.append(run.state())
        want("stop")

    def paused_as_the_replay_begins(worker, context):
        begin(worker, context)
        want("pause")
        waiters.append(once_paused(run, stop))

    monkeypatch.setattr(arena_worker._Worker, "begin", paused_as_the_replay_begins)
    with arena_host.FileLock(run.folder / arena_worker.ALIVE_LOCK) as alive:
        assert alive.take()
        assert arena_worker.take_over(run.folder) == 0
    for waiter in waiters:
        waiter.join()
    assert seen == ["paused"]
    status = run.status()
    assert status["state"] == "stopped" and status["progress"] == 0.0


def test_a_run_of_a_task_file_goes_on_after_the_file_is_gone(game, gates, tmp_path):
    gate = gates()
    data = gate.task(portions=2)
    file = tmp_path / "elsewhere" / "idea.json"
    file.parent.mkdir()
    file.write_text(json.dumps(data), encoding="utf-8")
    arguments = ("start", "--task-file", file, "--name", "an-entry")
    run = Run(game, done(game, *arguments).strip())
    assert run.id.startswith("an-entry-")
    gate.wait_started()
    assert "has a run that is running" in refused(game, *arguments)
    file.unlink()
    run.do("stop")
    assert run.state() == "stopped"
    run.do("resume")
    gate.open()
    run.wait("done")
    info = arena_run.read_info(run.folder)
    assert info["source"] == {"kind": "entry", "path": file.as_posix(), "entry": "an-entry"} and info["name"] == "an-entry"
    game.write_task("control", data)
    control = arena_run.create(game.catalog(), "control")
    arena_run.execute(control)
    assert results_of(run.folder) == results_of(control)


def test_the_pack_of_a_run_of_a_task_file_holds_its_source_and_commit(game, tmp_path):
    file = tmp_path / "idea.json"
    data = compare_task()
    file.write_text(json.dumps(data), encoding="utf-8")
    run = Run(game, done(game, "start", "--task-file", file).strip())
    run.wait("done")
    pack = Path(run.do("pack").strip())
    held = json.loads((pack / "run.json").read_text(encoding="utf-8"))
    assert held["source"] == {"kind": "file", "path": file.as_posix(), "entry": None}
    assert set(held["commit"]) == {"root", "engine", "dirty"}
    assert json.loads((pack / "task.json").read_text(encoding="utf-8")) == data


def test_a_sweep_plays_in_its_worker_and_leaves_the_speed_of_the_seeds_alone(sweeping):
    speed = arena_project.arena_home() / "invented" / "speed.json"
    speed.parent.mkdir(parents=True)
    measured = '{"value": 2, "unit": "plays/s"}'
    speed.write_text(measured, encoding="utf-8")
    sweeping.write_task("seeded", compare_task())
    run = start(sweeping, sweep_task())
    run.wait("done")
    run.wait_gone()
    assert speed.read_text(encoding="utf-8") == measured
    answer = json.loads(done(sweeping, "list", "--json"))
    assert {task["name"]: task["estimateSeconds"] for task in answer["tasks"]} == {"seeded": 140.0, "task": None}
    shown, = answer["runs"]
    assert (shown["state"], shown["progress"]) == ("done", 1.0)
    assert shown["speed"]["unit"] == "case plays/s" and shown["speed"]["value"] > 0
    assert shown["stage"] == {"name": "step=0.25,size=64", "index": 4, "count": 4}
    assert [(table["title"], len(table["rows"])) for table in shown["tables"]] == [("cases", 8)]


def test_a_sweep_pauses_between_cases_and_tells_how_long_it_has(sweeping, gates):
    gate = gates()
    run = start(sweeping, sweep_task(grid={"step": [0.5, 0.25, 0.125]}, gate=str(gate.folder)))
    gate.wait_started("step=0.5")
    run.do("pause")
    assert run.state() == "running"
    gate.open("step=0.5")
    status = run.wait("paused")
    assert status["progress"] == pytest.approx(1 / 3) and status["etaSeconds"] > 0 and status["speed"]["unit"] == "case plays/s"
    assert len(journal_of(run.folder)) == 1 and not gate.started("step=0.25")
    gate.open()
    run.do("resume")
    run.wait("done")
    assert results_of(run.folder) == uninterrupted(sweeping, run)
