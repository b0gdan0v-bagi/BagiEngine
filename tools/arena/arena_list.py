"""What `list` shows of a game's tasks and runs, by contract 1 (`tools/arena/CLAUDE.md`, "Contract 1").

It is read from files already written, nothing is written and no program is started. The files may hold anything of any
size: every value is made the type the contract says, and the whole answer is cut to `LIMIT_BYTES`."""

from __future__ import annotations

import contextlib
import json
import math
import re
import sys
from pathlib import Path
from typing import Iterator

import arena_host
import arena_project
import arena_run
import arena_schema
import arena_tasks
import arena_worker

CONTRACT = 1
# Of the UTF-8 bytes of the answer with its line end
LIMIT_BYTES = 65536
# What every answer is cut to, in characters
TITLE_CHARACTERS = 120
TASK_CHARACTERS = 255  # a task's name, which is that of its file and goes back into `start`: the longest a file may have
DESCRIPTION_CHARACTERS = 400
MESSAGE_CHARACTERS = 500  # an error, a problem
NAME_CHARACTERS = 80  # a column, a stage, a unit
CELL_CHARACTERS = 80
LOG_LINE_CHARACTERS = 200
SHA_CHARACTERS = 64
LOG_LINES = 10
TABLES = 4
TABLE_ROWS = 20
TABLE_COLUMNS = 24
FINISHED_RUNS = 40
# The most the tables and the report of one run take of the answer, as encoded: one run always fits with room to spare
TABLES_BYTES = 12_000
REPORT_BYTES = 16_000
FENCE_RE = re.compile(r" {0,3}(?P<marker>`{3,}|~{3,})")
LOG_TAIL_BYTES = 32768
# A whole number past this is shown as a text, which can be cut
NUMBER_LIMIT = 2**63
# What a run loses when the answer is too big, in this order
RUN_DETAILS = {"report": None, "tables": [], "log": []}
RUN_ID_RE = re.compile(r"(?P<task>.+)-(?P<stamp>\d{8}-\d{6})(?:-(?P<number>\d+))?")


def encoded(value) -> str:
    return json.dumps(value, ensure_ascii=False, allow_nan=False, separators=(",", ":"))


def _size(value) -> int:
    return len(encoded(value).encode("utf-8"))


# Values of the contract's types, whatever a file holds


def _text(value, limit: int) -> str:
    # An escape in a JSON file can leave half of a pair, which has no UTF-8.
    value = str(value)[:limit + 1].encode("utf-8", errors="replace").decode("utf-8")
    return value if len(value) <= limit else value[:limit - 3] + "..."


def _text_or_none(value, limit: int) -> str | None:
    return _text(value, limit) if isinstance(value, str) else None


def _number(value) -> int | float | None:
    if type(value) is int:
        return value if -NUMBER_LIMIT < value < NUMBER_LIMIT else None
    return value if type(value) is float and math.isfinite(value) else None


def _at_least(value, lowest) -> int | float | None:
    number = _number(value)
    return None if number is None or number < lowest else number


def _stage(value) -> dict | None:
    if not isinstance(value, dict) or not isinstance(value.get("name"), str):
        return None
    index, count = (_at_least(value.get(key), 0) for key in ("index", "count"))
    if type(index) is not int or type(count) is not int:
        return None
    return {"name": _text(value["name"], NAME_CHARACTERS), "index": index, "count": count}


def _speed(value) -> dict | None:
    if not isinstance(value, dict) or not isinstance(value.get("unit"), str) or _at_least(value.get("value"), 0) is None:
        return None
    return {"value": value["value"], "unit": _text(value["unit"], NAME_CHARACTERS)}


def _cell(value) -> str | int | float:
    number = _number(value)
    return _text(value, CELL_CHARACTERS) if number is None else number


def _is_table(value) -> bool:
    return (isinstance(value, dict) and isinstance(value.get("title"), str) and isinstance(value.get("columns"), list)
            and isinstance(value.get("rows"), list) and all(isinstance(row, list) for row in value["rows"]))


def _table(table: dict, rows: int) -> dict:
    columns = [_text(name, NAME_CHARACTERS) for name in table["columns"][:TABLE_COLUMNS]]
    shown = [[_cell(value) for value in row[:len(columns)]] + [""] * (len(columns) - len(row)) for row in table["rows"][:rows]]
    title = _text(table["title"], TITLE_CHARACTERS)
    if len(shown) < len(table["rows"]):
        title += f" ({len(shown)} of {len(table['rows'])} rows)"
    return {"title": title, "columns": columns, "rows": shown}


def _tables(value) -> list[dict]:
    """The latest tables of a run: the earlier ones go first, then rows of the one that is left."""
    held = [table for table in value if _is_table(table)][-TABLES:] if isinstance(value, list) else []
    rows = TABLE_ROWS
    while True:
        tables = [_table(table, rows) for table in held]
        if _size(tables) <= TABLES_BYTES:
            return tables
        if len(held) > 1:
            del held[0]
        elif rows:
            rows //= 2
        else:
            return []


def _log(folder: Path) -> list[str]:
    try:
        data, whole = arena_host.read_tail(folder / arena_run.LOG_FILE, LOG_TAIL_BYTES)
    except OSError:
        return []
    lines = data.decode("utf-8", errors="replace").splitlines()
    if not whole and len(lines) > 1:
        del lines[0]  # its start was not read
    return [_text(line, LOG_LINE_CHARACTERS) for line in lines[-LOG_LINES:]]


def _open_fence(text: str) -> str | None:
    """The marker of the fenced Markdown block `text` ends inside, None when it ends outside one."""
    open_marker = None
    for line in text.split("\n"):
        found = FENCE_RE.match(line)
        if found is None:
            continue
        marker, rest = found["marker"], line[found.end():]
        if open_marker is None:
            open_marker = marker
        elif marker.startswith(open_marker) and not rest.strip():
            open_marker = None
    return open_marker


def _report(folder: Path) -> str | None:
    try:
        data = arena_host.read_head(folder / arena_run.REPORT_FILE, REPORT_BYTES + 1)
    except OSError:
        return None
    text = data.decode("utf-8", errors="replace")
    if len(data) <= REPORT_BYTES and _size(text) <= REPORT_BYTES:
        return text
    note = f"\n\n*Cut here; the command `report {folder.name}` prints the whole report.*\n"
    kept = len(text)
    while True:
        kept = kept * 9 // 10
        head = text[:kept]
        cut = head[:head.rfind("\n")] if "\n" in head else head  # whole lines: half a row would break its table
        fence = _open_fence(cut)
        end = f"\n{fence}{note}" if fence else note  # else the note would be shown as part of the block
        if _size(cut + end) <= REPORT_BYTES:
            return cut + end


# Runs


def _blank_run(run: str) -> dict:
    named = RUN_ID_RE.fullmatch(run)
    return {"id": run, "task": named["task"] if named else run, "state": arena_worker.STOPPED, "startedAt": None, "updatedAt": None,
            "progress": 0.0, "etaSeconds": None, "stage": None, "threads": None, "cpuPercent": None, "speed": None, "error": None,
            "source": None, "commit": None, "tables": [], "log": [], "report": None}


def _source(value) -> dict | None:
    if not isinstance(value, dict) or value.get("kind") not in ("folder", "file", "entry"):
        return None
    return {"kind": value["kind"], "path": _text_or_none(value.get("path"), TASK_CHARACTERS),
            "entry": _text_or_none(value.get("entry"), TASK_CHARACTERS)}


def _commit(value) -> dict | None:
    if not isinstance(value, dict):
        return None
    dirty = value.get("dirty")
    return {"root": _text_or_none(value.get("root"), SHA_CHARACTERS), "engine": _text_or_none(value.get("engine"), SHA_CHARACTERS),
            "dirty": dirty if isinstance(dirty, bool) else None}


def _origin(folder: Path) -> dict:
    """What `run.json` says of where the run's task came from and at which commits; null for a run of before those keys and for
    a file that cannot be read (the state of the run says what is wrong with the run)."""
    try:
        info = arena_run.read_info(folder)
        return {"source": _source(info.get("source")), "commit": _commit(info.get("commit"))}
    except Exception:
        return {"source": None, "commit": None}


def _run(folder: Path) -> dict:
    """The run in `folder` without its log and report."""
    run = _blank_run(folder.name)
    try:
        status = arena_worker.read_status(folder)
        live = status["state"] in arena_worker.LIVE
        progress = _number(status["progress"])
        threads = _at_least(status["threads"], 1)
        run.update(state=status["state"],
                   task=_text_or_none(status["task"], TASK_CHARACTERS) or run["task"],
                   startedAt=_text_or_none(status["startedAt"], NAME_CHARACTERS),
                   updatedAt=_text_or_none(status["updatedAt"], NAME_CHARACTERS),
                   progress=0.0 if progress is None else min(1.0, max(0.0, progress)),
                   etaSeconds=_at_least(status["etaSeconds"], 0),
                   stage=_stage(status["stage"]),
                   threads=threads if type(threads) is int else None,
                   cpuPercent=_at_least(status["cpuPercent"], 0) if live else None,
                   speed=_speed(status["speed"]),
                   error=_text_or_none(status["error"], MESSAGE_CHARACTERS),
                   tables=_tables(status["tables"]))
    except Exception as error:  # one run's files never take the list with them
        run["error"] = _text(f"the run cannot be read: {type(error).__name__}: {error}", MESSAGE_CHARACTERS)
    run.update(_origin(folder))
    return run


def _age(folder: Path) -> tuple:
    """Orders runs by when they were made, which their id says."""
    named = RUN_ID_RE.fullmatch(folder.name)
    return (named["stamp"], int(named["number"] or 1), folder.name) if named else ("", 0, folder.name)


def _runs(project: arena_project.Project) -> list[dict]:
    """The newest first: every live run and the latest `FINISHED_RUNS` others."""
    runs, finished = [], 0
    for folder in sorted(arena_worker.run_folders(project.home), key=_age, reverse=True):
        run = _run(folder)
        if run["state"] not in arena_worker.LIVE:
            finished += 1
            if finished > FINISHED_RUNS:
                continue
        run.update(log=_log(folder), report=_report(folder))
        runs.append(run)
    return runs


# Tasks


def _speed_measured(project: arena_project.Project) -> float | None:
    """Participant x seed pairs a second, as the latest run of the game that played measured it."""
    try:
        held = arena_schema.parse(arena_host.read_text(project.home / arena_worker.SPEED_FILE))
        speed = _number(held["value"])
    except Exception:
        return None
    return speed if speed is not None and speed > 0 else None


def _estimate(task: arena_tasks.Task | None, speed: float | None) -> float | None:
    # The measured speed is in seed plays a second, which says nothing of what a case takes.
    if task is None or task.cases or speed is None:
        return None
    try:
        return _at_least(round(task.kind.work(task.data, list(task.ranges)) / speed, 1), 0)
    except Exception:  # a game's kind
        return None


def _words(path: Path) -> dict:
    """What a task file that makes no task still says of itself."""
    try:
        data = arena_schema.parse(arena_host.read_text(path))
    except Exception:
        return {}
    return data if isinstance(data, dict) else {}


def _tasks(project: arena_project.Project) -> list[dict]:
    names = arena_tasks.task_names(project)
    try:
        checked = arena_tasks.check_tasks(arena_tasks.open_catalog(project), names)
    except Exception as error:  # a broken adapter: no task can start, and the runs are still shown
        checked = {name: arena_tasks.Checked(None, [str(error)]) for name in names}
    speed = _speed_measured(project)
    tasks = []
    for name in names:
        found = checked[name]
        data = found.task.data if found.task else _words(project.tasks / f"{name}.json")
        title, description = data.get("title"), data.get("description")
        tasks.append({"name": name,
                      "title": _text(title if isinstance(title, str) else name, TITLE_CHARACTERS),
                      "description": _text(description if isinstance(description, str) else "", DESCRIPTION_CHARACTERS),
                      "estimateSeconds": _estimate(found.task, speed),
                      "problem": _text("; ".join(found.problems), MESSAGE_CHARACTERS) if found.problems else None})
    return tasks


# The answer


def _blanked(items: list[dict], blank: dict) -> Iterator[int]:
    for item in items:
        for key, value in blank.items():
            if item[key] != value:
                saved = _size(item[key]) - _size(value)
                item[key] = value
                yield saved


def _dropped(listed: list[dict], items: list[dict]) -> Iterator[int]:
    for item in items:
        comma = 1 if len(listed) > 1 else 0
        listed.remove(item)
        yield _size(item) + comma


def _cuts(tasks: list[dict], runs: list[dict]) -> Iterator[int]:
    """Makes the answer smaller one cut at a time and says how many bytes each saved: what is least missed goes first."""
    oldest = list(reversed(runs))
    finished = [run for run in oldest if run["state"] not in arena_worker.LIVE]
    live = [run for run in oldest if run["state"] in arena_worker.LIVE]
    yield from _blanked(finished, RUN_DETAILS)
    yield from _blanked(list(reversed(tasks)), {"description": ""})
    yield from _dropped(runs, finished)
    yield from _blanked(live, RUN_DETAILS)
    yield from _dropped(runs, live)
    yield from _dropped(tasks, list(reversed(tasks)))


def collect(project: arena_project.Project) -> dict:
    """The answer of `list --json`; `encoded` of it and a line end are at most `LIMIT_BYTES` of UTF-8."""
    with contextlib.redirect_stdout(sys.stderr):  # an adapter that prints must not get into the answer
        tasks = _tasks(project)
    runs = _runs(project)
    answer = {"contract": CONTRACT, "tasks": tasks, "runs": runs}
    excess = _size(answer) + 1 - LIMIT_BYTES
    cuts = _cuts(tasks, runs)
    while excess > 0:
        excess -= next(cuts)  # an answer without tasks and runs is far below the limit
    return answer


# For a person


def _line(text: str) -> str:
    return " ".join(text.split())


def _duration(seconds: float) -> str:
    whole = round(seconds)
    if whole < 60:
        return f"{whole} s"
    if whole < 3600:
        return f"{whole // 60} min {whole % 60:02} s"
    return f"{whole // 3600} h {whole % 3600 // 60:02} min"


def _task_lines(task: dict) -> list[str]:
    said = [task["name"], _line(task["title"])]
    if task["estimateSeconds"] is not None:
        said.append(f"about {_duration(task['estimateSeconds'])}")
    lines = [f"  {'  '.join(said)}"]
    if task["problem"] is not None:
        lines.append(f"    cannot start: {_line(task['problem'])}")
    return lines


def _run_lines(run: dict) -> list[str]:
    said = [run["id"], run["state"], f"{math.floor(run['progress'] * 100)} %"]
    if run["stage"] is not None:
        said.append(f"{_line(run['stage']['name'])} ({run['stage']['index']} of {run['stage']['count']})")
    if run["threads"] is not None:
        said.append(f"{run['threads']} threads")
    if run["speed"] is not None:
        said.append(f"{run['speed']['value']:.3g} {run['speed']['unit']}")
    if run["etaSeconds"] is not None:
        said.append(f"{_duration(run['etaSeconds'])} left")
    if run["cpuPercent"] is not None:
        said.append(f"PC load {run['cpuPercent']:.0f} %")
    lines = [f"  {'  '.join(said)}"]
    if run["error"] is not None:
        lines.append(f"    error: {_line(run['error'])}")
    # What a run that is still going shows of itself; of the others the report says it
    if run["state"] in arena_worker.LIVE:
        for table in run["tables"]:
            lines.append(f"    {_line(table['title'])}")
            lines += [f"      {' | '.join(_line(str(value)) for value in row)}" for row in [table["columns"], *table["rows"]]]
        lines += [f"    log: {_line(line)}" for line in run["log"][-3:]]
    return lines


def text_lines(answer: dict) -> list[str]:
    """The answer of `collect` as `list` shows it to a person."""
    lines = ["Tasks:" if answer["tasks"] else "No tasks."]
    for task in answer["tasks"]:
        lines += _task_lines(task)
    lines.append("Runs, the newest first:" if answer["runs"] else "No runs.")
    for run in answer["runs"]:
        lines += _run_lines(run)
    return lines
