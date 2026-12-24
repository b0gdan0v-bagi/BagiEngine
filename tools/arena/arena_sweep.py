"""The engine's kind `sweep`: participants on deterministic cases, named or a grid of parameters, with a row per case and
participant and nothing pooled (`tools/arena/CLAUDE.md`, "Task files")."""

from __future__ import annotations

import dataclasses
import itertools
import json
import math

import arena_charts
import arena_compare
from arena_api import Case, Cells, Kind, Range, Table

# A mistyped `count` must not hang every command that reads the tasks.
MAX_CASES = 4096
# The table and the report cost as much as the cases done, and the journal answers a case without a look at pause or stop:
# rebuilt after every case, the replay of a long journal would outlast a stop. Below twice this many cases they are.
REPORT_STEPS = 100
# A param of one of these names would read as a column of the table, or as the name of a named case.
RESERVED_PARAMS = ("name", "case", "player")
RANGE_KEYS = {"from", "to", "count"}
_NAME = {"type": "string", "minLength": 1}


# The task's cases


def _is_number(value) -> bool:
    return type(value) in (int, float) and math.isfinite(value)


def _axis_size(axis) -> int | None:
    """The number of values of a grid axis, told without making them; None for what is no axis."""
    if isinstance(axis, list):
        return len(axis) if axis and all(isinstance(value, (str, int, float)) for value in axis) else None
    if isinstance(axis, dict) and set(axis) == RANGE_KEYS and _is_number(axis["from"]) and _is_number(axis["to"]):
        return axis["count"] if type(axis["count"]) is int and axis["count"] >= 2 else None
    return None


def _values(axis) -> list:
    if isinstance(axis, list):
        return axis
    start, end, count = axis["from"], axis["to"], axis["count"]
    whole = type(start) is int and type(end) is int
    between = []
    for index in range(1, count - 1):
        # Rounded, so that 0.30000000000000004 names no case and reaches no program. The ends are not: they are as written.
        value = float(format(start + (end - start) * index / (count - 1), ".12g"))
        between.append(int(value) if whole and value.is_integer() else value)
    # An axis with a fraction at one end is one of floats throughout.
    return [start, *between, end] if whole else [float(start), *between, float(end)]


def _text(value) -> str:
    return value if isinstance(value, str) else json.dumps(value)


def _too_many(key: str, count: int) -> list[str]:
    return [f"{key}: {count} cases, at most {MAX_CASES}"] if count > MAX_CASES else []


def _grid_problems(grid: dict) -> list[str]:
    if not grid:
        return ["grid: needs at least one axis"]
    problems, sizes = [], []
    for name, axis in grid.items():
        if name in RESERVED_PARAMS:
            problems.append(f"grid: '{name}' cannot be the name of a param")
        size = _axis_size(axis)
        if size is None:
            problems.append(f"grid.{name}: must be a list of strings, numbers or booleans that is not empty, or "
                            "{'from', 'to', 'count'} with two numbers and a whole count of at least 2")
        else:
            sizes.append(size)
    return problems + _too_many("grid", math.prod(sizes))


def _named_problems(cases: list[dict]) -> list[str]:
    problems = _too_many("cases", len(cases))
    for index, case in enumerate(cases):
        if not isinstance(case.get("name"), str):
            problems.append(f"cases[{index}]: needs a 'name', a string")
        problems += [f"cases[{index}]: '{key}' cannot be the name of a param" for key in RESERVED_PARAMS if key != "name" and key in case]
    return problems


def _reference_problems(task: dict) -> list[str]:
    if "reference" not in task:
        return []
    problems = []
    if task["reference"] not in task["players"]:
        problems.append(f"reference: '{task['reference']}' is not one of the players")
    if len(task["players"]) < 2:
        problems.append("reference: there is no other player to compare with it")
    return problems


# The table and the report


def _table(players: tuple[str, ...], reference: str | None, done: list[tuple[Case, Cells]]) -> Table:
    params = list(dict.fromkeys(name for case, _ in done for name in case.params))
    metrics = list(dict.fromkeys(name for _, cells in done for entry in cells for name in entry.own))
    columns = ["case", *params, "player"]
    for metric in metrics:
        columns += [metric] if reference is None else [metric, f"{metric} vs {reference}"]
    rows = []
    for case, cells in done:
        # A table holds no booleans.
        given = [_text(value) if isinstance(value, bool) else value for value in (case.params.get(name, "") for name in params)]
        base = {} if reference is None else cells[players.index(reference)].own
        for player, entry in zip(players, cells):
            row = [case.name, *given, player]
            for metric in metrics:
                own, other = entry.own.get(metric), base.get(metric)
                row.append("" if own is None else own.mean)
                if reference is not None:
                    row.append("" if player == reference or own is None or other is None else own.mean - other.mean)
            rows.append(row)
    return Table("cases", columns, rows)


def _report(task: dict, scale: float, done: list[tuple[Case, Cells]], count: int, table: Table) -> str:
    lines = [f"# {' '.join(task['title'].split())}", ""]
    if task.get("description"):
        lines += [task["description"], ""]
    if scale < 1:
        lines += [f"**A rehearsal at the scale {scale:g}:** fewer cases than the task declares; its results decide nothing.", ""]
    if "reference" in task:
        lines += [f"A `vs` column is the value minus that of `{task['reference']}` on the same case.", ""]
    shown = dataclasses.replace(table, rows=[[f"{value:.8g}" if isinstance(value, float) else value for value in row] for row in table.rows])
    lines += ["`arena.py export <run>` writes the cases as CSV; `arena.py rerun <run> <case>` plays one of them again.", ""]
    # Before the table: what reads a report may cut its end off.
    charts = arena_charts.lines(task, done)
    if charts:
        lines += ["## Charts", "", *charts]
    lines += [f"## Cases: {len(done)} of {count}", "", *arena_compare.markdown(shown), ""]
    return "\n".join(lines)


class Sweep(Kind):
    def fields(self) -> dict:
        return {"properties": {"players": {"type": "array", "items": _NAME, "minItems": 1, "uniqueItems": True},
                               "reference": {"type": "string", "description": "the player the others are compared with, case by case"},
                               "cases": {"type": "array", "items": {"type": "object"}, "minItems": 1,
                                         "description": "each a 'name' and its params"},
                               "grid": {"type": "object", "description": "a param to its values: a list, or {'from', 'to', 'count'}"},
                               "charts": arena_charts.FIELD},
                "required": ["players"]}

    def check(self, task: dict) -> list[str]:
        problems = _reference_problems(task)
        if ("cases" in task) == ("grid" in task):
            return problems + ["give 'cases' or 'grid', one of the two"]
        problems += _grid_problems(task["grid"]) if "grid" in task else _named_problems(task["cases"])
        params = set(task["grid"]) if "grid" in task else {key for case in task["cases"] for key in case} - {"name"}
        return problems + arena_charts.problems(task, params)

    def ranges(self, task: dict) -> list[Range]:
        return []

    def cases(self, task: dict) -> list[Case]:
        """Of a task `check` has passed. A grid's last axis is the fastest."""
        if "grid" not in task:
            return [Case(one["name"], {key: value for key, value in one.items() if key != "name"}) for one in task["cases"]]
        names = list(task["grid"])
        return [Case(",".join(f"{name}={_text(value)}" for name, value in zip(names, values)), dict(zip(names, values)))
                for values in itertools.product(*map(_values, task["grid"].values()))]

    def work(self, task: dict, ranges: list[Range]) -> int:
        return len(task["players"]) * len(self.cases(task))

    def run(self, context) -> None:
        task = context.task
        players, cases = tuple(task["players"]), context.cases()
        done, every = [], max(1, len(cases) // REPORT_STEPS)
        for number, case in enumerate(cases, 1):
            context.stage(case.name, number, len(cases))
            done.append((case, context.play_case(players, case)))
            if number % every == 0 or number == len(cases):
                table = _table(players, task.get("reference"), done)
                context.tables([table])
                context.report(_report(task, context.scale, done, len(cases), table))
