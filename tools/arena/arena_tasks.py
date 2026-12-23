"""Reading and checking the task files of a game."""

from __future__ import annotations

import hashlib
import json
import math
import re
from dataclasses import dataclass
from pathlib import Path

import arena_api
import arena_compare
import arena_host
import arena_project
import arena_schema
import arena_seeds
import arena_sweep
from arena_api import ArenaError, Case, Kind, Range, Refused

TASK_NAME_RE = re.compile(r"[A-Za-z0-9._-]+")
# A change of these leaves a task the same task: its seeds stay its own.
OUTSIDE_FINGERPRINT = ("$schema", "title", "description", "portionCells")


class InvalidTask(Refused):
    """A task file that cannot be played as it is; `problems` has every reason found."""

    def __init__(self, problems: list[str], name: str | None = None):
        super().__init__("; ".join(problems))
        self.problems = problems
        self.name = name  # set for a task file from outside the folder, which `check_tasks` holds under it


@dataclass(frozen=True)
class Catalog:
    """A checkout with its adapter, every kind of run it has and the schema of each kind's tasks."""

    project: arena_project.Project
    adapter: arena_api.Arena
    kinds: dict[str, Kind]
    schemas: dict[str, dict]


@dataclass(frozen=True)
class Source:
    """Where a task was read from: a file of the tasks folder, a file elsewhere, or one made for a todo entry (`entry`)."""

    kind: str  # "folder", "file" or "entry"
    path: str  # as the person gave it; for a folder task, below the root
    entry: str | None = None

    def as_json(self) -> dict:
        return {"kind": self.kind, "path": self.path, "entry": self.entry}


@dataclass(frozen=True)
class Task:
    name: str
    data: dict
    kind: Kind
    ranges: tuple[Range, ...]
    fingerprint: str
    source: Source | None = None
    cases: tuple[Case, ...] = ()


def kinds_of(adapter: arena_api.Arena) -> dict[str, Kind]:
    """Every kind of run of a game by name: the engine's and the adapter's own."""
    engine = {"compare": arena_compare.Compare(arena_schema.range_object(adapter.range_fields()))}
    if adapter.sweeps:
        engine[arena_project.SWEEP_KIND] = arena_sweep.Sweep()
    return {**engine, **adapter.kinds()}


def open_catalog(project: arena_project.Project) -> Catalog:
    adapter = arena_project.load_adapter(project.adapter)
    try:
        kinds = kinds_of(adapter)
        game_fields = adapter.task_fields()
        schemas = {name: arena_schema.task_schema(name, kind.fields(), game_fields) for name, kind in kinds.items()}
    except Exception as error:  # whatever a game's methods raise is reported with its file
        reason = str(error) if isinstance(error, ArenaError) else f"{type(error).__name__}: {error}"
        raise ArenaError(f"{project.adapter}: {reason}") from error
    return Catalog(project, adapter, kinds, schemas)


def fingerprint(data: dict) -> str:
    """What owns the seeds a task has played: its content, not its file or its words."""
    content = {key: value for key, value in data.items() if key not in OUTSIDE_FINGERPRINT}
    return hashlib.sha256(json.dumps(content, sort_keys=True, separators=(",", ":"), ensure_ascii=False).encode("utf-8")).hexdigest()


def task_names(project: arena_project.Project) -> list[str]:
    return sorted(path.stem for path in project.tasks.glob("*.json")
                  if TASK_NAME_RE.fullmatch(path.stem) and path != project.schema and path.is_file())


def _range_problems(project: arena_project.Project, ranges: tuple[Range, ...]) -> list[str]:
    # The seeds from `scale_shift` on are those of scaled runs.
    limit = min(project.seed_limit, project.scale_shift)
    problems = []
    for index, held in enumerate(ranges):
        for earlier in ranges[:index]:
            if earlier.name == held.name:
                problems.append(f"two ranges are named '{held.name}'")
            if arena_seeds.conflict(earlier, held):
                problems.append(f"the ranges '{earlier.name}' and '{held.name}' overlap and one of them is judged")
        if held.seeds < 2:
            problems.append(f"range '{held.name}': needs at least 2 seeds, one has no interval")
        if held.first < 0 or held.first + held.seeds > limit:
            problems.append(f"range '{held.name}': the seeds {arena_seeds.span(held)} do not lie within 0 .. {limit - 1}")
    return problems


def _case_problems(cases: tuple[Case, ...], ranges: tuple[Range, ...]) -> list[str]:
    problems = ["a task plays seed ranges or cases, not both"] if cases and ranges else []
    names = set()
    for case in cases:
        if not isinstance(case.name, str) or not case.name:
            problems.append(f"a case needs a name, not {case.name!r}")
        elif case.name in names:
            problems.append(f"two cases are named '{case.name}'")
        else:
            names.add(case.name)
        for key, value in case.params.items():
            if not isinstance(value, (str, int, float)) or (isinstance(value, float) and not math.isfinite(value)):
                problems.append(f"case '{case.name}': '{key}' must be a string, a finite number or a boolean, not {value!r}")
    return problems


def load_task_data(catalog: Catalog, name: str, path: Path, source: Source) -> Task:
    """The task file `path` as the task `name`, checked on its own: the register and the program are not asked."""
    try:
        data = arena_schema.parse(arena_host.read_text(path))
    except (OSError, ValueError) as error:
        raise InvalidTask([f"{path}: cannot be read: {error}"], name) from error
    if not isinstance(data, dict):
        raise InvalidTask([f"{path}: a task must be an object"], name)
    kind_name = data.get("kind")
    if not isinstance(kind_name, str) or kind_name not in catalog.kinds:
        said = "the key 'kind' is missing" if "kind" not in data else f"kind: there is no kind {json.dumps(kind_name, ensure_ascii=False)}"
        raise InvalidTask([f"{said} (the kinds: {', '.join(sorted(catalog.kinds))})"], name)
    problems = arena_schema.validate(data, catalog.schemas[kind_name])
    if problems:
        raise InvalidTask(problems, name)
    kind = catalog.kinds[kind_name]
    try:
        ranges = tuple(kind.ranges(data))
        problems = _range_problems(catalog.project, ranges) + list(kind.check(data))
        # Asked only of a task that passed the rest: a kind builds its cases from values its `check` has looked at.
        cases = () if problems else tuple(kind.cases(data))
        problems = problems or _case_problems(cases, ranges)
    except Exception as error:  # a game's kind may trip over a task its schema let through
        raise InvalidTask([f"the kind '{kind_name}' fails on this task: {type(error).__name__}: {error}"], name) from error
    if problems:
        raise InvalidTask(problems, name)
    return Task(name, data, kind, ranges, fingerprint(data), source, cases)


def _check_name(name: str) -> None:
    if not TASK_NAME_RE.fullmatch(name):
        raise InvalidTask([f"'{name}' is not a task name (letters, digits, '.', '_' and '-')"], name)


def load_task(catalog: Catalog, name: str) -> Task:
    """The task `<tasks>/<name>.json`."""
    _check_name(name)
    path = catalog.project.tasks / f"{name}.json"
    source = Source("folder", (catalog.project.tasks.relative_to(catalog.project.root) / path.name).as_posix())
    return load_task_data(catalog, name, path, source)


def read_task_file(catalog: Catalog, path: Path, name: str | None = None) -> Task | InvalidTask:
    """The task file `path` anywhere on disk, read once; the problems when it makes no task, never an error.
    The name is `name` (the id of a todo entry the file was written for) or the file's stem."""
    path = Path(path)
    held = name or path.stem
    try:
        _check_name(held)
        if held in task_names(catalog.project):
            raise InvalidTask([f"a task of the tasks folder is named '{held}': give the file another name"], held)
        source = Source("file" if name is None else "entry", path.as_posix(), name)
        return load_task_data(catalog, held, path, source)
    except InvalidTask as error:
        return error
    except Exception as error:  # a file that cannot be read must not stop `check`
        return InvalidTask([f"{path}: cannot be read: {type(error).__name__}: {error}"], held)


def register_of(project: arena_project.Project) -> arena_seeds.Register:
    return arena_seeds.Register(project.home / arena_seeds.LOCAL_NAME, project.seed_ranges)


@dataclass(frozen=True)
class Checked:
    """A task file as it can be played now: `task` is None when the file makes no task."""

    task: Task | None
    problems: list[str]  # every reason why it cannot start; empty when it can


def _loaded(catalog: Catalog, name: str) -> Task | InvalidTask:
    try:
        return load_task(catalog, name)
    except InvalidTask as error:
        return error
    except Exception as error:  # one file must not take the others with it
        return InvalidTask([f"{name}.json: cannot be read: {type(error).__name__}: {error}"])


def _seed_problems(catalog: Catalog, task: Task, others: dict[str, Task | InvalidTask]) -> list[str]:
    if not task.ranges:  # a task of cases must not wait for a list of seeds to be readable
        return []
    # A task that cannot be played declares nothing, and shows its own problems.
    declared = {name: list(other.ranges) for name, other in others.items() if name != task.name and isinstance(other, Task)}
    try:
        return register_of(catalog.project).conflicts(list(task.ranges), task.fingerprint, declared)
    except ArenaError as error:
        return [str(error)]


def _program_problems(catalog: Catalog) -> list[str]:
    try:
        program = arena_project.relative_path(catalog.adapter.program(), "program()")
    except Exception as error:
        return [f"the adapter's program() fails: {error}"]
    if not (catalog.project.root / program).is_file():
        return [f"the program is not built: {program.as_posix()}"]
    return []


def check_tasks(catalog: Catalog, names: list[str], outside: Task | InvalidTask | None = None) -> dict[str, Checked]:
    """What stands against starting each of the tasks `names` now, with every task file of the game read once.
    `outside` is a task read from elsewhere by `read_task_file`: it stands in the folder's place under its name."""
    held = {name: _loaded(catalog, name) for name in dict.fromkeys([*task_names(catalog.project), *names]) if outside is None or name != outside.name}
    if outside is not None:
        held[outside.name] = outside
    program = _program_problems(catalog)
    checked = {}
    for name in names:
        task = held[name]
        if isinstance(task, Task):
            checked[name] = Checked(task, _seed_problems(catalog, task, held) + program)
        else:
            checked[name] = Checked(None, task.problems + program)
    return checked


def problems(catalog: Catalog, name: str, outside: Task | InvalidTask | None = None) -> list[str]:
    """Every reason why the task cannot start now; empty when it can."""
    return check_tasks(catalog, [name], outside)[name].problems
