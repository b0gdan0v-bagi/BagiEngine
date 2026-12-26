"""The result pack of a run: what of it is worth taking to another machine (`tools/arena/CLAUDE.md`, "Runs").

`<run>/pack/`, written again by each call:

    report.md, run.json   as the run holds them
    journal.jsonl.gz      the whole lines of the journal
    log.txt.gz            the log
    task.json             the task of `run.json`
    seed_ranges.json      the seeds of the packed lines, in the format of a game's `seedRanges` file
    cases.csv             the table of the packed lines that played a case (`arena_export.py`), when there is one

A report, journal or log the run has not written yet is left out. A run may be packed in any state, also while it plays, so
nothing of it outside `pack/` is written. The same state of a run gives the same bytes: what the pack makes holds no time,
thread count or absolute path."""

from __future__ import annotations

import contextlib
import gzip
import json
import shutil
from pathlib import Path
from typing import Iterator

import arena_export
import arena_host
import arena_run
import arena_schema
import arena_seeds
import arena_tasks
from arena_api import ArenaError, Range

PACK_DIR = "pack"
PACKED_SUFFIX = ".gz"
TASK_FILE = "task.json"
RANGES_FILE = "seed_ranges.json"
GZIP_COMPRESSION = 6


def pack(folder: Path) -> Path:
    """Writes the result pack of the run in `folder` and returns the pack's folder."""
    info = arena_run.read_info(folder)
    target = folder / PACK_DIR
    # Before the journal: that of a playing run is then never behind the report.
    report = _read(folder / arena_run.REPORT_FILE)
    portions = _pack_journal(folder / arena_run.JOURNAL_FILE, target / (arena_run.JOURNAL_FILE + PACKED_SUFFIX))
    _pack_log(folder / arena_run.LOG_FILE, target / (arena_run.LOG_FILE + PACKED_SUFFIX))
    for name, data in ((arena_run.REPORT_FILE, report), (arena_run.RUN_FILE, _read(folder / arena_run.RUN_FILE))):
        if data is not None:
            with arena_host.open_atomic(target / name) as file:
                file.write(data)
    _write_json(target / TASK_FILE, info["task"])
    _write_json(target / RANGES_FILE, {"ranges": _seed_ranges(folder, info, portions)})
    _pack_table(folder, info, target)
    return target


def _read(path: Path) -> bytes | None:
    try:
        return arena_host.read_head(path)
    except FileNotFoundError:
        return None


def _write_json(path: Path, value) -> None:
    arena_host.write_atomic(path, json.dumps(value, indent=2, ensure_ascii=False) + "\n")


@contextlib.contextmanager
def _gzipped(path: Path) -> Iterator[gzip.GzipFile]:
    """A gzip file that replaces `path` when the block ends. Its header holds no name and no time."""
    with arena_host.open_atomic(path) as file:
        with gzip.GzipFile(filename="", mode="wb", fileobj=file, mtime=0, compresslevel=GZIP_COMPRESSION) as packed:
            yield packed


def _pack_journal(journal: Path, packed: Path) -> set[tuple[int, int]]:
    """Packs the whole lines of the journal and returns the first seed and the seeds of their portions of seeds. Not through
    `arena_run.Journal`, which cuts a half-written line off: a worker may be writing it."""
    portions = set()
    try:
        source = journal.open("rb")
    except FileNotFoundError:
        return portions
    with source, _gzipped(packed) as target:
        for number, line in enumerate(source, 1):
            if not line.endswith(b"\n"):
                break
            try:
                portion = arena_schema.parse(line.decode("utf-8"))["portion"]
                if "case" not in portion:
                    portions.add((int(portion["first"]), int(portion["seeds"])))
            except (ValueError, KeyError, TypeError) as error:
                raise ArenaError(f"{journal}:{number}: a broken line of the journal: {type(error).__name__}: {error}") from error
            target.write(line)
    return portions


def _pack_log(log: Path, packed: Path) -> None:
    try:
        source = log.open("rb")
    except FileNotFoundError:
        return
    with source, _gzipped(packed) as target:
        shutil.copyfileobj(source, target)


def _pack_table(folder: Path, info: dict, target: Path) -> None:
    """The table of the cases, from the journal as it was packed: that of a playing run has grown since."""
    packed = target / (arena_run.JOURNAL_FILE + PACKED_SUFFIX)
    if not packed.is_file():
        return
    with gzip.open(packed, "rb") as source:
        held = arena_export.played_cases(source, folder / arena_run.JOURNAL_FILE)
    if held:
        arena_export.write_table(folder, info, held, target / arena_export.TABLE_FILE)


def _declared_ranges(folder: Path, info: dict) -> list[Range]:
    """The ranges of the run's task, asked of the run's own copy of the adapter."""
    try:
        with arena_run.run_adapter(folder, info) as adapter:
            return list(arena_tasks.kinds_of(adapter)[info["task"]["kind"]].ranges(info["task"]))
    except ArenaError:
        raise
    except Exception as error:  # whatever a game's code raises is reported with its run
        raise ArenaError(f"{folder}: the ranges of the task cannot be told: {type(error).__name__}: {error}") from error


def _seed_ranges(folder: Path, info: dict, portions: set[tuple[int, int]]) -> list[dict]:
    """The union of `portions` as entries of a game's `seedRanges` file, judged and unjudged seeds joined apart. A scaled run
    takes no seed of the register, so it has none."""
    if info["scale"] < 1 or not portions:
        return []
    declared = _declared_ranges(folder, info)
    joined: dict[bool, list[list[int]]] = {False: [], True: []}  # [first, end] of every interval
    for first, seeds in sorted(portions):
        judged = arena_seeds.judged_portion(declared, first, seeds)
        if judged is None:
            raise ArenaError(f"{folder}: the portion of {seeds} seeds from {first} lies in none of the task's ranges")
        intervals = joined[judged]
        if intervals and first <= intervals[-1][1]:
            intervals[-1][1] = max(intervals[-1][1], first + seeds)
        else:
            intervals.append([first, first + seeds])
    what = f"the task '{info['name']}', the run {folder.name}"
    return [{"first": first, "seeds": end - first, "judged": judged, "what": what}
            for first, end, judged in sorted((first, end, judged) for judged, intervals in joined.items() for first, end in intervals)]
