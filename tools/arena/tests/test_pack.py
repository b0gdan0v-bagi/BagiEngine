"""The result pack of a run: its files, that it takes nothing from the run, and the seeds it says the run took."""

import gzip
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

import arena_pack
import arena_run
import arena_seeds
from arena_api import ArenaError
from conftest import ARENA_DIR, compare_task, finals_task, sweep_task
from test_run import StopsBefore

PLAIN = ["report.md", "run.json", "seed_ranges.json", "task.json"]
FULL = sorted(PLAIN + ["journal.jsonl.gz", "log.txt.gz"])


def played_run(game, task: dict, **arguments) -> Path:
    folder = game.new_run(task, **arguments)
    arena_run.execute(folder)
    return folder


def contents(folder: Path) -> dict[str, bytes]:
    return {path.relative_to(folder).as_posix(): path.read_bytes() for path in folder.rglob("*") if path.is_file()}


def unpacked(pack: Path, name: str) -> bytes:
    return gzip.decompress((pack / f"{name}.gz").read_bytes())


def ranges_of(pack: Path) -> list[tuple]:
    """The seeds of a pack as a game's own list of seed ranges is read."""
    register = arena_seeds.Register(pack / "no such list", pack / "seed_ranges.json")
    return [(held.first, held.seeds, held.judged) for held in register.played_by_game()]


def test_a_pack_holds_the_results_of_its_run_and_nothing_else(game):
    task = finals_task(title="Прогон ü")
    folder = played_run(game, task)
    pack = arena_pack.pack(folder)
    assert pack == folder / "pack"
    assert sorted(contents(pack)) == FULL
    for name in ("report.md", "run.json"):
        assert (pack / name).read_bytes() == (folder / name).read_bytes()
    for name in ("journal.jsonl", "log.txt"):
        assert unpacked(pack, name) == (folder / name).read_bytes()
    written = (pack / "task.json").read_bytes()
    assert json.loads(written) == task and "Прогон ü".encode("utf-8") in written and b"\r" not in written


def test_the_same_state_of_a_run_gives_the_same_bytes(game):
    folder = played_run(game, finals_task())
    first = contents(arena_pack.pack(folder))
    for path in folder.rglob("*"):
        if path.is_file():
            os.utime(path, (1_000_000, 1_000_000))
    assert contents(arena_pack.pack(folder)) == first


def test_a_half_written_line_is_not_packed_and_stays_in_the_run(game):
    folder = played_run(game, finals_task())
    journal, seeds = folder / "journal.jsonl", folder.parent / arena_seeds.LOCAL_NAME
    whole = journal.read_bytes()
    journal.write_bytes(whole + b'{"key": "half", "portion": {"first": 9')
    kept = journal.read_bytes(), (folder / "log.txt").read_bytes(), seeds.read_bytes()
    assert unpacked(arena_pack.pack(folder), "journal.jsonl") == whole
    assert (journal.read_bytes(), (folder / "log.txt").read_bytes(), seeds.read_bytes()) == kept


def test_a_broken_whole_line_of_the_journal_is_named(game):
    folder = played_run(game, finals_task())
    with (folder / "journal.jsonl").open("ab") as journal:
        journal.write(b"not a line\n")
    with pytest.raises(ArenaError, match=r"journal.jsonl:7: a broken line"):
        arena_pack.pack(folder)


def test_a_stopped_run_is_packed_with_what_it_has_played(game):
    folder = game.new_run(finals_task())
    with pytest.raises(arena_run.Stopped):
        arena_run.execute(folder, StopsBefore(2))
    pack = arena_pack.pack(folder)
    assert sorted(contents(pack)) == FULL
    assert len(unpacked(pack, "journal.jsonl").splitlines()) == 2
    assert ranges_of(pack) == [(1000, 20, True)]


def test_a_run_that_has_played_nothing_is_packed_without_what_it_has_not_written(game):
    pack = arena_pack.pack(game.new_run(finals_task()))
    assert sorted(contents(pack)) == [name for name in PLAIN if name != "report.md"]
    assert ranges_of(pack) == []


def test_the_ranges_are_the_seeds_played_with_judged_and_unjudged_ones_joined_apart(game):
    ranges = [{"name": "judged", "first": 1000, "seeds": 40, "judged": True}, {"name": "next", "first": 1040, "seeds": 40},
              {"name": "after", "first": 1080, "seeds": 40}, {"name": "over", "first": 1100, "seeds": 40},
              {"name": "apart", "first": 5000, "seeds": 20}]
    folder = played_run(game, compare_task(ranges=ranges[::-1], verdict=None))
    pack = arena_pack.pack(folder)
    assert ranges_of(pack) == [(1000, 40, True), (1040, 100, False), (5000, 20, False)]
    notes = {entry["what"] for entry in json.loads((pack / "seed_ranges.json").read_bytes())["ranges"]}
    assert notes == {f"the task 'task', the run {folder.name}"}


def test_the_pack_of_a_run_of_cases_holds_its_journal_and_takes_no_seed(sweeping):
    folder = played_run(sweeping, sweep_task())
    pack = arena_pack.pack(folder)
    assert sorted(contents(pack)) == sorted(FULL + ["cases.csv"])
    assert unpacked(pack, "journal.jsonl") == (folder / "journal.jsonl").read_bytes()
    assert json.loads((pack / "seed_ranges.json").read_bytes()) == {"ranges": []}


def test_the_ranges_of_a_kind_of_the_games_own(game):
    assert ranges_of(arena_pack.pack(played_run(game, finals_task()))) == [(1000, 40, True), (2000, 30, True)]


def test_a_scaled_run_has_taken_no_seed(game):
    folder = played_run(game, finals_task(), scale=0.5)
    pack = arena_pack.pack(folder)
    assert unpacked(pack, "journal.jsonl")
    assert ranges_of(pack) == []


def test_an_adapter_of_the_run_that_cannot_tell_its_ranges_is_an_error_of_the_arena(game):
    folder = played_run(game, finals_task())
    with (folder / "adapter" / "adapter.py").open("a", encoding="utf-8") as adapter:
        adapter.write("\nFinals.ranges = lambda self, task: 1 / 0\n")
    with pytest.raises(ArenaError, match="ZeroDivisionError"):
        arena_pack.pack(folder)


def command(game, *arguments) -> subprocess.CompletedProcess:
    return subprocess.run([sys.executable, str(ARENA_DIR / "arena.py"), "--root", str(game.root), *arguments],
                          capture_output=True, timeout=60)


def test_the_command_prints_the_folder_alone_and_takes_nothing_of_the_checkout_but_the_rules(game):
    game.extend_adapter("print('the adapter is loaded')")
    folder = played_run(game, finals_task())
    game.adapter_file.write_text("def broken(:", encoding="utf-8")
    shutil.rmtree(folder / "adapter" / "__pycache__", ignore_errors=True)
    before = contents(folder)
    done = command(game, "pack", folder.name)
    assert done.returncode == 0, done.stderr
    assert done.stdout.decode("utf-8") == f"{folder / 'pack'}\n"
    assert b"the adapter is loaded" in done.stderr
    assert {name: data for name, data in contents(folder).items() if not name.startswith("pack/")} == before
    refused = command(game, "pack", "no-such-run")
    assert refused.returncode == 2 and not refused.stdout and b"no run 'no-such-run'" in refused.stderr
