"""The cases of a run as a table, `<run>/cases.csv`, and one of them played again (`tools/arena/CLAUDE.md`, "Export and
rerun"). The journal is read here and never through `arena_run.Journal`, which cuts a half-written line off: a worker may be
writing it."""

from __future__ import annotations

import csv
import io
import json
import os
import shlex
import subprocess
from pathlib import Path
from typing import Callable, Iterable

import arena_api
import arena_host
import arena_run
import arena_schema
import arena_tasks
from arena_api import ArenaError, Cell, Cells, Refused

TABLE_FILE = "cases.csv"
# A case has one answer whatever the threads, so its command asks for the least.
THREADS = 1
# The columns after the case, the participant, its params and its metrics.
LAST_COLUMNS = ("commit", "engine_commit", "dirty", "program_sha256", "command", "rerun")


def played_cases(lines: Iterable[bytes], journal: Path) -> list[tuple[dict, Cells]]:
    """The portion and the cells of every whole line of a journal that played a case; `journal` names it in an error."""
    held = []
    for number, line in enumerate(lines, 1):
        if not line.endswith(b"\n"):
            break
        try:
            record = arena_schema.parse(line.decode("utf-8"))
            _, cells = arena_run.decoded(record)
        except Exception as error:  # never skipped: a table with a case missing would read as a whole one
            raise ArenaError(f"{journal}:{number}: a broken line of the journal: {type(error).__name__}: {error}") from error
        if "case" in record["portion"]:
            held.append((record["portion"], cells))
    return held


def _journal_cases(folder: Path) -> list[tuple[dict, Cells]]:
    journal = folder / arena_run.JOURNAL_FILE
    try:
        with journal.open("rb") as source:
            return played_cases(source, journal)
    except FileNotFoundError:
        return []


def _text(value) -> str:
    """A value as the table writes it: empty when there is none, a float with all its digits."""
    if value is None:
        return ""
    if isinstance(value, bool):
        return "true" if value else "false"
    return value if isinstance(value, str) else repr(value)


def _versions(info: dict) -> dict[str, str]:
    commit = info["commit"] or {}
    return {"commit": _text(commit.get("root")), "engine_commit": _text(commit.get("engine")), "dirty": _text(commit.get("dirty")),
            "program_sha256": info["copies"][f"{arena_run.FILES_DIR}/{info['program']}"]}


def _quoted(arguments: list[str]) -> str:
    return subprocess.list2cmdline(arguments) if os.name == "nt" else shlex.join(arguments)


def _command_line(adapter: arena_api.Arena, info: dict, portion: dict) -> str:
    """The line that runs the program for the case of `portion` alone, from the run's `files` folder: no path of this PC."""
    program = Path(info["program"])
    if program.suffix.lower() == ".py":
        head = ["python" if os.name == "nt" else "python3", str(program)]
    else:
        head = [str(program) if os.name == "nt" else f"./{program.as_posix()}"]
    return _quoted([*head, *adapter.command(arena_run.portion_call(portion, Path("."), THREADS))])


def _command_lines(folder: Path, info: dict, portions: list[dict]) -> list[str]:
    """`_command_line` of each portion, empty where the run's copy of the adapter cannot be loaded or raises: the values are
    worth having without it."""

    def told(adapter: arena_api.Arena, portion: dict) -> str:
        try:
            return _command_line(adapter, info, portion)
        except Exception:  # a game's code
            return ""

    try:
        with arena_run.run_adapter(folder, info) as adapter:
            return [told(adapter, portion) for portion in portions]
    except Exception:  # a game's code
        return [""] * len(portions)


def _column_names(names: list[str], prefix: str, taken: set[str]) -> list[str]:
    """`names` as columns: one that is a column already is led by `prefix`."""
    columns = []
    for name in names:
        while name in taken:
            name = f"{prefix}:{name}"
        taken.add(name)
        columns.append(name)
    return columns


def write_table(folder: Path, info: dict, held: list[tuple[dict, Cells]], target: Path) -> None:
    """The table of the played cases `held` of the run in `folder`, a row per line and participant, written to `target`."""
    params = list(dict.fromkeys(name for portion, _ in held for name in portion["case"]["params"]))
    metrics = list(dict.fromkeys(name for _, cells in held for entry in cells for name in entry.own))
    taken = {"case", "player", *LAST_COLUMNS}
    header = ["case", "player", *_column_names(params, "param", taken), *_column_names(metrics, "metric", taken), *LAST_COLUMNS]
    versions = _versions(info).values()
    text = io.StringIO()
    writer = csv.writer(text, lineterminator="\n")
    writer.writerow(header)
    commands = _command_lines(folder, info, [portion for portion, _ in held])
    for (portion, cells), command in zip(held, commands):
        case = portion["case"]
        given = [_text(case["params"].get(name)) for name in params]
        again = _quoted(["arena.py", "rerun", folder.name, case["name"]])
        for player, entry in zip(portion["participants"], cells):
            values = [_text(entry.own[name].mean) if name in entry.own else "" for name in metrics]
            writer.writerow([case["name"], player, *given, *values, *versions, command, again])
    arena_host.write_atomic(target, text.getvalue())


def export(folder: Path) -> Path:
    """Writes the table of the run in `folder` and returns its path; refused for a run that has played no case."""
    info = arena_run.read_info(folder)
    held = _journal_cases(folder)
    if not held:
        raise Refused(f"export: the run '{folder.name}' has no played case")
    target = folder / TABLE_FILE
    write_table(folder, info, held, target)
    return target


def _portions_again(adapter: arena_api.Arena, folder: Path, info: dict, name: str) -> list[tuple[dict, Cells | None]]:
    """The portions that play the case `name` again, each with the cells the run got, None for a case it has not played."""
    task = info["task"]
    cases = list(arena_tasks.kinds_of(adapter)[task["kind"]].cases(task))
    if not cases:
        raise Refused(f"rerun: the run '{folder.name}' has no cases")
    case = next((one for one in cases if one.name == name), None)
    if case is None:
        raise Refused(f"rerun: the run '{folder.name}' has no case '{name}'")
    held = {arena_run.portion_key(portion): (portion, cells) for portion, cells in _journal_cases(folder) if portion["case"]["name"] == name}
    if held:
        return list(held.values())
    if "players" not in task:
        raise Refused(f"rerun: the run '{folder.name}' has not played the case '{name}' and its task names no 'players'")
    # The game's fields of the task, as `arena_run.Context` gives them to a portion.
    fields = {key: task[key] for key in adapter.task_fields().get("properties", {}) if key in task}
    portion = {"participants": task["players"], "case": {"name": case.name, "params": case.params}, "fields": fields}
    return [(json.loads(json.dumps(portion)), None)]


def _mean(metrics: dict[str, Cell], name: str) -> float | None:
    return metrics[name].mean if name in metrics else None


def _compared(own: dict[str, Cell], was: dict[str, Cell] | None) -> str:
    if was is None:
        return "the run has no values of this case"
    differ = [f"{name} was {_text(_mean(was, name)) or 'none'}, is {_text(_mean(own, name)) or 'none'}"
              for name in dict.fromkeys([*was, *own]) if _mean(was, name) != _mean(own, name)]
    return f"differs from the run's: {'; '.join(differ)}" if differ else "equal to the run's"


def _play_again(adapter: arena_api.Arena, folder: Path, info: dict, name: str, say: Callable[[str], None]) -> None:
    portions = _portions_again(adapter, folder, info, name)
    root = folder / arena_run.FILES_DIR
    say(f"case: {name}")
    say(f"params: {', '.join(f'{key}={_text(value)}' for key, value in portions[0][0]['case']['params'].items())}")
    say(f"versions: {', '.join(f'{key}={value}' for key, value in _versions(info).items())}")
    say(f"folder: {root}")
    for portion, run_cells in portions:
        say(f"command: {_command_line(adapter, info, portion)}")
        call = arena_run.portion_call(portion, root, THREADS)
        cells, _ = arena_run.play_call(adapter, info["program"], call, lambda: False)
        for index, (player, entry) in enumerate(zip(call.participants, cells)):
            values = ", ".join(f"{metric}={_text(cell.mean)}" for metric, cell in entry.own.items())
            say(f"{player}: {values or 'no values'}: {_compared(entry.own, None if run_cells is None else run_cells[index].own)}")


def rerun(folder: Path, name: str, say: Callable[[str], None]) -> None:
    """Plays the case `name` of the run in `folder` again, alone, from the run's copies, and says how its values compare with
    the run's. Nothing of the run is written. `say` must not print to whatever `sys.stdout` is when it is called."""
    info = arena_run.read_info(folder)
    arena_run.check_copies(folder, info)
    try:
        with arena_run.run_adapter(folder, info) as adapter:
            _play_again(adapter, folder, info, name, say)
    except (ArenaError, OSError):
        raise
    except Exception as error:  # whatever a game's code raises is reported with its run
        raise ArenaError(f"{folder}: the case '{name}' cannot be run again: {type(error).__name__}: {error}") from error
