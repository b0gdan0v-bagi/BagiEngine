"""The background worker of a run, the queue of the PC and the commands that control a run (`tools/arena/CLAUDE.md`,
"The worker").

Between processes there are only files and locks. `state.json` is written by the run's worker, and by a command only while
the run has none; `control.json` only by the commands. The layout is read by the runners of other checkouts and versions
that share the runs' home: a field may be added, never renamed."""

from __future__ import annotations

import collections
import contextlib
import dataclasses
import functools
import json
import math
import os
import sys
import time
import traceback
from datetime import datetime, timezone
from pathlib import Path
from typing import Callable

import arena_host
import arena_project
import arena_run
import arena_schema
import arena_tasks
from arena_api import ArenaError, Refused

STATE_FILE = "state.json"
CONTROL_FILE = "control.json"
SPEED_FILE = "speed.json"  # in a game's folder of the runs' home
ALIVE_LOCK = "alive.lock"  # held by a run's worker for its life
COMMAND_LOCK = "command.lock"  # held by a command that changes a run
START_LOCK = "start.lock"  # in a game's folder: held while it is decided that a run may start to live
PC_LOCK = "pc.lock"  # in the runs' home: held by the one run of the PC that plays

QUEUED, RUNNING, PAUSED, STOPPED, DONE, FAILED = "queued", "running", "paused", "stopped", "done", "failed"
# The states of a run that has a worker
LIVE = (QUEUED, RUNNING, PAUSED)
STATES = (*LIVE, STOPPED, DONE, FAILED)
RUN, PAUSE, STOP = "run", "pause", "stop"
WANTS = (RUN, PAUSE, STOP)
GONE = "the process is gone"

HEARTBEAT_SECONDS = 1.5
# How often a waiting or paused worker reads its control, and one that waits for its turn the queue
LOOK_SECONDS = 0.25
QUEUE_SECONDS = 1.0
# How long a command that has launched a worker waits for it to take its run
LAUNCH_SECONDS = 30.0
# How long a launched run counts as alive while no worker has taken it. A worker that comes later leaves the run: it has
# read as stopped by then, and a command may have acted on that.
TAKEOVER_SECONDS = 300.0
# How often a command that has launched a worker looks whether it has taken its run
TAKEOVER_LOOK_SECONDS = 0.05
# A worker tries this long for the lock of its run, which a reader or the worker before it may hold for a moment
OWN_LOCK_SECONDS = 5.0
COMMAND_LOCK_SECONDS = 60.0
# How long a command waits for the end of a worker that was told to stop
END_SECONDS = 30.0
# The speed of a run is that of this many of its latest portions
SPEED_PORTIONS = 10


def _now() -> str:
    return datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def _write(path: Path, data: dict) -> None:
    arena_host.write_atomic(path, json.dumps(data, indent=1, ensure_ascii=False, allow_nan=False) + "\n")


def run_folders(game_home: Path) -> list[Path]:
    """The runs of a game's folder in the runs' home."""
    return sorted(path.parent for path in Path(game_home).glob(f"*/{arena_run.RUN_FILE}"))


# The files of a run


def read_control(folder: Path, fallback: dict | None = None) -> dict:
    """`want` and `threads` (None when nobody has said) of a run; what the file does not say stays as in `fallback`."""
    control = dict(fallback or {"want": RUN, "threads": None})
    try:
        held = arena_schema.parse(arena_host.read_text(folder / CONTROL_FILE))
    except (OSError, ValueError):
        return control
    if isinstance(held, dict):
        if held.get("want") in WANTS:
            control["want"] = held["want"]
        if type(held.get("threads")) is int and held["threads"] >= 1:
            control["threads"] = held["threads"]
    return control


def _blank(folder: Path) -> dict:
    return {"run": folder.name, "task": None, "state": STOPPED, "ticket": 0, "launchedAt": None, "pid": None, "startedAt": None,
            "updatedAt": None, "progress": 0.0, "etaSeconds": None, "stage": None, "threads": None, "cpuPercent": None,
            "speed": None, "error": None, "tables": []}


def _task_name(folder: Path) -> str | None:
    try:
        return arena_run.read_info(folder)["name"]
    except (ArenaError, KeyError):
        return None


def _load_state(folder: Path) -> dict:
    """The state file with every key, or a stopped state that says why there is none."""
    try:
        state = arena_schema.parse(arena_host.read_text(folder / STATE_FILE))
        if not isinstance(state, dict) or state.get("state") not in STATES:
            raise ValueError("not the state of a run")
    except FileNotFoundError:
        return {**_blank(folder), "task": _task_name(folder), "error": "the run was never started"}
    except (OSError, ValueError) as error:
        return {**_blank(folder), "task": _task_name(folder), "error": f"{STATE_FILE} cannot be read: {error}"}
    return {**_blank(folder), **state}


def _awaited(state: dict) -> bool:
    """Whether a launched worker may still come to take the run."""
    launched = state["launchedAt"]
    return isinstance(launched, (int, float)) and abs(time.time() - launched) < TAKEOVER_SECONDS


def _alive(folder: Path, state: dict) -> bool:
    return arena_host.is_held(folder / ALIVE_LOCK) or _awaited(state)


def read_status(folder: Path) -> dict:
    """The state of a run as it is now: a live one whose worker is gone reads as stopped. Writes nothing."""
    state = _load_state(folder)
    if state["state"] in LIVE and not _alive(folder, state):
        state = _load_state(folder)  # a worker writes how it ended before it lets its lock go
        if state["state"] in LIVE and not _alive(folder, state):
            state.update(state=STOPPED, error=GONE, etaSeconds=None, cpuPercent=None)
    state["threads"] = read_control(folder)["threads"] or state["threads"]
    return state


def first_in_queue(home: Path) -> Path | None:
    """The run of the whole PC whose turn it is: of the queued ones that live and are not told otherwise, the one with the
    smallest ticket."""
    waiting = []
    for path in Path(home).glob(f"*/*/{STATE_FILE}"):
        folder = path.parent
        state = _load_state(folder)
        if state["state"] == QUEUED and type(state["ticket"]) is int and read_control(folder)["want"] == RUN and _alive(folder, state):
            waiting.append((state["ticket"], folder.name, folder))
    return min(waiting)[2] if waiting else None


# The worker


class _Worker(arena_run.Control):
    """The worker of one run, from its place in the queue to its end."""

    def __init__(self, folder: Path, state: dict):
        super().__init__(read_control(folder)["threads"] or arena_host.default_threads())
        self.folder = folder
        self.state = state
        self.want = RUN
        self.context: arena_run.Context | None = None
        self.pc = arena_host.FileLock(folder.parent.parent / PC_LOCK)
        self.recent: collections.deque = collections.deque(maxlen=SPEED_PORTIONS)
        self.cpu = arena_host.CpuLoad()
        self.load = self.cpu.sample()
        self.sampled = self.written = time.monotonic()
        self.held_awake = contextlib.ExitStack()
        self.awake = False

    def log(self, line: str) -> None:
        arena_run.append_log(self.folder, line)

    def look(self) -> str:
        control = read_control(self.folder, {"want": self.want, "threads": self.threads})
        self.want, self.threads = control["want"], control["threads"]
        return self.want

    def stay_awake(self) -> None:
        if not self.awake:
            self.held_awake.enter_context(arena_host.keep_awake(self.log))
            self.awake = True

    def let_sleep(self) -> None:
        self.held_awake.close()
        self.awake = False

    def speed(self) -> float | None:
        """Pairs a second over the latest portions this worker has played."""
        seconds = sum(spent for _, spent in self.recent)
        return sum(pairs for pairs, _ in self.recent) / seconds if seconds > 0 else None

    def publish(self, state: str, error: str | None = None, now: bool = False) -> None:
        """Writes the state when it has changed or `now` says so, and else every `HEARTBEAT_SECONDS`."""
        time_now = time.monotonic()
        changed = (state, self.threads) != (self.state["state"], self.state["threads"])
        if not (now or changed or time_now - self.written >= HEARTBEAT_SECONDS):
            return
        if time_now - self.sampled >= HEARTBEAT_SECONDS:
            self.load, self.sampled = self.cpu.sample(), time_now
        live, speed = state in LIVE, self.speed()
        self.state.update(state=state, error=error, threads=self.threads, updatedAt=_now(), etaSeconds=None,
                          cpuPercent=round(self.load, 1) if live and self.load is not None else None)
        if self.context is not None:
            self.state.update(progress=self.context.progress, stage=self.context.current_stage,
                              tables=[dataclasses.asdict(table) for table in self.context.current_tables])
            if speed:
                self.state["speed"] = {"value": speed, "unit": self.context.unit}
                if state in (RUNNING, PAUSED):
                    self.state["etaSeconds"] = round(self.context.remaining / speed, 1)
        try:
            _write(self.folder / STATE_FILE, self.state)
        except OSError as failure:
            if not live:
                raise
            self.log(f"the state was not written: {failure}")  # the next one will be: no reason to lose a run
        self.written = time_now

    # What the run asks while it is executed

    def begin(self, context: arena_run.Context) -> None:
        self.context = context

    def before_portion(self) -> int:
        paused = False
        while self.look() == PAUSE:  # the PC's one slot stays this run's, but the PC may sleep
            if not paused:
                paused = True
                self.let_sleep()
                self.log("paused")
            self.publish(PAUSED)
            time.sleep(LOOK_SECONDS)
        if self.want == STOP:
            raise arena_run.Stopped()
        if paused:
            self.log("resumed")
        self.stay_awake()
        self.publish(RUNNING, now=True)
        return self.threads

    def replaying(self) -> None:
        self.before_portion()

    def stop_requested(self) -> bool:
        self.look()
        self.publish(RUNNING)
        return self.want == STOP

    def played(self, context: arena_run.Context, pairs: int, seconds: float) -> None:
        self.recent.append((pairs, seconds))
        speed = self.speed()
        # The file's speed is in seed plays, and the estimates of the tasks of seeds are told from it.
        if speed and not context.has_cases:
            try:
                _write(self.folder.parent / SPEED_FILE, {"value": speed, "unit": context.unit, "updatedAt": _now()})
            except OSError as failure:
                self.log(f"the speed was not written: {failure}")

    # Its life

    def wait_for_turn(self) -> None:
        """Returns with the PC's lock taken; raises `Stopped`. A run paused here holds nothing and is passed over."""
        scanned, paused = -math.inf, False
        while True:
            if self.look() == STOP:
                raise arena_run.Stopped()
            if paused != (self.want == PAUSE):
                paused = not paused
                self.log("paused" if paused else "resumed")
            self.publish(PAUSED if paused else QUEUED)
            if not paused and time.monotonic() - scanned >= QUEUE_SECONDS:
                scanned = time.monotonic()
                if first_in_queue(self.folder.parent.parent) == self.folder and self.pc.take():
                    return
            time.sleep(LOOK_SECONDS)

    def finish(self, state: str, error: str | None = None) -> None:
        self.let_sleep()
        self.publish(state, error, now=True)

    def run(self) -> int:
        self.log("queued")
        try:
            try:
                self.wait_for_turn()
            except arena_run.Stopped:
                self.log("stopped")
                raise
            self.stay_awake()
            self.publish(RUNNING)
            arena_run.execute(self.folder, self)
            self.finish(DONE)
        except arena_run.Stopped:
            self.finish(STOPPED)
        except arena_run.RunFailed as error:  # `execute` has logged it
            self.finish(FAILED, str(error))
            return 1
        except BaseException as error:
            self.log(f"failed: {traceback.format_exc()}")
            self.finish(FAILED, f"{type(error).__name__}: {error}")
            return 1
        finally:
            self.let_sleep()
            self.pc.release()
        return 0


def worker_argv(folder: Path) -> list[str]:
    """The command of a run's worker: the run's own copy of the runner."""
    runner = folder / arena_run.TOOL_DIR / arena_project.ARENA_DIR.name / "arena.py"
    return [sys.executable, str(runner), "_worker", str(folder)]


def take_over(folder: Path, taken: Callable[[], None] = lambda: None) -> int:
    """Plays the launched run in `folder`, from its place in the queue to its end; the caller holds its `ALIVE_LOCK`.
    `taken` is called once the state says that this process has the run."""
    state = _load_state(folder)
    if state["state"] not in LIVE:  # it was stopped, or given up, before this worker came
        return 0
    if state["launchedAt"] is not None and not _awaited(state):
        arena_run.append_log(folder, f"the worker came more than {TAKEOVER_SECONDS:.0f} s after its launch: it leaves the run")
        return 0
    state.update(state=QUEUED, pid=os.getpid(), launchedAt=None, updatedAt=_now(), speed=None, etaSeconds=None)
    _write(folder / STATE_FILE, state)
    taken()
    return _Worker(folder, state).run()


def work(folder: Path) -> int:
    """What the process of a run's worker does, started by `start_detached` with its stderr on the run's log."""
    folder = Path(folder).resolve()
    log_file = folder / arena_run.LOG_FILE

    def log(line: str) -> None:
        arena_run.append_log(folder, line)

    arena_host.append_errors(log_file)
    arena_host.leave_background_band(worker_argv(folder), log)  # before any lock: it may start this process again
    alive = arena_host.FileLock(folder / ALIVE_LOCK)
    if not alive.take(OWN_LOCK_SECONDS):
        raise ArenaError(f"{folder}: another worker has this run")
    with alive:
        # The priority is lowered only once the run is taken: on a busy PC a low one makes the way here much longer
        return take_over(folder, taken=functools.partial(arena_host.lower_priority, log))


# The commands


@contextlib.contextmanager
def _locked(path: Path):
    lock = arena_host.FileLock(path)
    if not lock.take(COMMAND_LOCK_SECONDS):
        raise ArenaError(f"{path}: another command has held it for {COMMAND_LOCK_SECONDS:.0f} s")
    with lock:
        yield


def run_folder(project: arena_project.Project, run: str) -> Path:
    """The folder of the game's run `run`; refused when there is none."""
    folder = project.home / run
    if not arena_tasks.TASK_NAME_RE.fullmatch(run) or run in (".", "..") or not (folder / arena_run.RUN_FILE).is_file():
        raise Refused(f"the game has no run '{run}'")
    return folder


def _refuse(status: dict, command: str, *states: str) -> None:
    if status["state"] in states:
        raise Refused(f"{command}: the run '{status['run']}' is {status['state']}")


def _refuse_second_run(game_home: Path, task: str, besides: Path | None = None) -> None:
    """Two live runs of a task would play the same seeds twice."""
    for folder in run_folders(game_home):
        if folder != besides:
            status = read_status(folder)
            if status["task"] == task and status["state"] in LIVE:
                raise Refused(f"the task '{task}' has a run that is {status['state']}: {folder.name}")


def _await_takeover(folder: Path, process) -> None:
    """Returns once the launched worker has taken its run, or after `LAUNCH_SECONDS` with one that is still on its way,
    which a busy PC may keep long: the run stays queued for it. Raises when it has ended without the run."""
    deadline = time.monotonic() + LAUNCH_SECONDS
    while True:
        ended = process.poll() is not None  # asked first: a short run may be over by the time its state is read
        if _load_state(folder)["pid"] is not None:
            return
        if ended:
            raise ArenaError(f"it ended with {process.returncode} before it took the run (see {arena_run.LOG_FILE})")
        if time.monotonic() >= deadline:
            arena_run.append_log(folder, f"the worker has not taken the run within {LAUNCH_SECONDS:.0f} s: the run stays queued")
            return
        time.sleep(TAKEOVER_LOOK_SECONDS)


def _launch(folder: Path, state: dict, threads: int) -> None:
    """Makes the run a queued one with a new place in the queue and starts its worker; returns as `_await_takeover` does.
    The caller holds the run's command lock."""
    state = {**state, "state": QUEUED, "ticket": time.time_ns(), "launchedAt": time.time(), "pid": None,
             "startedAt": state["startedAt"] or _now(), "updatedAt": _now(), "threads": threads, "error": None, "speed": None,
             "etaSeconds": None, "cpuPercent": None}
    _write(folder / CONTROL_FILE, {"want": RUN, "threads": threads})
    _write(folder / STATE_FILE, state)
    try:
        _await_takeover(folder, arena_host.start_detached(worker_argv(folder), folder, folder / arena_run.LOG_FILE))
    except (OSError, ArenaError) as error:
        reason = f"the worker did not start: {error}"
        arena_run.append_log(folder, reason)
        _write(folder / STATE_FILE, {**state, "state": FAILED, "launchedAt": None, "error": reason})
        raise ArenaError(f"the run {folder.name}: {reason}") from error


def _stop_unheld(folder: Path) -> None:
    """Writes that a live run has stopped when no worker holds it: its worker is gone before it could say so, or has not
    come yet and will find nothing to do."""
    alive = arena_host.FileLock(folder / ALIVE_LOCK)
    if not alive.take():
        return
    with alive:
        state = _load_state(folder)
        if state["state"] in LIVE:
            _write(folder / STATE_FILE, {**state, "state": STOPPED, "launchedAt": None, "error": None, "etaSeconds": None,
                                         "cpuPercent": None, "updatedAt": _now()})


def _await_end(folder: Path) -> dict:
    """The status of a run that was told to stop, once no worker holds it."""
    deadline = time.monotonic() + END_SECONDS
    while True:
        _stop_unheld(folder)
        status = read_status(folder)
        if status["state"] not in LIVE and not arena_host.is_held(folder / ALIVE_LOCK):
            return status
        if time.monotonic() >= deadline:
            raise ArenaError(f"the run {folder.name} was told to stop and has not ended within {END_SECONDS:.0f} s")
        time.sleep(LOOK_SECONDS)


def start(catalog: arena_tasks.Catalog, task: str | arena_tasks.Task, scale: float = 1.0) -> str:
    """Makes a run of the task, the name of a task of the folder or one read by `arena_tasks.read_task_file`, and starts its
    worker, which plays it or waits for its turn; returns the run's id."""
    home = catalog.project.home
    name = task if isinstance(task, str) else task.name
    with _locked(home / START_LOCK):
        from_folder = isinstance(task, str) or (task.source is not None and task.source.kind == "folder")
        outside = None if from_folder else task
        found = arena_tasks.problems(catalog, name, outside)
        if found:
            raise Refused("; ".join(found))
        _refuse_second_run(home, name)
        folder = arena_run.create(catalog, task, scale)
        with _locked(folder / COMMAND_LOCK):
            _launch(folder, {**_blank(folder), "task": name}, arena_host.default_threads())
    return folder.name


def pause(project: arena_project.Project, run: str) -> None:
    folder = run_folder(project, run)
    with _locked(folder / COMMAND_LOCK):
        _refuse(read_status(folder), "pause", STOPPED, DONE, FAILED)
        _write(folder / CONTROL_FILE, {**read_control(folder), "want": PAUSE})


def resume(project: arena_project.Project, run: str) -> None:
    """Lets a paused run go on; a stopped, failed or gone one gets a new worker and a new place in the queue."""
    folder = run_folder(project, run)
    with _locked(project.home / START_LOCK), _locked(folder / COMMAND_LOCK):
        status = read_status(folder)
        _refuse(status, "resume", DONE)
        control = read_control(folder)
        if status["state"] in LIVE:
            if control["want"] != STOP:
                _write(folder / CONTROL_FILE, {**control, "want": RUN})
                return
            status = _await_end(folder)  # a stop that is still under way
            _refuse(status, "resume", DONE)
        task = arena_run.read_info(folder)["name"]
        _refuse_second_run(project.home, task, besides=folder)
        _launch(folder, {**status, "task": task}, control["threads"] or arena_host.default_threads())


def stop(project: arena_project.Project, run: str) -> None:
    """Stops a run and returns once no worker holds it."""
    folder = run_folder(project, run)
    with _locked(folder / COMMAND_LOCK):
        _refuse(read_status(folder), "stop", DONE, FAILED)
        _write(folder / CONTROL_FILE, {**read_control(folder), "want": STOP})
        _await_end(folder)


def set_threads(project: arena_project.Project, run: str, threads: int) -> None:
    most = os.cpu_count() or 1
    if not 1 <= threads <= most:
        raise Refused(f"threads: a number from 1 to {most}, not {threads}")
    folder = run_folder(project, run)
    with _locked(folder / COMMAND_LOCK):
        _refuse(read_status(folder), "threads", DONE)
        _write(folder / CONTROL_FILE, {**read_control(folder), "threads": threads})
