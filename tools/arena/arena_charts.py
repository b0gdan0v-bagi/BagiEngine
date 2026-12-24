"""The charts of a sweep's report, text inside its markdown: bars over one param, shaded tables over two
(`tools/arena/CLAUDE.md`, "Task files"). Pure functions of the task and the cells."""

from __future__ import annotations

import json
import math

import arena_compare
from arena_api import Case, Cells, Table

MAX_CHARTS = 8
# Past these a chart is no picture any more.
MAX_BAR_VALUES = 24
MAX_COLUMNS = 12
MAX_ROWS = 24
BAR_WIDTH = 30
BAR = "█"
SHADES = "░▒▓█"
_NAME = {"type": "string", "minLength": 1}
# The task field `charts`.
FIELD = {"type": "array", "description": "the charts of the report: a metric over a param 'x', or over 'x' and 'y'",
         "items": {"type": "object",
                   "properties": {"metric": _NAME, "x": _NAME, "y": _NAME,
                                  "where": {"type": "object", "description": "a param to a value: only those cases"},
                                  "log": {"type": "boolean", "description": "a log scale over the values above 0"}},
                   "required": ["metric", "x"], "additionalProperties": False}}


def problems(task: dict, params: set[str]) -> list[str]:
    """What is wrong with the `charts` of a task that passed the schema; `params` are those of its cases."""
    found = []
    for index, chart in enumerate(task.get("charts", [])):
        where = chart.get("where", {})
        named = [(key, chart[key]) for key in ("x", "y") if key in chart] + [("where", name) for name in where]
        found += [f"charts[{index}].{key}: '{name}' is no param of the cases" for key, name in named if name not in params]
        if chart.get("y") == chart["x"]:
            found.append(f"charts[{index}]: 'x' and 'y' are the same param")
        found += [f"charts[{index}].where.{name}: must be a string, a number or a boolean"
                  for name, value in where.items() if not isinstance(value, (str, int, float))]
    return found


def _shown(value) -> str:
    """A param's value or a name on one line."""
    return " ".join((value if isinstance(value, str) else json.dumps(value)).split())


def _number(value) -> str:
    return f"{value:.8g}" if isinstance(value, float) else str(value)


def _place(value) -> tuple[bool, object]:
    """What tells two values of a param apart: unlike for Python, true is not 1."""
    return isinstance(value, bool), value


def _value(cells: Cells, player: int, metric: str) -> float | None:
    held = cells[player].own.get(metric)
    return None if held is None else held.mean


class _Scale:
    """The values a chart's bars or shades stand for: linear from 0, or the lowest value below it, to the highest; on a log
    scale from the lowest to the highest value above 0, and nothing for the others."""

    def __init__(self, values: list[float], log: bool):
        self.log = log
        held = [value for value in values if value > 0] if log else values
        self.ends = None if not held else (min(held) if log else min(0, min(held)), max(held))

    def share(self, value: float) -> float | None:
        """Where `value` lies between the ends, 0 .. 1; None for a value the scale does not hold."""
        if self.ends is None or (self.log and value <= 0):
            return None
        low, high = map(math.log10, self.ends) if self.log else self.ends
        if low == high:
            return 1.0 if self.log else 0.0
        at = math.log10(value) if self.log else value
        # Halved, so that the difference of two huge values stays finite.
        return (at / 2 - low / 2) / (high / 2 - low / 2)

    def bar(self, value: float) -> str:
        share = self.share(value)
        if share is None:
            return ""
        # On a log scale the lowest value has a bar too: none says the scale cannot hold the value.
        return BAR * (1 + round(share * (BAR_WIDTH - 1)) if self.log else round(share * BAR_WIDTH))

    def shade(self, value: float) -> str:
        share = self.share(value)
        return "" if share is None else SHADES[min(len(SHADES) - 1, int(share * len(SHADES)))]

    def said(self, marks: str) -> str:
        if self.ends is None:
            return "No value above 0." if self.log else "No value."
        low, high = map(_number, self.ends)
        return f"{marks}{' on a log scale' if self.log else ''} from {low} to {high}."


def _axis(group: list[tuple[Case, Cells]], name: str, limit: int) -> tuple[list, str]:
    """The values of the param `name` a chart draws, numbers ascending and then the others in the task's order, at most
    `limit` of them, and what says so when some are not drawn."""
    values = list({_place(case.params[name]): case.params[name] for case, _ in group}.values())
    values.sort(key=lambda value: (0, value) if type(value) in (int, float) else (1, 0))
    count = len(values)
    if count <= limit:
        return values, ""
    # Evenly, with both ends.
    return [values[round(index * (count - 1) / (limit - 1))] for index in range(limit)], \
        f" {limit} of {count} values of `{_shown(name)}` are shown."


def _bars(caption: str, players: list[str], placed: dict, chart: dict) -> list[str]:
    values, thinned = _axis(list(placed.values()), chart["x"], MAX_BAR_VALUES)
    rows = []
    for value in values:
        cells = placed[(_place(value),)][1]
        rows += [(_shown(value), _shown(player), _value(cells, index, chart["metric"])) for index, player in enumerate(players)]
    scale = _Scale([number for _, _, number in rows if number is not None], chart.get("log", False))
    widths = [max(len(row[column]) for row in rows) for column in (0, 1)]
    drawn = [f"{value:<{widths[0]}}  {player:<{widths[1]}}  {'' if number is None else scale.bar(number):<{BAR_WIDTH}}  "
             f"{'-' if number is None else _number(number)}" for value, player, number in rows]
    return [f"{caption} {scale.said('Bars')}{thinned}", "", "```", *drawn, "```", ""]


def _heat_maps(captions: list[str], placed: dict, chart: dict) -> list[list[str]]:
    """A table per participant of `captions`, all on one scale."""
    group = list(placed.values())
    columns, thinned_columns = _axis(group, chart["x"], MAX_COLUMNS)
    rows, thinned_rows = _axis(group, chart["y"], MAX_ROWS)

    def held(column, row, player: int) -> float | None:
        found = placed.get((_place(column), _place(row)))
        return None if found is None else _value(found[1], player, chart["metric"])

    numbers = [held(column, row, player) for player in range(len(captions)) for column in columns for row in rows]
    scale = _Scale([number for number in numbers if number is not None], chart.get("log", False))

    def drawn(number: float | None) -> str:
        return "" if number is None else f"{scale.shade(number)} {_number(number)}".lstrip()

    header = [f"{_shown(chart['y'])} \\ {_shown(chart['x'])}", *map(_shown, columns)]
    maps = []
    for player, caption in enumerate(captions):
        table = Table("", header, [[_shown(row), *(drawn(held(column, row, player)) for column in columns)] for row in rows])
        maps.append([f"{caption} {scale.said('Shades')}{thinned_columns}{thinned_rows}", "", *arena_compare.markdown(table), ""])
    return maps


def _drawn(chart: dict, players: list[str], done: list[tuple[Case, Cells]]) -> list[list[str]]:
    """The charts one object of `charts` makes: one per combination of the params it does not name that differ, and of two
    params one per participant too."""
    metric, x, y = chart["metric"], chart["x"], chart.get("y")
    axes = [x] if y is None else [x, y]
    where = chart.get("where", {})
    charted = [(case, cells) for case, cells in done
               if all(name in case.params for name in axes)
               and all(name in case.params and _place(case.params[name]) == _place(value) for name, value in where.items())]
    others = [name for name in dict.fromkeys(name for case, _ in charted for name in case.params)
              if name not in axes and len({_place(case.params.get(name)) for case, _ in charted}) > 1]
    groups: dict[tuple, list] = {}
    for case, cells in charted:
        groups.setdefault(tuple(_place(case.params.get(name)) for name in others), []).append((case, cells))
    charts = []
    for group in groups.values():
        first = group[0][0].params
        fixed = [*where.items(), *((name, first.get(name)) for name in others)]
        titled = "".join(f", `no {_shown(name)}`" if value is None else f", `{_shown(name)}={_shown(value)}`" for name, value in fixed)
        placed: dict[tuple, tuple[Case, Cells]] = {}
        for case, cells in group:
            placed.setdefault(tuple(_place(case.params[name]) for name in axes), (case, cells))
        left_out = len(group) - len(placed)
        same = f" Cases left out, each in the place of an earlier one: {left_out}." if left_out else ""
        if y is None:
            charts.append(_bars(f"`{_shown(metric)}` over `{_shown(x)}`{titled}.{same}", players, placed, chart))
        else:
            captions = [f"`{_shown(metric)}` of `{_shown(player)}` over `{_shown(x)}` (columns) and `{_shown(y)}` (rows){titled}.{same}"
                        for player in players]
            charts += _heat_maps(captions, placed, chart)
    return charts


def _default_charts(task: dict, metrics: list[str]) -> list[dict] | None:
    """The charts of a task that declares none; None for a grid with too many axes to pick from."""
    grid = task.get("grid", {})
    axes = [name for name, axis in grid.items() if (len(axis) if isinstance(axis, list) else axis["count"]) > 1]
    if len(axes) > 2:
        return None
    if not axes:
        return []
    over = {"x": axes[-1]} if len(axes) == 1 else {"x": axes[-1], "y": axes[0]}
    return [{"metric": metric, **over} for metric in metrics]


def lines(task: dict, done: list[tuple[Case, Cells]]) -> list[str]:
    """The markdown of the charts over the cases `done`, in the task's order; no line when there is nothing to say."""
    metrics = list(dict.fromkeys(name for _, cells in done for entry in cells for name in entry.own))
    wanted = task["charts"] if "charts" in task else _default_charts(task, metrics)
    if wanted is None:
        return ["No chart: the grid has more than two axes of 2 or more values. Declare `charts` in the task.", ""]
    said, charts = [], []
    for chart in wanted:
        metric = _shown(chart["metric"])
        if chart["metric"] not in metrics:
            there = ", ".join(f"`{_shown(name)}`" for name in metrics) or "none"
            said += [f"No chart of `{metric}`: no case has it (the metrics: {there}).", ""]
            continue
        drawn = _drawn(chart, task["players"], done)
        if not drawn:
            said += [f"No chart of `{metric}` over `{_shown(chart['x'])}`: no case to draw.", ""]
        charts += drawn
    if len(charts) > MAX_CHARTS:
        said += [f"Charts not drawn: {len(charts) - MAX_CHARTS}, the report holds at most {MAX_CHARTS}.", ""]
    return said + [line for chart in charts[:MAX_CHARTS] for line in chart]
