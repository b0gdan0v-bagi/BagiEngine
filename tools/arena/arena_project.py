"""The game a command works for: the block of its rules file, the runs' home and its adapter (`tools/arena/CLAUDE.md`)."""

from __future__ import annotations

import importlib.util
import itertools
import json
import os
import posixpath
import re
import sys
from dataclasses import dataclass
from pathlib import Path

import arena_api
from arena_api import ArenaError

ARENA_DIR = Path(__file__).resolve().parent
RULES_FILE = Path(".claude/rules/arena-project.md")
BLOCK_RE = re.compile(r"^## Arena\s*$.*?```json\n(.*?)\n```", re.DOTALL | re.MULTILINE)
APP_RE = re.compile(r"[a-z0-9-]+")
REQUIRED_KEYS = ("app", "adapter", "tasks", "runTool")
OPTIONAL_KEYS = ("seedRanges", "schema", "seedLimit", "scaleShift")
DEFAULT_SCHEMA_NAME = "task.schema.json"
DEFAULT_SEED_LIMIT = 2**32
DEFAULT_SCALE_SHIFT = 1_000_000_000
ENGINE_KINDS = ("compare",)
# The engine's kind that only an adapter with `sweeps` has: without it a game may have a kind of this name of its own.
SWEEP_KIND = "sweep"
HOME_ENV = "BAGI_ARENA_HOME"

_adapter_numbers = itertools.count(1)


@dataclass(frozen=True)
class Project:
    """The rules block of a checkout; every path is absolute."""

    root: Path
    app: str
    adapter: Path
    tasks: Path
    run_tool: tuple[str, ...]
    seed_ranges: Path | None
    schema: Path
    seed_limit: int
    scale_shift: int

    @property
    def home(self) -> Path:
        """The folder of this game's runs and of its list of played seeds."""
        return arena_home() / self.app


def arena_home() -> Path:
    """The folder of the runs of every game of this PC."""
    override = os.environ.get(HOME_ENV)
    return Path(override).resolve() if override else Path.home() / ".bagi-ci" / "arena"


def relative_path(value, where: str) -> Path:
    """`value` as a path below a root, normalised; refused when it is absolute, is the root or leaves it."""
    if isinstance(value, Path):
        value = value.as_posix()
    if not isinstance(value, str) or not value:
        raise ArenaError(f"{where} must be a path relative to the root")
    normal = posixpath.normpath(value.replace("\\", "/"))
    if Path(value).anchor or normal.startswith("/") or normal == "." or normal == ".." or normal.startswith("../"):
        raise ArenaError(f"{where} must be a path below the root, not '{value}'")
    return Path(normal)


def load_project(root: Path) -> Project:
    """The project of the checkout at `root`."""
    root = Path(root).resolve()
    rules = root / RULES_FILE
    if not rules.is_file():
        raise ArenaError(f"{rules} not found: run from the root of a game that has an arena, or name it with --root")
    found = BLOCK_RE.search(rules.read_text(encoding="utf-8"))
    if not found:
        raise ArenaError(f"{rules}: no ```json block under '## Arena'")
    try:
        block = json.loads(found.group(1))
    except json.JSONDecodeError as error:
        raise ArenaError(f"{rules}: the block under '## Arena' is not JSON: {error}") from error
    if not isinstance(block, dict):
        raise ArenaError(f"{rules}: the block under '## Arena' must be an object")
    for key in block:
        if key not in REQUIRED_KEYS + OPTIONAL_KEYS:
            raise ArenaError(f"{rules}: unknown key '{key}'")
    for key in REQUIRED_KEYS:
        if key not in block:
            raise ArenaError(f"{rules}: the key '{key}' is missing")

    def path_of(key: str) -> Path:
        return relative_path(block[key], f"{rules}: '{key}'")

    def number_of(key: str, default: int) -> int:
        value = block.get(key, default)
        if isinstance(value, bool) or not isinstance(value, int) or value <= 0:
            raise ArenaError(f"{rules}: '{key}' must be a whole number above 0")
        return value

    app = block["app"]
    if not isinstance(app, str) or not APP_RE.fullmatch(app):
        raise ArenaError(f"{rules}: 'app' must be made of a-z, 0-9 and '-'")
    adapter = path_of("adapter")
    if adapter.suffix != ".py" or adapter.parent == Path("."):
        raise ArenaError(f"{rules}: 'adapter' must be a .py file in a folder of its own, not in the root")
    tasks = path_of("tasks")
    run_tool = block["runTool"]
    if not isinstance(run_tool, list) or not run_tool or not all(isinstance(part, str) and part for part in run_tool):
        raise ArenaError(f"{rules}: 'runTool' must be a command: a non-empty list of strings")
    seed_limit = number_of("seedLimit", DEFAULT_SEED_LIMIT)
    scale_shift = number_of("scaleShift", DEFAULT_SCALE_SHIFT)
    if 2 * scale_shift > seed_limit:
        raise ArenaError(f"{rules}: 'scaleShift' ({scale_shift}) must be at most half of 'seedLimit' ({seed_limit}): the seeds of scaled runs lie above it")
    return Project(
        root=root,
        app=app,
        adapter=root / adapter,
        tasks=root / tasks,
        run_tool=tuple(run_tool),
        seed_ranges=root / path_of("seedRanges") if "seedRanges" in block else None,
        schema=root / (path_of("schema") if "schema" in block else tasks.parent / DEFAULT_SCHEMA_NAME),
        seed_limit=seed_limit,
        scale_shift=scale_shift,
    )


def load_adapter(file: Path) -> arena_api.Arena:
    """An instance of the class `Arena` of the adapter module `file`, which can import `arena_api` and its neighbours."""
    file = Path(file).resolve()
    if not file.is_file():
        raise ArenaError(f"{file}: no such adapter")
    for folder in (str(file.parent), str(ARENA_DIR)):  # the engine's folder ends up first: no file of a game stands in for it
        if folder in sys.path:
            sys.path.remove(folder)
        sys.path.insert(0, folder)
    name = f"arena_adapter_{next(_adapter_numbers)}"  # two games' `adapter.py` in one process must not be one module
    spec = importlib.util.spec_from_file_location(name, file)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    try:
        spec.loader.exec_module(module)
        adapter_class = getattr(module, "Arena", None)
        if not isinstance(adapter_class, type) or not issubclass(adapter_class, arena_api.Arena) or adapter_class is arena_api.Arena:
            raise ArenaError("it defines no class 'Arena' over arena_api.Arena")
        adapter = adapter_class()
        _check_adapter(adapter)
    except Exception as error:  # whatever a game's module raises is reported with its file
        del sys.modules[name]
        reason = str(error) if isinstance(error, ArenaError) else f"{type(error).__name__}: {error}"
        raise ArenaError(f"{file}: the adapter cannot be loaded: {reason}") from error
    return adapter


def _check_adapter(adapter: arena_api.Arena) -> None:
    cells = getattr(adapter, "portion_cells", None)
    if isinstance(cells, bool) or not isinstance(cells, int) or cells <= 0:
        raise ArenaError("'portion_cells' must be a whole number above 0")
    if not isinstance(adapter.unit, str) or not adapter.unit:
        raise ArenaError("'unit' must be a non-empty string")
    if not isinstance(adapter.sweeps, bool):
        raise ArenaError("'sweeps' must be True or False")
    kinds = adapter.kinds()
    if not isinstance(kinds, dict) or not all(isinstance(name, str) and name and isinstance(kind, arena_api.Kind) for name, kind in kinds.items()):
        raise ArenaError("'kinds' must return a dict of a name to a Kind")
    for name in ENGINE_KINDS + ((SWEEP_KIND,) if adapter.sweeps else ()):
        if name in kinds:
            raise ArenaError(f"'kinds' redefines the engine's kind '{name}'")


def program_argv(program: Path, arguments: list[str]) -> list[str]:
    """How a portion's program is started: a Python script runs on the interpreter of the runner. `program` is absolute
    (Windows looks a relative program up from the caller's folder, not from the one the child starts in)."""
    head = [sys.executable, str(program)] if program.suffix.lower() == ".py" else [str(program)]
    return head + list(arguments)
