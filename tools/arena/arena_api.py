"""All an adapter of a game imports (`tools/arena/CLAUDE.md`, "The adapter")."""

from __future__ import annotations

import abc
import math
from dataclasses import dataclass, field
from pathlib import Path


class ArenaError(Exception):
    """An error of the runner, of the game's files or of its adapter: the command line prints it and exits with 1."""


class Refused(ArenaError):
    """Wrong arguments, an invalid task or a refused command, with nothing changed: exit code 2."""


def described(error: BaseException) -> str:
    """The words of the runner for a caught error: an `ArenaError` is written for a person and stands as it is, anything else is
    named by its type too."""
    return str(error) if isinstance(error, ArenaError) else f"{type(error).__name__}: {error}"


@dataclass(frozen=True)
class Case:
    """A deterministic case a run plays instead of seeds: its name, unique in the task, and its parameters."""

    name: str
    params: dict  # parameter name to a string, a finite number or a boolean


@dataclass(frozen=True)
class Call:
    """One portion: the same participants on the seeds `first .. first + seeds - 1`, or on one case. A case call has `case`
    set, `first` and `seeds` 0 and `others` None."""

    participants: tuple[str, ...]
    first: int
    seeds: int
    others: str | None
    threads: int
    fields: dict  # the game's fields of the task, then those of the range over them
    root: Path  # the folder the portion runs in, laid out like the checkout
    case: Case | None = None


@dataclass(frozen=True)
class Cell:
    """One metric over `seeds` seeds: the mean and the half-width of its 95 % interval. Of a case it is the value itself, with
    no half-width and 1 for the seeds (`case_cells`)."""

    mean: float
    half: float
    seeds: int


@dataclass(frozen=True)
class Entry:
    """The metrics of one participant. `paired` is its difference to the first participant on the same seeds, None for the first."""

    own: dict[str, Cell]
    paired: dict[str, Cell] | None = None


@dataclass(frozen=True)
class Cells:
    """The answer of a portion: one entry per participant, in the order of the call."""

    entries: tuple[Entry, ...]

    def __post_init__(self) -> None:
        object.__setattr__(self, "entries", tuple(self.entries))

    def __len__(self) -> int:
        return len(self.entries)

    def __getitem__(self, index: int) -> Entry:
        return self.entries[index]

    def __iter__(self):
        return iter(self.entries)

    def check(self, participants: tuple[str, ...], case: bool = False) -> None:
        """Raises `ArenaError` naming the field that does not answer a call of `participants`, on seeds or on a `case`."""
        if len(self.entries) != len(participants):
            raise ArenaError(f"cells: {len(self.entries)} entries for {len(participants)} participants")
        for index, entry in enumerate(self.entries):
            where = f"cells[{index}]"
            if not isinstance(entry, Entry):
                raise ArenaError(f"{where} is not an Entry")
            _check_metrics(entry.own, f"{where}.own")
            if case:
                if entry.paired is not None or any(cell.half != 0 or cell.seeds != 1 for cell in entry.own.values()):
                    raise ArenaError(f"{where} of a case must be values only, as `case_cells` makes them: no half-width, 1 for the seeds and no paired")
            elif index == 0:
                if entry.paired is not None:
                    raise ArenaError(f"{where}.paired must be None: the first participant is what the others are paired with")
            else:
                _check_metrics(entry.paired, f"{where}.paired")


def case_cells(values: list[dict[str, float]]) -> Cells:
    """The answer of a case call from the metrics of each participant, in the call's order. A metric a case has no value for
    (a solution that diverged) is left out of its dict."""
    return Cells(Entry({name: Cell(value, 0.0, 1) for name, value in metrics.items()}) for metrics in values)


def _check_metrics(metrics, where: str) -> None:
    if not isinstance(metrics, dict):
        raise ArenaError(f"{where} must be a dict of metric name to Cell")
    for name, cell in metrics.items():
        if not isinstance(name, str) or not name:
            raise ArenaError(f"{where}: a metric name must be a non-empty string, not {name!r}")
        at = f"{where}[{name!r}]"
        if not isinstance(cell, Cell):
            raise ArenaError(f"{at} is not a Cell")
        for key in ("mean", "half"):
            value = getattr(cell, key)
            if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
                raise ArenaError(f"{at}.{key} must be a finite number, not {value!r}")
        if cell.half < 0:
            raise ArenaError(f"{at}.half must not be negative: {cell.half!r}")
        if isinstance(cell.seeds, bool) or not isinstance(cell.seeds, int) or cell.seeds < 0:
            raise ArenaError(f"{at}.seeds must be a whole number of at least 0, not {cell.seeds!r}")


@dataclass(frozen=True)
class Table:
    """A table of a run's results so far: the cells of `rows` are strings and numbers only."""

    title: str
    columns: list[str]
    rows: list[list[str | int | float]]

    def check(self) -> None:
        """Raises `ArenaError` for a table that cannot be shown: a row of another width, a cell that is neither a string nor
        a finite number."""
        if not isinstance(self.title, str) or not isinstance(self.columns, list) or not all(isinstance(name, str) for name in self.columns):
            raise ArenaError("a table needs a title and a list of column names, all strings")
        for row in self.rows:
            if not isinstance(row, list) or len(row) != len(self.columns):
                raise ArenaError(f"table '{self.title}': a row must be a list of {len(self.columns)} cells, not {row!r}")
            for value in row:
                if isinstance(value, bool) or not isinstance(value, (str, int, float)) or (isinstance(value, float) and not math.isfinite(value)):
                    raise ArenaError(f"table '{self.title}': a cell must be a string or a finite number, not {value!r}")


@dataclass(frozen=True)
class Verdict:
    """The answer of a verdict's rule: whether every condition holds, and a line per condition with its numbers."""

    passed: bool
    lines: list[str]


def pool(portions: list[Cells]) -> Cells:
    """The answers of portions of the same participants on different seeds as one (`tools/arena/CLAUDE.md`, "Pooling")."""
    import arena_stats  # it imports this module

    return arena_stats.pool(portions)


def judge(cells_by_range: dict[str, dict[str, Entry]], rule: dict, player: str | None = None) -> Verdict:
    """The verdict of `rule` (`metric`, `above`, `notBelow`, `player`) on pooled entries, by range name and participant; a
    kind that finds its winner itself names it in `player` (`tools/arena/CLAUDE.md`, "The verdict")."""
    import arena_compare  # it imports this module

    return arena_compare.judge(cells_by_range, rule, player)


RANGE_KEYS = ("name", "first", "seeds", "judged", "others")


@dataclass(frozen=True)
class Range:
    """Seeds a task may play. A `judged` range gives a verdict, so its seeds must be ones nobody has looked at before."""

    name: str
    first: int
    seeds: int
    judged: bool = False
    others: str | None = None
    fields: dict = field(default_factory=dict)  # the game's fields of the range

    @classmethod
    def of(cls, declared: dict) -> Range:
        """The range of a task's range object: the keys that are not an attribute here are the game's fields."""
        common = {key: value for key, value in declared.items() if key in RANGE_KEYS}
        return cls(**common, fields={key: value for key, value in declared.items() if key not in RANGE_KEYS})


def no_fields() -> dict:
    return {"properties": {}, "required": []}


class Kind(abc.ABC):
    """A kind of run. It must be a deterministic function of the task and the answers it gets: a resumed run calls `run`
    again from the start and expects to ask for the same portions in the same order."""

    def fields(self) -> dict:
        """The task fields of this kind: `{"properties": {...}, "required": [...]}`."""
        return no_fields()

    def check(self, task: dict) -> list[str]:
        """What is wrong with a task that passed the schema and a schema cannot say; one line per problem."""
        return []

    @abc.abstractmethod
    def ranges(self, task: dict) -> list[Range]:
        """Every seed range the task can play."""

    def cases(self, task: dict) -> list[Case]:
        """Every case of the task, deterministic like `run`; a kind that returns any plays them with `context.play_case` and
        has no seed ranges."""
        return []

    @abc.abstractmethod
    def work(self, task: dict, ranges: list[Range]) -> int:
        """Participant x seed pairs of the whole run, for progress and the estimate; an upper estimate is fine. A kind with
        cases counts participant x case pairs over all of them and gets no ranges."""

    @abc.abstractmethod
    def run(self, context) -> None:
        """Plays the task through the run's context."""


class Arena(abc.ABC):
    """The base of the class `Arena` a game's adapter defines.

    `portion_cells` is the number of participant x seed pairs of one portion, sized by the game for about 5 seconds;
    `unit` is the unit of the speed of a run on seeds. No path here is derived from the adapter's `__file__`: a run works on a copy
    of the adapter and of the game's files. `sweeps` turns on the engine's kind `sweep`, for an adapter whose `command` and
    `read` handle a case call.
    """

    portion_cells: int
    unit: str = "plays/s"
    sweeps: bool = False

    @abc.abstractmethod
    def program(self) -> Path:
        """The program that plays a portion, relative to the root."""

    def files(self, task: dict) -> list[Path]:
        """What the program reads for this task, relative to the root; a folder means all of it."""
        return []

    @abc.abstractmethod
    def command(self, call: Call) -> list[str]:
        """The arguments after the program for one portion; the program is started in `call.root`."""

    @abc.abstractmethod
    def read(self, call: Call, output: str) -> Cells:
        """The metrics in the standard output of one portion."""

    def kinds(self) -> dict[str, Kind]:
        """The game's own kinds of run, by the name a task's `kind` says; the engine's kinds cannot be redefined."""
        return {}

    def task_fields(self) -> dict:
        """The game's fields of every task: `{"properties": {...}, "required": [...]}`."""
        return no_fields()

    def range_fields(self) -> dict:
        """The game's fields of a seed range, in the same form; it may redefine `others` to require or narrow it."""
        return no_fields()
