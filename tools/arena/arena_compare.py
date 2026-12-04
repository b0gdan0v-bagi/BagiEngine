"""The engine's kind `compare`: participants on the same seeds, their differences to the first and a verdict by the task's rule
(`tools/arena/CLAUDE.md`, "`compare`" and "The verdict")."""

from __future__ import annotations

import json
import math

import arena_api
from arena_api import ArenaError, Cell, Cells, Entry, Kind, Range, Table, Verdict

CONDITIONS = ("above", "notBelow")
_NAME = {"type": "string", "minLength": 1}
_NAMES = {"type": "array", "items": _NAME, "uniqueItems": True}
RULE_WORDS = {"above": "above 0, the whole interval", "notBelow": "not below 0: the interval does not lie wholly below it"}


def split(first: int, seeds: int, size: int) -> list[tuple[int, int]]:
    """The portions of a range as first seed and count, `size` seeds each and the rest in the last; a rest of one seed, which
    has no interval, joins the portion before it."""
    parts = [(first + done, min(size, seeds - done)) for done in range(0, seeds, size)]
    if len(parts) > 1 and parts[-1][1] == 1:
        parts[-2:] = [(parts[-2][0], parts[-2][1] + 1)]
    return parts


# The verdict


def _difference(cells_by_range: dict, name: str, player: str, metric: str) -> Cell:
    """The paired cell a condition is about; whatever is missing is an error, so nothing passes for want of data."""
    if name not in cells_by_range:
        raise ArenaError(f"verdict: the cells lack the range '{name}'")
    if player not in cells_by_range[name]:
        raise ArenaError(f"verdict: the cells of the range '{name}' lack the participant '{player}'")
    paired = cells_by_range[name][player].paired
    if paired is None:
        raise ArenaError(f"verdict: '{player}' is the first participant of the range '{name}', with no difference to look at")
    cell = paired.get(metric)
    if cell is None or not cell.seeds or not math.isfinite(cell.mean) or not math.isfinite(cell.half):
        raise ArenaError(f"verdict: the range '{name}' lacks the difference of '{metric}' of '{player}'")
    return cell


def judge(cells_by_range: dict[str, dict[str, Entry]], rule: dict, player: str | None = None) -> Verdict:
    player = player or rule.get("player")
    metric = rule.get("metric")
    if not player or not metric:
        raise ArenaError("verdict: needs a metric and a player")
    passed, lines = True, []
    for condition in CONDITIONS:
        for name in rule.get(condition, []):
            cell = _difference(cells_by_range, name, player, metric)
            if condition == "above":
                end = cell.mean - cell.half
                holds, need = end > 0, "above 0 needs the lower end above 0"
            else:
                end = cell.mean + cell.half
                holds, need = not end < 0, "not below 0 needs the upper end at 0 or more"
            passed = passed and holds
            lines.append(f"{name}: {metric} of {player}, difference to the first {_difference_text(cell)} over {cell.seeds} seeds; "
                         f"{need}, it is {end:+.6g}: {'holds' if holds else 'fails'}")
    if not lines:
        raise ArenaError("verdict: names no range in 'above' or 'notBelow', so it would always pass")
    return Verdict(passed, lines)


# Tables and the report


def _value_text(cell: Cell) -> str:
    return f"{cell.mean:.6g} ± {cell.half:.3g}"


def _difference_text(cell: Cell) -> str:
    return f"{cell.mean:+.6g} ± {cell.half:.3g}"


def _table(title: str, players: tuple[str, ...], cells: Cells) -> Table:
    metrics = list(dict.fromkeys(name for entry in cells for held in (entry.own, entry.paired or {}) for name in held))
    columns = ["player"]
    for metric in metrics:
        columns += [metric, f"{metric} vs {players[0]}", f"{metric} excludes 0"]
    rows = []
    for player, entry in zip(players, cells):
        row = [player]
        for metric in metrics:
            own, paired = entry.own.get(metric), (entry.paired or {}).get(metric)
            row.append("" if own is None else _value_text(own))
            if paired is None:
                row += ["", ""]
            else:
                row += [_difference_text(paired), "yes" if paired.mean - paired.half > 0 or paired.mean + paired.half < 0 else "no"]
        rows.append(row)
    return Table(title, columns, rows)


def _markdown(table: Table) -> list[str]:
    def line(cells: list) -> str:
        return "| " + " | ".join(" ".join(str(cell).replace("|", "\\|").splitlines()) for cell in cells) + " |"

    return [line(table.columns), line(["---"] * len(table.columns)), *map(line, table.rows)]


def _rule_lines(rule: dict, first: str) -> list[str]:
    lines = ["## Rule", "", f"`{rule['player']}` passes when each condition holds for its paired difference of `{rule['metric']}` to "
             f"`{first}` and the 95 % interval of it:", ""]
    lines += [f"- `{name}`: {RULE_WORDS[condition]}" for condition in CONDITIONS for name in rule.get(condition, [])]
    return lines + [""]


def _report(task: dict, scale: float, ranges: list[Range], done: dict[str, int], tables: dict[str, Table], verdict: Verdict | None) -> str:
    lines = [f"# {' '.join(task['title'].split())}", ""]
    if task.get("description"):
        lines += [task["description"], ""]
    if scale < 1:
        lines += [f"**A rehearsal at the scale {scale:g}:** fewer seeds than the task declares, and others; its results decide nothing.", ""]
    if "verdict" in task:
        lines += _rule_lines(task["verdict"], task["players"][0])
    for held in ranges:
        about = [f"Seeds {held.first} .. {held.first + held.seeds - 1}"]
        if held.others is not None:
            about.append(f"others: {json.dumps(held.others, ensure_ascii=False)}")
        if held.judged:
            about.append("judged")
        lines += [f"## {held.name}: {done[held.name]} of {held.seeds} seeds", "", f"{', '.join(about)}.", ""]
        if held.name in tables:
            lines += [*_markdown(tables[held.name]), ""]
    if verdict is not None:
        lines += ["## Verdict", "", f"**{'passed' if verdict.passed else 'not passed'}**", "", *(f"- {line}" for line in verdict.lines), ""]
    return "\n".join(lines)


class Compare(Kind):
    def __init__(self, range_object: dict):
        self._range_object = range_object  # the schema of a range, with the game's range fields

    def fields(self) -> dict:
        verdict = {"type": "object", "additionalProperties": False, "required": ["player", "metric"],
                   "properties": {"player": _NAME, "metric": _NAME,
                                  "above": {**_NAMES, "description": "ranges where the player's difference to the first must be above 0"},
                                  "notBelow": {**_NAMES, "description": "ranges where that difference must not be below 0"}}}
        return {"properties": {"players": {"type": "array", "items": _NAME, "minItems": 2, "uniqueItems": True,
                                           "description": "the first is what the others are compared with"},
                               "ranges": {"type": "array", "items": self._range_object, "minItems": 1},
                               "verdict": verdict},
                "required": ["players", "ranges"]}

    def check(self, task: dict) -> list[str]:
        if "verdict" not in task:
            return []
        verdict, players = task["verdict"], task["players"]
        problems = []
        if verdict["player"] not in players:
            problems.append(f"verdict.player: '{verdict['player']}' is not one of the players")
        elif verdict["player"] == players[0]:
            problems.append(f"verdict.player: '{verdict['player']}' is the first player, which the others are compared with")
        if not any(verdict.get(condition) for condition in CONDITIONS):
            problems.append("verdict: names no range in 'above' or 'notBelow', so it would always pass")
        judged = {}
        for declared in task["ranges"]:
            judged.setdefault(declared["name"], declared.get("judged", False))
        for condition in CONDITIONS:
            for name in verdict.get(condition, []):
                if name not in judged:
                    problems.append(f"verdict.{condition}: there is no range '{name}'")
                elif not judged[name]:
                    problems.append(f"verdict.{condition}: the range '{name}' is not judged")
        return problems

    def ranges(self, task: dict) -> list[Range]:
        return [Range.of(declared) for declared in task["ranges"]]

    def work(self, task: dict, ranges: list[Range]) -> int:
        return len(task["players"]) * sum(held.seeds for held in ranges)

    def run(self, context) -> None:
        task = context.task
        players, rule = tuple(task["players"]), task.get("verdict")
        ranges = [context.range(held.name) for held in self.ranges(task)]
        size = max(2, context.portion_cells // len(players))
        done = {held.name: 0 for held in ranges}
        pooled: dict[str, Cells] = {}
        tables: dict[str, Table] = {}
        for number, held in enumerate(ranges, 1):
            context.stage(held.name, number, len(ranges))
            portions = []
            for first, seeds in split(held.first, held.seeds, size):
                cells = context.play(players, first, seeds, held.others, held.fields)
                if rule:
                    measured = cells[players.index(rule["player"])].paired
                    # At once, not after hours: a misspelt metric would leave the judged seeds played and no verdict.
                    if rule["metric"] not in measured:
                        raise ArenaError(f"verdict.metric: the program gives no '{rule['metric']}', only {', '.join(measured) or 'nothing'}")
                portions.append(cells)
                done[held.name] += seeds
                pooled[held.name] = arena_api.pool(portions)
                tables[held.name] = _table(held.name, players, pooled[held.name])
                context.tables(list(tables.values()))
                verdict = None
                if rule and all(done[other.name] == other.seeds for other in ranges):
                    verdict = arena_api.judge({name: dict(zip(players, cells)) for name, cells in pooled.items()}, rule)
                context.report(_report(task, context.scale, ranges, done, tables, verdict))
