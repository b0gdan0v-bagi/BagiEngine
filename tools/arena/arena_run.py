"""A run: its folder with copies of all it reads, the journal of the portions it has played and the context its kind runs in
(`tools/arena/CLAUDE.md`, "Runs")."""

from __future__ import annotations

import contextlib
import dataclasses
import hashlib
import itertools
import json
import math
import os
import shutil
import subprocess
import sys
import time
import traceback
from pathlib import Path
from typing import Callable, Iterator

import arena_api
import arena_host
import arena_project
import arena_schema
import arena_seeds
import arena_tasks
from arena_api import ArenaError, Call, Case, Cell, Cells, Entry, Kind, Range, Refused, Table

RUN_FORMAT = "arena-run"
RUN_VERSION = 1
RUN_FILE = "run.json"
JOURNAL_FILE = "journal.jsonl"
LOG_FILE = "log.txt"
REPORT_FILE = "report.md"
FILES_DIR = "files"
ADAPTER_DIR = "adapter"
TOOL_DIR = "tool"
REGISTER_DIR = "register"
LIBRARY_PATTERNS = ("*.dll", "*.dylib", "*.so")
NOT_COPIED_DIRS = {"tests", "__pycache__"}
# What the runner's copy needs of the engine's other tools.
TOOL_NEIGHBOURS = (Path("alltests") / "alltests_host.py", Path("common") / "bagi_files.py",
                   Path("common") / "bagi_process.py")
# The engine of the runner that makes a run, which is not always a folder of the game's checkout.
ENGINE_DIR = arena_project.ARENA_DIR.parent.parent
GIT_SECONDS = 5
STDERR_TAIL_CHARACTERS = 2000
# How often a run that answers from its journal lets its `Control` act
REPLAY_LOOK_SECONDS = 0.25


class Stopped(BaseException):
    """The run was asked to stop; what is journaled stays. Not an `Exception`: a kind must not catch it."""


class RunFailed(ArenaError):
    """The run cannot go on: the program, the adapter, the kind, the register or the run's own files failed."""


class _PortionFailed(BaseException):
    """A failure inside `Context.play` or `Context.play_case`, on its way past the kind: a kind that went on would ask for other
    portions than the same run does when it is resumed and the portion succeeds."""


class Control:
    """What the one who executes a run decides while it goes; this one plays to the end on `threads` threads."""

    def __init__(self, threads: int = 1):
        self.threads = threads

    def begin(self, context: Context) -> None:
        """The run is opened and its kind is about to start."""

    def before_portion(self) -> int:
        """Called before a portion that is not in the journal: may wait, raises `Stopped`, returns the portion's threads."""
        return self.threads

    def replaying(self) -> None:
        """Called now and then while the journal answers the portions: may wait, raises `Stopped`."""

    def stop_requested(self) -> bool:
        """Asked again and again while a portion plays; true kills it."""
        return False

    def played(self, context: Context, pairs: int, seconds: float) -> None:
        """A portion of `pairs` participant x seed (or case) pairs was played in `seconds` and kept; never one the journal answers."""


def _digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def append_log(folder: Path, text: str) -> None:
    """Adds `text` to the run's log, each of its lines with the time."""
    stamp = time.strftime("%Y-%m-%d %H:%M:%S")
    lines = "".join(f"{stamp} {line}\n" for line in str(text).splitlines() or [""])
    with (folder / LOG_FILE).open("ab") as file:
        file.write(lines.encode("utf-8", errors="replace"))


# Creating a run


def _files_below(folder: Path, pattern: str = "*") -> list[Path]:
    return sorted(path for path in folder.rglob(pattern) if path.is_file())


def _program_and_files(catalog: arena_tasks.Catalog, task: arena_tasks.Task) -> tuple[Path, list[Path]]:
    """The program and what the task's `files` name, relative to the root; a folder stands for the files in it."""
    root = catalog.project.root
    try:
        program = arena_project.relative_path(catalog.adapter.program(), "program()")
        named = [arena_project.relative_path(path, "files()") for path in catalog.adapter.files(task.data)]
    except Exception as error:  # whatever a game's methods raise is reported with its file
        raise ArenaError(f"{catalog.project.adapter}: {arena_api.described(error)}") from error
    if not (root / program).is_file():
        raise Refused(f"the program is not built: {program.as_posix()}")
    files = [path.relative_to(root) for pattern in LIBRARY_PATTERNS for path in sorted((root / program).parent.glob(pattern)) if path.is_file()]
    for path in named:
        if (root / path).is_file():
            files.append(path)
        elif (root / path).is_dir():
            files += [found.relative_to(root) for found in _files_below(root / path)]
        else:
            raise ArenaError(f"files(): there is no file or folder '{path.as_posix()}'")
    return program, [program, *files]


def _sources(catalog: arena_tasks.Catalog, files: list[Path]) -> dict[str, Path]:
    """What a run copies: the path in the run's folder to the file it is copied from."""
    project = catalog.project
    sources = {f"{FILES_DIR}/{path.as_posix()}": project.root / path for path in files}
    for path in _files_below(project.adapter.parent, "*.py"):
        relative = path.relative_to(project.adapter.parent)
        if not NOT_COPIED_DIRS & set(relative.parts[:-1]):
            sources[f"{ADAPTER_DIR}/{relative.as_posix()}"] = path
    runner = arena_project.ARENA_DIR
    sources.update({f"{TOOL_DIR}/{runner.name}/{path.name}": path for path in sorted(runner.glob("*.py"))})
    sources.update({f"{TOOL_DIR}/{path.as_posix()}": runner.parent / path for path in TOOL_NEIGHBOURS})
    if project.seed_ranges is not None:
        sources[f"{REGISTER_DIR}/{project.seed_ranges.name}"] = project.seed_ranges
    return sources


def _new_folder(home: Path, task: str, now: float | None) -> Path:
    stamp = time.strftime("%Y%m%d-%H%M%S", time.localtime(now))
    home.mkdir(parents=True, exist_ok=True)
    for number in itertools.count(1):
        folder = home / (f"{task}-{stamp}" if number == 1 else f"{task}-{stamp}-{number}")
        try:
            folder.mkdir()
        except FileExistsError:
            continue
        return folder


def _git(folder: Path, run, *arguments: str) -> str | None:
    """The output of `git -C folder ...`, or None for anything that is not a plain answer."""
    try:
        done = run(["git", "-C", str(folder), *arguments], capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=GIT_SECONDS, stdin=subprocess.DEVNULL)
    except (OSError, subprocess.SubprocessError):
        return None
    return done.stdout if done.returncode == 0 else None


def _checkout_state(folder: Path, run) -> tuple[str | None, bool | None]:
    """The sha of HEAD of the checkout `folder` and whether its tracked files have changes; None for what is not known."""
    head = _git(folder, run, "rev-parse", "HEAD")
    if head is None or not head.strip():
        return None, None
    status = _git(folder, run, "status", "--porcelain", "--untracked-files=no")
    return head.strip(), None if status is None else bool(status.strip())


def commit_of(root: Path, engine_dir: Path, run=subprocess.run) -> dict:
    """The commits a run was made at: the sha of HEAD of the game's `root` and of the engine, and `dirty`, true when either has
    changes in tracked files (the two shas do not say which; a person looks at both checkouts). None for a folder that is no git
    checkout, a missing git or a git that does not answer: never a failure. `dirty` is None when the root's state is not known."""
    root_sha, root_dirty = _checkout_state(root, run)
    engine_sha, engine_dirty = _checkout_state(engine_dir, run)
    dirty = None if root_dirty is None else bool(root_dirty or engine_dirty)
    return {"root": root_sha, "engine": engine_sha, "dirty": dirty}


def create(catalog: arena_tasks.Catalog, task: str | arena_tasks.Task, scale: float = 1.0, now: float | None = None) -> Path:
    """A new run of the task, the name of a task of the folder or a task read from elsewhere, in the runs' home, with copies of
    everything it will read; nothing is left when it cannot be made. Whether the task may start now (`arena_tasks.problems`)
    is the caller's question."""
    if not 0 < scale <= 1:
        raise Refused(f"the scale must be above 0 and at most 1, not {scale}")
    if isinstance(task, str):
        task = arena_tasks.load_task(catalog, task)
    name = task.name
    project = catalog.project
    program, files = _program_and_files(catalog, task)
    sources = _sources(catalog, files)
    folder = _new_folder(project.home, name, now)
    try:
        copies = {}
        for target, source in sources.items():
            (folder / target).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, folder / target)
            copies[target] = _digest(folder / target)
        info = {"format": RUN_FORMAT, "version": RUN_VERSION, "name": task.name, "task": task.data, "fingerprint": task.fingerprint,
                "scale": scale, "portionCells": task.data.get("portionCells", catalog.adapter.portion_cells),
                "seedLimit": project.seed_limit, "scaleShift": project.scale_shift, "program": program.as_posix(),
                "adapter": project.adapter.name, "source": None if task.source is None else task.source.as_json(),
                "commit": commit_of(project.root, ENGINE_DIR),
                "register": None if project.seed_ranges is None else f"{REGISTER_DIR}/{project.seed_ranges.name}", "copies": copies}
        # Written last: a folder without it is not a run.
        arena_host.write_atomic(folder / RUN_FILE, json.dumps(info, indent=1, ensure_ascii=False) + "\n")
    except BaseException:
        shutil.rmtree(folder, ignore_errors=True)
        raise
    return folder


def read_info(folder: Path) -> dict:
    """What `create` fixed about the run in `folder`."""
    path = Path(folder) / RUN_FILE
    try:
        info = arena_schema.parse(arena_host.read_text(path))
    except (OSError, ValueError) as error:
        raise ArenaError(f"{path}: not a run: {error}") from error
    if not isinstance(info, dict) or (info.get("format"), info.get("version")) != (RUN_FORMAT, RUN_VERSION):
        raise ArenaError(f"{path}: not a run of the format {RUN_FORMAT} {RUN_VERSION}")
    return info


@contextlib.contextmanager
def run_adapter(folder: Path, info: dict) -> Iterator[arena_api.Arena]:
    """The run's own copy of the adapter, for a command that leaves the run as it is and prints only its own lines: inside the
    block no import writes byte code into the run's folder and what is printed to stdout goes to stderr."""
    written, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        with contextlib.redirect_stdout(sys.stderr):
            yield arena_project.load_adapter(folder / ADAPTER_DIR / info["adapter"])
    finally:
        sys.dont_write_bytecode = written


# The journal


def portion_key(portion: dict) -> str:
    """What names a portion in the journal: all that its answer depends on, so not the threads."""
    text = json.dumps(portion, sort_keys=True, separators=(",", ":"), ensure_ascii=False, allow_nan=False)
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def _encoded(cells: Cells) -> list:
    def metrics(held: dict) -> dict:
        return {name: {"mean": cell.mean, "half": cell.half, "seeds": cell.seeds} for name, cell in held.items()}

    return [{"own": metrics(entry.own), "paired": None if entry.paired is None else metrics(entry.paired)} for entry in cells]


def decoded(record: dict) -> tuple[str, Cells]:
    """The key and the cells of a line of the journal; raises for anything that is not such a line."""
    key, portion = record["key"], record["portion"]
    if key != portion_key(portion):
        raise ValueError("the key is not that of its portion")

    def metrics(held: dict) -> dict:
        return {name: Cell(**cell) for name, cell in held.items()}

    cells = Cells(Entry(metrics(one["own"]), None if one["paired"] is None else metrics(one["paired"])) for one in record["cells"])
    cells.check(tuple(portion["participants"]), case="case" in portion)
    return key, cells


class Journal:
    """The portions a run has played, a line of JSON each. Opened only by the one who executes the run."""

    def __init__(self, path: Path):
        self.path = path
        self._cells: dict[str, Cells] = {}
        try:
            data = path.read_bytes()
        except FileNotFoundError:
            return
        whole = data[:data.rfind(b"\n") + 1]
        if len(whole) != len(data):  # a line that was being written when the run ended: its portion is played again
            with path.open("r+b") as file:
                file.truncate(len(whole))
                os.fsync(file.fileno())
        for number, line in enumerate(whole.split(b"\n")[:-1], 1):
            try:
                key, cells = decoded(arena_schema.parse(line.decode("utf-8")))
            except Exception as error:  # never skipped: its portion would be played twice, or the file is not this journal
                raise ArenaError(f"{path}:{number}: a broken line of the journal: {arena_api.described(error)}") from error
            self._cells[key] = cells

    def get(self, key: str) -> Cells | None:
        return self._cells.get(key)

    def append(self, portion: dict, cells: Cells, seconds: float, threads: int) -> Cells:
        """Keeps a played portion. Returns its cells as the journal reads them, so a run sees the same values and the same
        order of metrics whether it has just played a portion or reads it back."""
        record = {"key": portion_key(portion), "portion": portion, "cells": _encoded(cells), "seconds": round(seconds, 3), "threads": threads}
        line = json.dumps(record, ensure_ascii=False, allow_nan=False)
        with self.path.open("ab") as file:
            file.write(line.encode("utf-8") + b"\n")
            file.flush()
            os.fsync(file.fileno())
        key, kept = decoded(json.loads(line))
        self._cells[key] = kept
        return kept


# Executing a run


def _check_participants(participants) -> None:
    if isinstance(participants, str) or not participants or not all(isinstance(name, str) for name in participants):
        raise ArenaError(f"the participants of a portion must be a list of names, not {participants!r}")


def portion_call(portion: dict, root: Path, threads: int) -> Call:
    """The call of a portion as the journal holds it, played in `root` on `threads` threads."""
    participants = tuple(portion["participants"])
    if "case" in portion:
        return Call(participants, 0, 0, None, threads, portion["fields"], root, Case(**portion["case"]))
    return Call(participants, portion["first"], portion["seeds"], portion["others"], threads, portion["fields"], root)


def play_call(adapter: arena_api.Arena, program: str, call: Call, stop_requested: Callable[[], bool]) -> tuple[Cells, float]:
    """The cells the program, `program` below `call.root`, answers `call` with, and the seconds it ran. Raises `Stopped` when
    `stop_requested` says so, and `ArenaError` with the end of the program's stderr when it fails or its answer cannot be read."""
    argv = arena_project.program_argv(call.root / program, adapter.command(call))
    started = time.monotonic()
    finished = arena_host.run_portion(argv, call.root, stop_requested)
    seconds = time.monotonic() - started
    if finished is None:
        raise Stopped()
    tail = finished.errors.decode("utf-8", errors="replace").strip()[-STDERR_TAIL_CHARACTERS:]
    said = f"\n{tail}" if tail else ""
    if finished.returncode:
        raise ArenaError(f"the program exited with {finished.returncode}{said}")
    try:
        cells = adapter.read(call, finished.output.decode("utf-8"))
        if not isinstance(cells, Cells):
            raise ArenaError(f"read() returned {type(cells).__name__}, not Cells")
        cells.check(call.participants, call.case is not None)
    except Exception as error:
        raise ArenaError(f"the answer of the program cannot be read: {arena_api.described(error)}{said}") from error
    return cells, seconds


def task_fields_of(adapter: arena_api.Arena, task: dict) -> dict:
    """The game's own fields of `task`, as a portion gets them."""
    return {name: task[name] for name in adapter.task_fields().get("properties", {}) if name in task}


class Context:
    """What a kind runs in. `task` is the task's object, `portion_cells` the participant x seed pairs of a portion, `scale`
    the run's, `has_cases` true for a kind that plays cases. `current_stage`, `current_tables`, `progress`, `remaining` and
    `unit`, that of the speed, are what the run shows of itself."""

    def __init__(self, folder: Path, info: dict, adapter: arena_api.Arena, kind: Kind, control: Control):
        self.folder = folder
        self.task: dict = info["task"]
        self.scale: float = info["scale"]
        self.portion_cells: int = info["portionCells"]
        self.current_stage: dict | None = None
        self.current_tables: list[Table] = []
        self.done = False
        self.unit = adapter.unit
        self._info = info
        self._adapter = adapter
        self._control = control
        self._task_fields = task_fields_of(adapter, self.task)
        self._ranges = list(kind.ranges(self.task))
        game_list = None if info["register"] is None else folder / info["register"]
        self._register = arena_seeds.Register(folder.parent / arena_seeds.LOCAL_NAME, game_list)
        self._journal = Journal(folder / JOURNAL_FILE)
        self._asked: set[str] = set()
        self._looked = -math.inf
        self._pairs_asked = 0
        self._cases = list(kind.cases(self.task))
        self.has_cases = bool(self._cases)
        if self.has_cases:
            # A case counts once per participant, so the speed is not one of cases.
            self.unit = "case plays/s"
            # The share of the cases this run plays, so that a rehearsal's progress reaches 1.
            self._work = kind.work(self.task, []) * len(self.cases()) // len(self._cases)
        else:
            self._work = kind.work(self.task, [self.range(held.name) for held in self._ranges])

    @property
    def progress(self) -> float:
        """The share of the kind's work that has been asked for, 0 .. 1."""
        if self.done:
            return 1.0
        return min(1.0, max(0.0, self._pairs_asked / self._work)) if self._work > 0 else 0.0

    @property
    def remaining(self) -> int:
        """The participant x seed (or case) pairs of the kind's work that have not been asked for."""
        return max(0, self._work - self._pairs_asked)

    def range(self, name: str) -> Range:
        """The seeds the run plays for the task's range `name`: the declared ones, or for a scaled run fewer of them, far
        above the real ones."""
        found = next((held for held in self._ranges if held.name == name), None)
        if found is None:
            raise ArenaError(f"the task has no range '{name}'")
        if self.scale >= 1:
            return found
        return dataclasses.replace(found, first=found.first + self._info["scaleShift"], seeds=max(2, round(found.seeds * self.scale)))

    def cases(self) -> list[Case]:
        """The cases this run plays: the task's, or for a scaled run fewer of them, spread evenly over the task's order."""
        count = len(self._cases)
        if self.scale >= 1 or not count:
            return list(self._cases)
        kept = max(1, round(count * self.scale))
        return [self._cases[index * count // kept] for index in range(kept)]

    def play(self, participants, first: int, seeds: int, others: str | None = None, fields: dict | None = None) -> Cells:
        """The cells of one portion: from the journal when the run has played it, else from the program. `fields` are the
        range's fields of the game."""
        try:
            _check_participants(participants)
            if type(first) is not int or type(seeds) is not int or first < 0 or seeds < 1:
                raise ArenaError(f"a portion needs a first seed of at least 0 and at least 1 seed, not {first!r} and {seeds!r}")
            if others is not None and not isinstance(others, str):
                raise ArenaError(f"'others' of a portion must be a string or None, not {others!r}")
            key, cells = self._answer({"participants": list(participants), "first": first, "seeds": seeds, "others": others,
                                       "fields": {**self._task_fields, **(fields or {})}})
        except Exception as error:
            raise _PortionFailed(f"the portion of {seeds} seeds from {first}: {arena_api.described(error)}") from error
        self._count(key, len(participants) * seeds)
        return cells

    def play_case(self, participants, case: Case, fields: dict | None = None) -> Cells:
        """The cells of one case, like `play`'s; no seed is claimed for it. `fields` are the game's fields of the case."""
        try:
            _check_participants(participants)
            key, cells = self._answer({"participants": list(participants), "case": {"name": case.name, "params": case.params},
                                       "fields": {**self._task_fields, **(fields or {})}})
        except Exception as error:
            raise _PortionFailed(f"the portion of the case '{getattr(case, 'name', case)}': {arena_api.described(error)}") from error
        self._count(key, len(participants))
        return cells

    def _answer(self, portion: dict) -> tuple[str, Cells]:
        """The portion's key and its cells, from the journal or played now."""
        # Through JSON, so the adapter gets the same values the journal's key is made of.
        portion = json.loads(json.dumps(portion, allow_nan=False))
        key = portion_key(portion)
        cells = self._journal.get(key)
        if cells is None:
            return key, self._play_new(portion)
        # A replay plays nothing, so only here can a long one be paused or stopped.
        if time.monotonic() - self._looked >= REPLAY_LOOK_SECONDS:
            self._looked = time.monotonic()
            self._control.replaying()
        return key, cells

    def _count(self, key: str, pairs: int) -> None:
        if key not in self._asked:
            self._asked.add(key)
            self._pairs_asked += pairs

    def _claim(self, first: int, seeds: int) -> None:
        if self.scale >= 1:
            self._register.claim(self._info["name"], self._info["fingerprint"], self._ranges, first, seeds)
        elif first < self._info["scaleShift"] or first + seeds > self._info["seedLimit"]:
            # A scaled run records nothing, so it must not look at a seed a real run could be judged on.
            raise ArenaError("a scaled run may play only the seeds of `context.range`: a bug of its kind")

    def _play_new(self, portion: dict) -> Cells:
        threads = self._control.before_portion()
        call = portion_call(portion, self.folder / FILES_DIR, threads)
        if call.case is None:
            self._claim(call.first, call.seeds)
            asked, played_on = call.seeds, f"{call.seeds} seeds from {call.first}"
        else:
            asked, played_on = 1, f"the case '{call.case.name}'"
        cells, seconds = play_call(self._adapter, self._info["program"], call, self._control.stop_requested)
        cells = self._journal.append(portion, cells, seconds, threads)
        self.log(f"played {','.join(call.participants)} on {played_on} in {seconds:.1f} s")
        self._control.played(self, len(call.participants) * asked, seconds)
        return cells

    def stage(self, name: str, index: int, count: int) -> None:
        """The part of the run that is being played: number `index`, from 1, of `count`."""
        if not isinstance(name, str) or type(index) is not int or type(count) is not int or not 1 <= index <= count:
            raise ArenaError(f"a stage is a name and its number from 1 of a count, not {name!r}, {index!r}, {count!r}")
        self.current_stage = {"name": name, "index": index, "count": count}

    def tables(self, tables: list[Table]) -> None:
        """The results so far, instead of the ones given before."""
        for table in tables:
            table.check()
        self.current_tables = list(tables)

    def report(self, markdown: str) -> None:
        """Replaces the run's report."""
        arena_host.write_atomic(self.folder / REPORT_FILE, markdown)

    def log(self, line: str) -> None:
        append_log(self.folder, line)


def check_copies(folder: Path, info: dict) -> None:
    """Raises `ArenaError` when a file the run copied is gone or changed."""
    for name, digest in info["copies"].items():
        path = folder / name
        if not path.is_file() or _digest(path) != digest:
            raise ArenaError(f"{path}: the run's copy is gone or changed: the journal belongs to the one that was made")


def execute(folder: Path, control: Control | None = None) -> Context:
    """Plays the run in `folder` from its start to its end in this process; the portions of its journal are not played again.
    Raises `Stopped` when `control` stops it and `RunFailed` when it cannot go on. One process at a time may execute a run."""
    folder = Path(folder).resolve()
    info = read_info(folder)
    control = control or Control()
    try:
        check_copies(folder, info)
        adapter = arena_project.load_adapter(folder / ADAPTER_DIR / info["adapter"])
        kind = arena_tasks.kinds_of(adapter)[info["task"]["kind"]]
        context = Context(folder, info, adapter, kind, control)
        control.begin(context)
        context.log("started")
        kind.run(context)
    except Stopped:
        append_log(folder, "stopped")
        raise
    except (_PortionFailed, Exception) as error:
        reason = str(error) if isinstance(error, _PortionFailed) else arena_api.described(error)
        trace = "" if isinstance(error, (_PortionFailed, ArenaError)) else f"\n{traceback.format_exc()}"
        append_log(folder, f"failed: {reason}{trace}")
        raise RunFailed(reason) from error
    context.done = True
    context.log("done")
    return context
