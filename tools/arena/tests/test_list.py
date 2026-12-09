"""`list` by contract 1 and `report`: what is read from the files of tasks and runs, whatever they hold. Runs are played by the
worker in this process or written down as their files would be; a run is live while the test holds its lock."""

import json
import os
import subprocess
import sys
import time

import pytest

import arena_host
import arena_list
import arena_project
import arena_run
import arena_schema
import arena_tasks
import arena_worker
from conftest import ARENA_DIR, compare_task

TASK_KEYS = {"name", "title", "description", "estimateSeconds", "problem"}
RUN_KEYS = {"id", "task", "state", "startedAt", "updatedAt", "progress", "etaSeconds", "stage", "threads", "cpuPercent", "speed",
            "error", "tables", "log", "report", "source", "commit"}
# Two participants on the seeds of the two ranges of `compare_task`
COMPARE_WORK = 2 * (100 + 40)
WIDE = "Ёж \"ü\" \\ \t"  # more bytes than characters, in UTF-8 and escaped in JSON


@pytest.fixture
def alive():
    """Makes a run read as one that has a worker."""
    held = []

    def hold(folder):
        lock = arena_host.FileLock(folder / arena_worker.ALIVE_LOCK)
        assert lock.take()
        held.append(lock)

    yield hold
    for lock in held:
        lock.release()


def listed(game) -> dict:
    """The answer as a reader of its JSON gets it, within the limit."""
    text = arena_list.encoded(arena_list.collect(arena_project.load_project(game.root)))
    assert len(text.encode("utf-8")) + 1 <= arena_list.LIMIT_BYTES
    answer = arena_schema.parse(text)
    assert set(answer) == {"contract", "tasks", "runs"} and answer["contract"] == 1
    assert all(set(task) == TASK_KEYS for task in answer["tasks"]) and all(set(run) == RUN_KEYS for run in answer["runs"])
    return answer


def written_run(run: str, state=None, log: str | None = None, report: str | None = None):
    """The folder of a run as the files of one would be: `state` is its state file, a text as it is."""
    folder = arena_project.arena_home() / "invented" / run
    folder.mkdir(parents=True)
    files = {"run.json": json.dumps({"format": arena_run.RUN_FORMAT, "version": arena_run.RUN_VERSION, "name": "task"}),
             "state.json": state if state is None or isinstance(state, str) else json.dumps({"run": run, "task": "task", **state}),
             "log.txt": log, "report.md": report}
    for name, text in files.items():
        if text is not None:
            (folder / name).write_text(text, encoding="utf-8", newline="\n")
    return folder


def played_run(game, task: dict, name: str = "task"):
    """A run of the task, played to its end by a worker in this process."""
    folder = game.new_run(task, name)
    arena_host.write_atomic(folder / "state.json", json.dumps({"state": "queued", "task": name, "ticket": 1}))
    with arena_host.FileLock(folder / arena_worker.ALIVE_LOCK) as lock:
        assert lock.take()
        assert arena_worker.take_over(folder) == 0
    return folder


def big_table(title: str, rows: int, columns: int, cell: str) -> dict:
    return {"title": title, "columns": [cell] * columns, "rows": [[number, *[cell] * (columns - 1)] for number in range(rows)]}


def tool(game, *arguments, **environment) -> subprocess.CompletedProcess:
    command = [sys.executable, str(ARENA_DIR / "arena.py"), "--root", str(game.root), *arguments]
    return subprocess.run(command, capture_output=True, timeout=60, env={**os.environ, **environment})


def test_a_game_without_tasks_and_runs_lists_nothing_and_gets_no_folder(game):
    assert listed(game) == {"contract": 1, "tasks": [], "runs": []}
    assert not arena_project.arena_home().exists()
    assert tool(game, "list").stdout == b"No tasks.\nNo runs.\n"


def test_a_played_run_and_its_task_have_every_key_of_the_contract(game):
    title = "Прогон ü"
    folder = played_run(game, compare_task(title=title, description="two of them"), "good")
    answer = listed(game)
    speed = json.loads((folder.parent / "speed.json").read_text(encoding="utf-8"))["value"]
    assert answer["tasks"] == [{"name": "good", "title": title, "description": "two of them",
                                "estimateSeconds": round(COMPARE_WORK / speed, 1), "problem": None}]
    run, = answer["runs"]
    assert (run["id"], run["task"], run["state"], run["progress"], run["error"]) == (folder.name, "good", "done", 1.0, None)
    assert run["stage"] == {"name": "side", "index": 2, "count": 2} and run["threads"] == arena_host.default_threads()
    assert run["speed"]["value"] > 0 and run["speed"]["unit"] == "plays/s"
    assert (run["etaSeconds"], run["cpuPercent"]) == (None, None) and run["updatedAt"].endswith("Z")
    assert [table["title"] for table in run["tables"]] == ["main", "side"] and len(run["tables"][0]["rows"]) == 2
    assert run["log"][-1].endswith(" done") and len(run["log"]) <= arena_list.LOG_LINES
    assert run["report"] == (folder / "report.md").read_text(encoding="utf-8")


def test_a_run_shows_where_its_task_came_from_and_at_which_commits(game, tmp_path):
    file = tmp_path / "elsewhere" / "idea.json"
    file.parent.mkdir()
    file.write_text(json.dumps(compare_task()), encoding="utf-8")
    played = played_run(game, compare_task(), "good")
    from_file = arena_run.create(game.catalog(), arena_tasks.read_task_file(game.catalog(), file, "an-entry"), now=1_800_000_000)
    info = arena_run.read_info(from_file)
    runs = {run["id"]: run for run in listed(game)["runs"]}
    assert runs[played.name]["source"] == {"kind": "folder", "path": "lab/tasks/good.json", "entry": None}
    assert runs[from_file.name]["source"] == {"kind": "entry", "path": file.as_posix(), "entry": "an-entry"}
    assert runs[from_file.name]["commit"] == info["commit"] == {"root": None, "engine": None, "dirty": None}
    # The file task is the person's own, not the game's: `tasks` stay the folder's.
    assert [task["name"] for task in listed(game)["tasks"]] == ["good"]


def test_a_run_of_before_the_source_and_the_commit_shows_null_for_both(game):
    folder = written_run("task-20260101-000000", {"state": "done"})
    assert [(run["source"], run["commit"]) for run in listed(game)["runs"]] == [(None, None)]
    (folder / "run.json").write_text("{", encoding="utf-8")
    assert [(run["source"], run["commit"]) for run in listed(game)["runs"]] == [(None, None)]


def test_what_run_json_says_of_the_source_and_the_commit_is_made_the_contracts_types(game):
    long = WIDE * 200
    junk = {"source": {"kind": "ftp", "path": 5}, "commit": [1]}
    odd = {"source": {"kind": "file", "path": 7, "entry": long}, "commit": {"root": long, "engine": 5, "dirty": "yes"}}
    for number, held in enumerate([junk, odd, {"source": "x", "commit": {}}, {"source": {}, "commit": None}]):
        folder = written_run(f"task-20260101-00000{number}", {"state": "done"})
        info = {**json.loads((folder / "run.json").read_text(encoding="utf-8")), **held}
        (folder / "run.json").write_text(json.dumps(info), encoding="utf-8")
    runs = {run["id"]: run for run in listed(game)["runs"]}
    pairs = [(runs[f"task-20260101-00000{number}"]["source"], runs[f"task-20260101-00000{number}"]["commit"]) for number in range(4)]
    assert pairs[0] == (None, None)
    source, commit = pairs[1]
    assert (source["kind"], source["path"], len(source["entry"])) == ("file", None, arena_list.TASK_CHARACTERS)
    assert len(commit["root"]) == arena_list.SHA_CHARACTERS and (commit["engine"], commit["dirty"]) == (None, None)
    assert pairs[2] == (None, {"root": None, "engine": None, "dirty": None}) and pairs[3] == (None, None)


def test_the_estimate_of_a_task_waits_for_a_measured_speed(game):
    game.write_task("task", compare_task())
    assert listed(game)["tasks"][0]["estimateSeconds"] is None
    speed = arena_project.arena_home() / "invented" / "speed.json"
    speed.parent.mkdir(parents=True)
    for text, estimate in (('{"value": 28, "unit": "plays/s"}', COMPARE_WORK / 28), ("{", None), ('{"value": 0}', None)):
        speed.write_text(text, encoding="utf-8")
        assert listed(game)["tasks"][0]["estimateSeconds"] == estimate


def test_a_task_that_cannot_start_says_what_check_says(game):
    game.write_task("bad", compare_task(title="Bad", players=["a"]))
    game.write_task("broken", "{")
    game.write_task("deep", "[" * 100_000)
    game.write_task("good", compare_task())
    (game.root / "lab" / "tasks" / "folder.json").mkdir()
    tasks = {task["name"]: task for task in listed(game)["tasks"]}
    assert list(tasks) == ["bad", "broken", "deep", "good"]
    catalog = game.catalog()
    assert tasks["bad"]["problem"] == "; ".join(arena_tasks.problems(catalog, "bad")) and tasks["bad"]["title"] == "Bad"
    for name in ("broken", "deep"):
        assert "cannot be read" in tasks[name]["problem"]
        assert (tasks[name]["title"], tasks[name]["description"], tasks[name]["estimateSeconds"]) == (name, "", None)
    # Until another task declares its judged seeds too
    assert tasks["good"]["problem"] is None
    game.write_task("rival", compare_task(players=["a", "c"], verdict=None))
    assert "of the task 'rival'" in {task["name"]: task for task in listed(game)["tasks"]}["good"]["problem"]
    (game.root / "build" / "program.py").unlink()
    assert all("not built" in task["problem"] for task in listed(game)["tasks"])


def test_every_state_is_shown_the_newest_run_first(game, alive):
    shown = {"state": "running", "progress": 0.5, "etaSeconds": 7, "cpuPercent": 50.0, "threads": 3, "startedAt": "2026-01-01T00:00:00Z",
             "stage": {"name": "only", "index": 1, "count": 2}, "speed": {"value": 4.5, "unit": "plays/s"}}
    states = ["queued", "running", "paused", "stopped", "done", "failed"]
    for number, state in enumerate(states):
        folder = written_run(f"task-20260101-00000{number}", {**shown, "state": state, "error": "why" if state == "failed" else None})
        if state in arena_worker.LIVE:
            alive(folder)
    written_run("task-20260101-000005-2", {**shown, "state": "running"})  # nobody holds its lock
    written_run("task-20251231-235959", None)
    runs = listed(game)["runs"]
    assert [run["id"][len("task-"):] for run in runs] == ["20260101-000005-2", *(f"20260101-00000{n}" for n in range(5, -1, -1)), "20251231-235959"]
    gone, *others, never = runs
    assert (gone["state"], gone["error"], gone["etaSeconds"], gone["cpuPercent"]) == ("stopped", arena_worker.GONE, None, None)
    assert [run["state"] for run in reversed(others)] == states
    for run in others:
        assert run["cpuPercent"] == (50.0 if run["state"] in arena_worker.LIVE else None)
        assert (run["progress"], run["threads"], run["stage"], run["speed"]) == (0.5, 3, shown["stage"], shown["speed"])
    assert others[0]["error"] == "why"
    assert never["state"] == "stopped" and "never started" in never["error"] and never["task"] == "task"
    assert (never["startedAt"], never["threads"], never["tables"], never["log"], never["report"]) == (None, None, [], [], None)


@pytest.mark.parametrize("text", ["{", "[]", '{"state": "sleeping"}', "[" * 100_000])
def test_a_run_with_a_damaged_state_is_shown_with_an_error(game, text):
    folder = written_run("task-20260101-000000", text, log="started\n")
    run, = listed(game)["runs"]
    assert (run["state"], run["task"], run["log"]) == ("stopped", "task", ["started"]) and "cannot be read" in run["error"]
    (folder / "run.json").write_text("{", encoding="utf-8")
    assert listed(game)["runs"][0]["task"] == "task"


def test_values_of_other_types_than_the_contract_says_do_not_reach_the_answer(game):
    written_run("task-20260101-000000", """{"state": "done", "task": 7, "progress": "half", "etaSeconds": 1e999, "stage": [1],
        "speed": {"value": 1e999, "unit": "x"}, "startedAt": 5, "updatedAt": {}, "error": 7, "threads": "many",
        "tables": [5, {"title": "t", "columns": ["a", "b"], "rows": [[1e999, "\\ud800"], [true], [{"x": 1}, 1234567890123456789012]]}]}""")
    run, = listed(game)["runs"]
    for key in ("etaSeconds", "stage", "speed", "startedAt", "updatedAt", "error", "threads"):
        assert run[key] is None, key
    assert (run["task"], run["progress"]) == ("task", 0.0)
    assert run["tables"] == [{"title": "t", "columns": ["a", "b"], "rows": [["inf", "?"], ["True", ""], ["{'x': 1}", "1234567890123456789012"]]}]


def test_a_broken_adapter_is_the_problem_of_every_task_and_the_runs_are_shown(game):
    game.write_task("task", compare_task(title="Still named"))
    written_run("task-20260101-000000", {"state": "done"})
    game.adapter_file.write_text("raise RuntimeError('no adapter today')\n", encoding="utf-8")
    answer = listed(game)
    assert "no adapter today" in answer["tasks"][0]["problem"] and answer["tasks"][0]["title"] == "Still named"
    assert answer["runs"][0]["state"] == "done"


def test_list_json_is_one_utf_8_object_whatever_the_adapter_prints(game):
    title = "Прогон ü"
    game.write_task("task", compare_task(title=title))
    game.extend_adapter("print('the adapter says hello')")
    done = tool(game, "list", "--json", PYTHONIOENCODING="ascii", PYTHONUTF8="0")
    assert done.returncode == 0, done.stderr
    assert done.stdout.count(b"\n") == 1 and done.stdout.endswith(b"}\n")
    assert arena_schema.parse(done.stdout.decode("utf-8"))["tasks"][0]["title"] == title
    assert b"the adapter says hello" in done.stderr


def test_what_one_run_shows_is_cut_and_says_so(game, alive):
    long = WIDE * 100
    tables = [big_table(f"{number}", 500, 40, long) for number in range(9)]
    report = "# Long\n" + f"| {long} |\n" * 2000
    log = "".join(f"{number} {long}\n" for number in range(3000))
    folder = written_run("task-20260101-000000", {"state": "running", "tables": tables, "error": long, "stage":
                                                  {"name": long, "index": 1, "count": 1}}, log=log, report=report)
    alive(folder)
    run, = listed(game)["runs"]
    table = run["tables"][-1]
    assert table["title"] == f"8 ({len(table['rows'])} of 500 rows)" and table["rows"][0][0] == 0
    assert len(table["columns"]) == len(table["rows"][0]) == arena_list.TABLE_COLUMNS
    assert all(len(value) <= arena_list.CELL_CHARACTERS for value in table["columns"])
    assert len(run["log"]) == arena_list.LOG_LINES and run["log"][-1].startswith("2999 ")
    assert all(len(line) <= arena_list.LOG_LINE_CHARACTERS for line in run["log"])
    assert len(run["error"]) == arena_list.MESSAGE_CHARACTERS and run["error"].endswith("...")
    assert len(run["stage"]["name"]) == arena_list.NAME_CHARACTERS
    assert run["report"].startswith("# Long\n") and run["report"].endswith(f"`report {folder.name}` prints the whole report.*\n")
    assert f"| {long} |\n\n*Cut here" in run["report"]  # at the end of a line


def test_an_answer_that_is_too_big_loses_the_oldest_finished_runs_first(game, alive):
    long = WIDE * 100
    for number in range(5):
        game.write_task(f"task{number}", compare_task(description=long * 10, verdict=None, ranges=[{"name": "only", "first": 10, "seeds": 5}]))
    # The live run is the oldest of all, and as big as a run can be.
    live = written_run("task-20250101-000000", {"state": "paused", "tables": [big_table("t", 500, 40, long)]},
                       log=f"{long}\n" * 100, report=f"{long}\n" * 1000)
    alive(live)
    for number in range(300):
        written_run(f"task-20260101-{number:06}", {"state": "done", "tables": [big_table("t", 2, 3, "x")]},
                    log="queued\ndone\n", report="# Short\n" * 200)
    answer = listed(game)
    assert [task["name"] for task in answer["tasks"]] == [f"task{number}" for number in range(5)]
    *finished, kept = answer["runs"]
    assert kept["id"] == live.name and kept["tables"][0]["rows"] and len(kept["log"]) == arena_list.LOG_LINES and "*Cut here" in kept["report"]
    assert [run["id"] for run in finished] == [f"task-20260101-{number:06}" for number in range(299, 299 - len(finished), -1)]
    assert len(finished) == arena_list.FINISHED_RUNS
    assert finished[0]["report"] and finished[0]["tables"] and finished[0]["log"]
    assert (finished[-1]["report"], finished[-1]["tables"], finished[-1]["log"]) == (None, [], [])


def test_the_answer_stays_within_the_limit_when_nothing_but_leaving_out_is_left(game, alive):
    long = WIDE * 100
    for number in range(300):
        game.write_task(f"task{number:03}", compare_task(title=long, description=long, players=[long]))
    for number in range(20):
        folder = written_run(f"task-20260101-{number:06}", {"state": "queued", "error": long}, log=f"{long}\n" * 20, report=long * 100)
        alive(folder)
    answer = listed(game)
    assert answer["tasks"] and answer["tasks"][0]["name"] == "task000" and answer["tasks"][0]["description"] == ""
    # Cut no further than it had to be: another task would not have fitted.
    size = len(arena_list.encoded(answer).encode("utf-8"))
    assert len(answer["tasks"]) < 300 and size > arena_list.LIMIT_BYTES - 2000


def test_the_answer_stays_within_the_limit_when_every_run_has_a_long_source_and_commit(game, alive):
    long = WIDE * 100
    for number in range(arena_list.FINISHED_RUNS + 20):
        folder = written_run(f"task-20260101-{number:06}", {"state": "queued" if number < 20 else "done"})
        info = {**json.loads((folder / "run.json").read_text(encoding="utf-8")), "source": {"kind": "entry", "path": long, "entry": long},
                "commit": {"root": long, "engine": long, "dirty": True}}
        (folder / "run.json").write_text(json.dumps(info), encoding="utf-8")
        if number < 20:
            alive(folder)
    runs = listed(game)["runs"]
    assert len(runs) >= 20 and all(len(run["source"]["path"]) == arena_list.TASK_CHARACTERS for run in runs)


def test_a_list_of_a_hundred_runs_takes_well_under_a_second(game):
    for number in range(5):
        game.write_task(f"task{number}", compare_task(verdict=None, ranges=[{"name": "only", "first": number * 100, "seeds": 50}]))
    for number in range(100):
        written_run(f"task-20260101-{number:06}", {"state": "done", "tables": [big_table("t", 20, 7, "some cell")] * 2},
                    log="a line of the log\n" * 500, report="a line of the report\n" * 500)
    project = arena_project.load_project(game.root)
    # The best of a few: what a virus scanner does with files the test has only just written is not the list's time.
    seconds = []
    for _ in range(3):
        started = time.monotonic()
        text = arena_list.encoded(arena_list.collect(project))
        seconds.append(time.monotonic() - started)
    assert min(seconds) < 1.0, seconds
    assert len(arena_schema.parse(text)["runs"]) == arena_list.FINISHED_RUNS


def everything_below(folder) -> dict:
    return {path.relative_to(folder).as_posix(): (path.stat().st_mtime_ns, path.read_bytes() if path.is_file() else None)
            for path in folder.rglob("*")}


def test_a_list_writes_nothing_and_starts_no_program(game, monkeypatch):
    played_run(game, compare_task(), "good")
    gone = written_run("task-20260101-000000", {"state": "running"}, log="started\nhalf a li")
    (gone / "alive.lock").write_bytes(b"")
    written_run("task-20260101-000001", {"state": "queued"})
    (gone / "journal.jsonl").write_bytes(b'{"half')
    before = everything_below(arena_project.arena_home())

    def no_program(*arguments, **options):
        raise AssertionError("a program was started")

    monkeypatch.setattr(subprocess, "Popen", no_program)
    monkeypatch.setattr(arena_host, "run_portion", no_program)
    answer = listed(game)
    arena_list.text_lines(answer)
    assert {run["state"] for run in answer["runs"]} == {"done", "stopped"}
    assert everything_below(arena_project.arena_home()) == before


def test_list_shows_a_person_the_tasks_and_the_runs(game, alive):
    game.write_task("good", compare_task(title="Two\nlines"))
    game.write_task("broken", "{")
    live = written_run("task-20260101-000001", {"state": "running", "progress": 0.456, "threads": 3, "cpuPercent": 41.4, "etaSeconds": 3700,
                                                "stage": {"name": "main", "index": 1, "count": 2}, "speed": {"value": 123.4, "unit": "plays/s"},
                                                "tables": [big_table("so far", 1, 2, "cell")]}, log="one\ntwo\nthree\nfour\n")
    alive(live)
    written_run("task-20260101-000000", {"state": "failed", "error": "it\nbroke", "tables": [big_table("old", 1, 2, "x")]}, log="five\n")
    speed = arena_project.arena_home() / "invented" / "speed.json"
    speed.write_text(json.dumps({"value": 2, "unit": "plays/s"}), encoding="utf-8")
    done = tool(game, "list")
    assert done.returncode == 0, done.stderr
    lines = done.stdout.decode("utf-8").splitlines()
    assert lines[0] == "Tasks:" and "  good  Two lines  about 2 min 20 s" in lines
    assert any(line.startswith("    cannot start: ") for line in lines)
    assert lines[lines.index("Runs, the newest first:") + 1:] == [
        "  task-20260101-000001  running  45 %  main (1 of 2)  3 threads  123 plays/s  1 h 01 min left  PC load 41 %",
        "    so far", "      cell | cell", "      0 | cell", "    log: two", "    log: three", "    log: four",
        "  task-20260101-000000  failed  0 %", "    error: it broke"]


def test_report_prints_the_report_of_a_run_as_it_was_written(game):
    text = "# Отчёт ü\n\n| a |\n" + "long\n" * 20_000
    folder = written_run("task-20260101-000000", {"state": "done"}, report=text)
    done = tool(game, "report", folder.name, PYTHONIOENCODING="ascii", PYTHONUTF8="0")
    assert (done.returncode, done.stdout) == (0, text.encode("utf-8")), done.stderr
    silent = written_run("task-20260101-000001", {"state": "stopped"})
    for run, said in ((silent.name, b"has no report yet"), ("task-20000101-000000", b"no run"), ("..", b"no run")):
        done = tool(game, "report", run)
        assert (done.returncode, done.stdout) == (2, b"") and said in done.stderr


def test_a_checkout_without_a_rules_block_has_no_list(game):
    game.write_rules("# nothing here\n")
    done = tool(game, "list", "--json")
    assert (done.returncode, done.stdout) == (1, b"") and b"no ```json block" in done.stderr
