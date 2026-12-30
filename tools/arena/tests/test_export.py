"""The cases of a run as a CSV file, one of them run again, and the table in the result pack."""

import csv
import io
import json
import os
import shlex
import subprocess
import sys

import pytest

import arena
import arena_export
import arena_pack
import arena_run
from conftest import compare_task, journal_of, sweep_task
from test_cases import STEPS_KIND, steps_task
from test_pack import command, contents
from test_run import StopsBefore

VERSIONS = {"root": "1111", "engine": "2222", "dirty": False}


@pytest.fixture(autouse=True)
def versions(monkeypatch):
    monkeypatch.setattr(arena_run, "commit_of", lambda root, engine_dir: VERSIONS)


def played_run(game, task: dict):
    folder = game.new_run(task)
    arena_run.execute(folder)
    return folder


def table_of(path) -> tuple[list[str], list[dict]]:
    data = path.read_bytes()
    assert b"\r" not in data
    reader = csv.DictReader(io.StringIO(data.decode("utf-8")))
    return reader.fieldnames, list(reader)


def said(done: subprocess.CompletedProcess) -> list[str]:
    assert done.returncode == 0, done.stderr
    return done.stdout.decode("utf-8").splitlines()


def test_the_table_has_a_row_per_case_and_participant_with_params_metrics_and_versions(sweeping):
    folder = played_run(sweeping, sweep_task())
    assert said(command(sweeping, "export", folder.name)) == [str(folder / "cases.csv")]
    columns, rows = table_of(folder / "cases.csv")
    assert columns == ["case", "player", "step", "size", "work", "error", "commit", "engine_commit", "dirty",
                       "program_sha256", "command", "rerun"]
    assert [(row["case"], row["player"]) for row in rows[:3]] == [
        ("step=0.5,size=16", "a"), ("step=0.5,size=16", "b"), ("step=0.5,size=64", "a")]
    assert len(rows) == 8
    digest = json.loads((folder / "run.json").read_bytes())["copies"]["files/build/program.py"]
    assert {name: rows[1][name] for name in columns[2:10]} == {
        "step": "0.5", "size": "16", "work": "2.0", "error": repr(0.25 * 0.85), "commit": "1111", "engine_commit": "2222",
        "dirty": "false", "program_sha256": digest}
    assert shlex.split(rows[1]["rerun"]) == ["arena.py", "rerun", folder.name, "step=0.5,size=16"]


def test_the_command_of_a_case_that_starts_with_a_dash_parses(sweeping, tmp_path):
    folder = played_run(sweeping, sweep_task())
    portion, cells = arena_export._journal_cases(folder)[0]
    portion["case"]["name"] = "-x"
    arena_export.write_table(folder, arena_run.read_info(folder), [(portion, cells)], tmp_path / "cases.csv")
    words = shlex.split(table_of(tmp_path / "cases.csv")[1][0]["rerun"])
    options = arena.parser().parse_args(words[1:])
    assert (options.id, options.case) == (folder.name, "-x")


def test_the_command_of_a_row_answers_with_the_values_of_the_row(sweeping):
    folder = played_run(sweeping, sweep_task())
    _, rows = table_of(arena_export.export(folder))
    line = rows[1]["command"]
    assert str(folder) not in line
    if os.name != "nt":
        python, *arguments = shlex.split(line)
        assert python == "python3" and arguments[-2:] == ["--threads", "1"]
        line = [sys.executable, *arguments]
    done = subprocess.run(line, cwd=folder / "files", capture_output=True, timeout=60)
    assert done.returncode == 0, done.stderr
    own = json.loads(done.stdout)["participants"][1]["own"]
    assert (repr(own["work"]), repr(own["error"])) == (rows[1]["work"], rows[1]["error"])


def test_a_metric_a_case_lacks_is_empty_and_a_name_that_is_a_column_is_led_by_what_it_is(sweeping):
    cases = [{"name": "one", "step": 0.5, "commit": "x", "work": 3, "diverges": "b"}, {"name": "two", "damped": True}]
    columns, rows = table_of(arena_export.export(played_run(sweeping, sweep_task(grid=None, cases=cases))))
    assert columns[:9] == ["case", "player", "step", "param:commit", "work", "diverges", "damped", "metric:work", "error"]
    assert [row["error"] for row in rows[:2]] == ["0.25", ""]
    assert rows[0]["param:commit"] == "x" and rows[0]["work"] == "3" and rows[0]["metric:work"] == "2.0"
    assert rows[0]["commit"] == "1111" and rows[0]["damped"] == ""
    assert rows[2]["damped"] == "true" and rows[2]["step"] == ""


def test_an_adapter_that_cannot_tell_a_command_leaves_it_empty(sweeping):
    folder = played_run(sweeping, sweep_task())
    for broken in ("Arena.command = lambda self, call: 1 / 0", "def broken(:"):
        with (folder / "adapter" / "adapter.py").open("a", encoding="utf-8") as adapter:
            adapter.write(f"\n{broken}\n")
        _, rows = table_of(arena_export.export(folder))
        assert {row["command"] for row in rows} == {""} and rows[0]["error"] == "0.25"


def test_rerun_says_that_the_values_are_equal_and_leaves_the_run_as_it_is(sweeping):
    sweeping.extend_adapter("print('the adapter is loaded')")
    folder = played_run(sweeping, sweep_task())
    with (folder / "journal.jsonl").open("ab") as journal:
        journal.write(b'{"key": "half')
    _, rows = table_of(arena_export.export(folder))
    assert len(rows) == 8
    kept = {name: (folder / name).read_bytes() for name in ("journal.jsonl", "report.md", "log.txt", "run.json")}
    done = command(sweeping, "rerun", folder.name, "step=0.5,size=16")
    lines = said(done)
    assert lines[:3] == ["case: step=0.5,size=16", "params: step=0.5, size=16",
                         f"versions: commit=1111, engine_commit=2222, dirty=false, program_sha256={rows[0]['program_sha256']}"]
    assert lines[3] == f"folder: {folder / 'files'}" and lines[4] == f"command: {rows[0]['command']}"
    assert lines[5:] == ["a: work=2.0, error=0.25: equal to the run's", f"b: work=2.0, error={0.25 * 0.85!r}: equal to the run's"]
    assert b"the adapter is loaded" in done.stderr
    assert {name: (folder / name).read_bytes() for name in kept} == kept


def test_rerun_says_which_values_differ_from_the_journals(sweeping):
    folder = played_run(sweeping, sweep_task())
    lines = journal_of(folder)
    own = lines[0]["cells"][0]["own"]
    own["error"]["mean"] = 0.5
    del own["work"]
    (folder / "journal.jsonl").write_bytes("".join(json.dumps(line) + "\n" for line in lines).encode("utf-8"))
    assert said(command(sweeping, "rerun", folder.name, "step=0.5,size=16"))[5] == (
        "a: work=2.0, error=0.25: differs from the run's: error was 0.5, is 0.25; work was none, is 2.0")


def test_rerun_plays_a_case_the_run_has_not_played(sweeping):
    folder = sweeping.new_run(sweep_task())
    with pytest.raises(arena_run.Stopped):
        arena_run.execute(folder, StopsBefore(1))
    journal = (folder / "journal.jsonl").read_bytes()
    lines = said(command(sweeping, "rerun", folder.name, "step=0.25,size=64"))
    assert lines[5:] == ["a: work=4.0, error=0.0625: the run has no values of this case",
                         f"b: work=4.0, error={0.0625 * 0.85!r}: the run has no values of this case"]
    assert (folder / "journal.jsonl").read_bytes() == journal


def test_the_case_that_failed_a_run_is_an_error_with_what_the_program_said(sweeping):
    cases = [{"name": "one", "step": 0.5}, {"name": "broken", "step": "fine"}]
    folder = sweeping.new_run(sweep_task(grid=None, cases=cases))
    with pytest.raises(arena_run.RunFailed):
        arena_run.execute(folder)
    done = command(sweeping, "rerun", folder.name, "broken")
    assert done.returncode == 1 and b"the program exited with 1" in done.stderr and b"TypeError" in done.stderr
    assert b"command: " in done.stdout


def test_a_kind_of_the_games_own_is_exported_and_needs_players_for_a_case_it_has_not_played(game):
    game.extend_adapter(STEPS_KIND)
    folder = game.new_run(steps_task())
    with pytest.raises(arena_run.Stopped):
        arena_run.execute(folder, StopsBefore(1))
    _, rows = table_of(arena_export.export(folder))
    assert [(row["case"], row["player"]) for row in rows] == [("step=0.8", "a"), ("step=0.8", "b")]
    assert said(command(game, "rerun", folder.name, "step=0.8"))[-1].endswith("equal to the run's")
    refused = command(game, "rerun", folder.name, "step=0.4")
    assert refused.returncode == 2 and b"names no 'players'" in refused.stderr


def test_a_run_of_seeds_and_an_unknown_case_are_refused(sweeping):
    seeds = played_run(sweeping, compare_task())
    for arguments, reason in (((seeds.name,), b"has no played case"), ((seeds.name, "one"), b"has no cases")):
        refused = command(sweeping, "export" if len(arguments) == 1 else "rerun", *arguments)
        assert refused.returncode == 2 and not refused.stdout and reason in refused.stderr
    assert not (seeds / "cases.csv").exists()
    cases = played_run(sweeping, sweep_task())
    refused = command(sweeping, "rerun", cases.name, "no such case")
    assert refused.returncode == 2 and not refused.stdout and b"has no case 'no such case'" in refused.stderr


def test_rerun_of_a_changed_copy_is_an_error(sweeping):
    folder = played_run(sweeping, sweep_task())
    (folder / "files" / "data" / "base.json").write_text("{}", encoding="utf-8")
    done = command(sweeping, "rerun", folder.name, "step=0.5,size=16")
    assert done.returncode == 1 and b"gone or changed" in done.stderr and not done.stdout


def test_the_pack_of_a_run_of_cases_holds_the_table(sweeping):
    folder = played_run(sweeping, sweep_task())
    pack = arena_pack.pack(folder)
    first = contents(pack)
    assert first["cases.csv"] == arena_export.export(folder).read_bytes()
    assert contents(arena_pack.pack(folder)) == first
