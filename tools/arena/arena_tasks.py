"""Reading and checking the task files of a game."""

from __future__ import annotations

import hashlib
import json
import re
from dataclasses import dataclass

import arena_api
import arena_compare
import arena_host
import arena_project
import arena_schema
import arena_seeds
from arena_api import ArenaError, Kind, Range, Refused

TASK_NAME_RE = re.compile(r"[A-Za-z0-9._-]+")
# A change of these leaves a task the same task: its seeds stay its own.
OUTSIDE_FINGERPRINT = ("$schema", "title", "description", "portionCells")


class InvalidTask(Refused):
    """A task file that cannot be played as it is; `problems` has every reason found."""

    def __init__(self, problems: list[str]):
        super().__init__("; ".join(problems))
        self.problems = problems


@dataclass(frozen=True)
class Catalog:
    """A checkout with its adapter, every kind of run it has and the schema of each kind's tasks."""

    project: arena_project.Project
    adapter: arena_api.Arena
    kinds: dict[str, Kind]
    schemas: dict[str, dict]


@dataclass(frozen=True)
class Task:
    name: str
    data: dict
    kind: Kind
    ranges: tuple[Range, ...]
    fingerprint: str


def kinds_of(adapter: arena_api.Arena) -> dict[str, Kind]:
    """Every kind of run of a game by name: the engine's and the adapter's own."""
    return {"compare": arena_compare.Compare(arena_schema.range_object(adapter.range_fields())), **adapter.kinds()}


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


def task_names(catalog: Catalog) -> list[str]:
    project = catalog.project
    return sorted(path.stem for path in project.tasks.glob("*.json") if TASK_NAME_RE.fullmatch(path.stem) and path != project.schema)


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


def load_task(catalog: Catalog, name: str) -> Task:
    """The task `<tasks>/<name>.json`, checked on its own: the register and the program are not asked."""
    if not TASK_NAME_RE.fullmatch(name):
        raise InvalidTask([f"'{name}' is not a task name (letters, digits, '.', '_' and '-')"])
    path = catalog.project.tasks / f"{name}.json"
    try:
        data = arena_schema.parse(arena_host.read_text(path))
    except (OSError, ValueError) as error:
        raise InvalidTask([f"{path}: cannot be read: {error}"]) from error
    if not isinstance(data, dict):
        raise InvalidTask([f"{path}: a task must be an object"])
    kind_name = data.get("kind")
    if not isinstance(kind_name, str) or kind_name not in catalog.kinds:
        said = "the key 'kind' is missing" if "kind" not in data else f"kind: there is no kind {json.dumps(kind_name, ensure_ascii=False)}"
        raise InvalidTask([f"{said} (the kinds: {', '.join(sorted(catalog.kinds))})"])
    problems = arena_schema.validate(data, catalog.schemas[kind_name])
    if problems:
        raise InvalidTask(problems)
    kind = catalog.kinds[kind_name]
    try:
        ranges = tuple(kind.ranges(data))
        problems = _range_problems(catalog.project, ranges) + list(kind.check(data))
    except Exception as error:  # a game's kind may trip over a task its schema let through
        raise InvalidTask([f"the kind '{kind_name}' fails on this task: {type(error).__name__}: {error}"]) from error
    if problems:
        raise InvalidTask(problems)
    return Task(name, data, kind, ranges, fingerprint(data))


def register_of(project: arena_project.Project) -> arena_seeds.Register:
    return arena_seeds.Register(project.home / arena_seeds.LOCAL_NAME, project.seed_ranges)


def _seed_problems(catalog: Catalog, task: Task) -> list[str]:
    declared = {}
    for name in task_names(catalog):
        if name == task.name:
            continue
        try:
            declared[name] = list(load_task(catalog, name).ranges)
        except InvalidTask:
            continue  # it cannot be played, and shows its own problems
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


def problems(catalog: Catalog, name: str) -> list[str]:
    """Every reason why the task cannot start now; empty when it can."""
    try:
        found = _seed_problems(catalog, load_task(catalog, name))
    except InvalidTask as error:
        found = list(error.problems)
    return found + _program_problems(catalog)
