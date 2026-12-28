"""A run: its folder, the journal and what survives an interruption. The kind that is played is the invented game's `finals`,
whose second range depends on the answers of the first."""

import json
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

import arena_host
import arena_project
import arena_run
import arena_tasks
from arena_api import ArenaError, Refused
from conftest import finals_task, journal_of, one_range, results_of

PORTIONS = 6  # of `finals_task`
# Executes a run with the runner's own copy, in a fresh interpreter, and dies without a word while the third portion plays.
DIES_IN_THE_THIRD_PORTION = """
import os, sys
sys.path.insert(0, sys.argv[1] + "/tool/arena")
import arena_run

class Dies(arena_run.Control):
    portions = 0

    def before_portion(self):
        self.portions += 1
        return 1

    def stop_requested(self):
        if self.portions == 3:
            os._exit(9)
        return False

arena_run.execute(sys.argv[1], Dies())
"""
PLAYS_FROM_ITS_COPY = """
import sys
sys.path.insert(0, sys.argv[1] + "/tool/arena")
import arena_run
arena_run.execute(sys.argv[1])
"""
NAMES_ITS_NEIGHBOUR = """
import sys
sys.path.insert(0, sys.argv[1] + "/tool/arena")
import arena_host, bagi_files
print(bagi_files.__file__)
"""


class StopsBefore(arena_run.Control):
    """Stops before the portion number `portion` (from 0) of those this execution plays."""

    def __init__(self, portion: int):
        super().__init__()
        self.left = portion

    def before_portion(self):
        if self.left == 0:
            raise arena_run.Stopped()
        self.left -= 1
        return self.threads


@pytest.fixture
def whole(game, played):
    """What an uninterrupted run of the task finds; the count of started portions begins after it."""
    folder = game.new_run(finals_task())
    arena_run.execute(folder)
    played.clear()
    return results_of(folder)


def test_a_run_plays_its_portions_and_keeps_them(game, played):
    folder = game.new_run(finals_task())
    seen = []

    class Watches(arena_run.Control):
        def begin(self, context):
            self.context = context

        def before_portion(self):
            seen.append((self.context.progress, self.context.current_stage))
            return 3

    control = Watches()
    context = arena_run.execute(folder, control)
    assert played == [(1000, 10), (1010, 10), (1020, 10), (1030, 10), (2000, 15), (2015, 15)]
    lines = journal_of(folder)
    assert len({line["key"] for line in lines}) == PORTIONS
    assert [line["threads"] for line in lines] == [3] * PORTIONS
    assert lines[0]["portion"] == {"participants": ["a", "b", "c"], "first": 1000, "seeds": 10, "others": None, "fields": {"profile": "base"}}
    # `b` is the strongest of the invented game, so the answers of the heats put it in the final.
    assert lines[-1]["portion"]["participants"] == ["a", "b"]
    assert seen[0] == (0.0, {"name": "heats", "index": 1, "count": 2})
    assert seen[4] == (120 / 180, {"name": "final", "index": 2, "count": 2})
    assert context.progress == 1.0 and context.current_tables[0].title == "final"
    assert (folder / "report.md").read_text(encoding="utf-8").startswith("The finals of the invented game\n")
    log = (folder / "log.txt").read_text(encoding="utf-8")
    assert "started" in log and "on 15 seeds from 2015" in log and "done" in log
    claimed = arena_tasks.register_of(game.catalog().project).played_here()
    assert [(held.first, held.seeds, held.judged) for held in claimed] == [(1000, 40, True), (2000, 30, True)]


def test_a_finished_run_executed_again_plays_nothing(game, played, whole):
    folder = game.new_run(finals_task())
    arena_run.execute(folder)
    played.clear()
    arena_run.execute(folder, StopsBefore(0))
    assert played == [] and results_of(folder) == whole


@pytest.mark.parametrize("portion", range(PORTIONS))
def test_a_run_stopped_between_portions_goes_on_to_the_same_end(game, played, whole, portion):
    folder = game.new_run(finals_task())
    with pytest.raises(arena_run.Stopped):
        arena_run.execute(folder, StopsBefore(portion))
    assert len(played) == portion
    arena_run.execute(folder)
    assert len(played) == len(set(played)) == PORTIONS
    assert results_of(folder) == whole
    assert "stopped" in (folder / "log.txt").read_text(encoding="utf-8")


def test_a_run_that_dies_inside_a_portion_goes_on_to_the_same_end(game, played):
    task = finals_task(sleepSeconds=2 * arena_host.POLL_SECONDS)  # long enough to be polled
    reference = game.new_run(task)
    arena_run.execute(reference)
    folder = game.new_run(task)
    died = subprocess.run([sys.executable, "-c", DIES_IN_THE_THIRD_PORTION, str(folder)], capture_output=True, timeout=60)
    assert died.returncode == 9, died.stderr
    kept = [(line["portion"]["first"], line["portion"]["seeds"]) for line in journal_of(folder)]
    assert kept == [(1000, 10), (1010, 10)]
    played.clear()
    arena_run.execute(folder)
    assert played == [(1020, 10), (1030, 10), (2000, 15), (2015, 15)]
    assert results_of(folder) == results_of(reference)


@pytest.mark.parametrize("ending", [None, KeyboardInterrupt])
def test_a_stop_inside_a_long_portion_ends_its_program_at_once(game, monkeypatch, ending):
    folder = game.new_run(finals_task(sleepSeconds=60))
    programs = []

    class Spied(subprocess.Popen):
        def __init__(self, arguments, **options):
            super().__init__(arguments, **options)
            if "--first" in arguments:  # a portion's program, not what is started to end it
                programs.append(self)

    class Asks(arena_run.Control):
        def stop_requested(self):
            if ending:
                raise ending()
            return True

    monkeypatch.setattr(arena_host.subprocess, "Popen", Spied)
    with pytest.raises(ending or arena_run.Stopped):
        arena_run.execute(folder, Asks())
    assert len(programs) == 1 and programs[0].poll() is not None
    assert programs[0].returncode != 0  # killed: left to sleep it out, it ends with 0
    assert not (folder / "journal.jsonl").exists()


@pytest.mark.parametrize("kept", [0, 3, PORTIONS])
def test_a_line_that_was_being_written_is_cut_off_and_its_portion_played_again(game, played, whole, kept):
    folder = game.new_run(finals_task())
    arena_run.execute(folder)
    journal = folder / "journal.jsonl"
    lines = journal.read_bytes().splitlines(keepends=True)
    torn = lines[kept - 1 if kept == PORTIONS else kept][:25]
    journal.write_bytes(b"".join(lines[:kept]) + torn)
    played.clear()
    arena_run.execute(folder)
    assert len(played) == PORTIONS - kept
    assert results_of(folder) == whole


def swapped_key(line: bytes) -> bytes:
    record = json.loads(line)
    record["key"] = "0" * 64
    return json.dumps(record).encode("utf-8") + b"\n"


def fewer_cells(line: bytes) -> bytes:
    record = json.loads(line)
    del record["cells"][2]
    return json.dumps(record).encode("utf-8") + b"\n"


@pytest.mark.parametrize("damage", [lambda line: line[:25] + b"\n", lambda line: b"\n", lambda line: b"[]\n", swapped_key, fewer_cells])
def test_a_broken_whole_line_of_the_journal_is_an_error_never_skipped(game, played, damage):
    folder = game.new_run(finals_task())
    arena_run.execute(folder)
    journal = folder / "journal.jsonl"
    lines = journal.read_bytes().splitlines(keepends=True)
    lines[1] = damage(lines[1])
    journal.write_bytes(b"".join(lines))
    played.clear()
    with pytest.raises(arena_run.RunFailed, match=r"journal\.jsonl:2: a broken line"):
        arena_run.execute(folder)
    assert played == [] and journal.read_bytes() == b"".join(lines)


def test_a_run_copies_what_it_reads(game):
    lab = game.root / "lab"
    for name in ("invented_sizes.py", "tests/test_it.py", "deeper/more.py", "__pycache__/stale.py", "notes.txt"):
        (lab / name).parent.mkdir(parents=True, exist_ok=True)
        (lab / name).write_text("", encoding="utf-8")
    for name in ("build/needed.dll", "build/needed.dylib", "build/needed.so", "build/other.bin", "data/sets/one.json"):
        (game.root / name).parent.mkdir(parents=True, exist_ok=True)
        (game.root / name).write_text("{}", encoding="utf-8")
    game.extend_adapter("Arena.files = lambda self, task: ['data/base.json', 'data/sets']")
    folder = game.new_run(finals_task())
    info = arena_run.read_info(folder)
    assert folder.parent == arena_project.arena_home() / "invented"
    assert sorted(name for name in info["copies"] if not name.startswith("tool/")) == [
        "adapter/adapter.py", "adapter/deeper/more.py", "adapter/invented_sizes.py", "files/build/needed.dll", "files/build/needed.dylib",
        "files/build/needed.so", "files/build/program.py", "files/data/base.json", "files/data/sets/one.json"]
    assert "tool/arena/arena.py" in info["copies"] and "tool/alltests/alltests_host.py" in info["copies"]
    assert not [name for name in info["copies"] if name.startswith("tool/arena/tests")]
    assert (info["portionCells"], info["scale"], info["program"], info["register"]) == (30, 1.0, "build/program.py", None)


def test_a_run_reads_nothing_of_the_checkout_once_it_is_made(game, whole):
    played = game.root / "lab" / "played.json"
    played.write_text('{"ranges": [{"first": 1, "seeds": 5, "what": "long ago"}]}', encoding="utf-8")
    game.block["seedRanges"] = "lab/played.json"
    game.write_rules()
    (game.adapter_file.parent / "invented_flags.py").write_text("NAME = 'plays/s'\n", encoding="utf-8")
    game.extend_adapter("import invented_flags\nArena.unit = invented_flags.NAME")
    folder = game.new_run(finals_task())
    assert arena_run.read_info(folder)["register"] == "register/played.json"
    shutil.rmtree(game.root)
    done = subprocess.run([sys.executable, "-c", PLAYS_FROM_ITS_COPY, str(folder)], capture_output=True, timeout=60)
    assert done.returncode == 0, done.stderr
    assert results_of(folder) == whole


def test_the_copy_of_the_runner_finds_its_neighbours_in_the_run_folder(game):
    folder = game.new_run(finals_task())
    done = subprocess.run([sys.executable, "-I", "-c", NAMES_ITS_NEIGHBOUR, str(folder)], capture_output=True, text=True, timeout=60)
    assert done.returncode == 0, done.stderr
    assert Path(done.stdout.strip()) == (folder / "tool" / "common" / "bagi_files.py").resolve()


def test_the_copy_of_the_game_list_holds_its_seeds_against_the_run(game):
    played = game.root / "lab" / "played.json"
    played.write_text('{"ranges": [{"first": 1035, "seeds": 5, "what": "published"}]}', encoding="utf-8")
    game.block["seedRanges"] = "lab/played.json"
    game.write_rules()
    folder = game.new_run(finals_task())
    played.write_text('{"ranges": []}', encoding="utf-8")
    with pytest.raises(arena_run.RunFailed, match=r"played\.json.*published"):
        arena_run.execute(folder)
    assert [line["portion"]["first"] for line in journal_of(folder)] == [1000, 1010, 1020]


@pytest.mark.parametrize("name", ["files/data/base.json", "files/build/program.py", "adapter/adapter.py"])
def test_a_copy_that_changed_fails_the_run(game, played, name):
    folder = game.new_run(finals_task())
    with (folder / name).open("ab") as file:
        file.write(b" ")
    with pytest.raises(arena_run.RunFailed, match="gone or changed"):
        arena_run.execute(folder)
    assert played == []


@pytest.mark.parametrize("code, error, reason", [
    ("Arena.files = lambda self, task: ['../outside.json']", ArenaError, "below the root"),
    ("Arena.files = lambda self, task: [__import__('pathlib').Path.cwd()]", ArenaError, "below the root"),
    ("Arena.files = lambda self, task: ['data/nothing.json']", ArenaError, "no file or folder 'data/nothing.json'"),
    ("Arena.program = lambda self: 'build/nothing'", Refused, "the program is not built"),
    ("Arena.program = lambda self: '../program.py'", ArenaError, "below the root"),
])
def test_a_run_that_cannot_be_made_leaves_nothing(game, code, error, reason):
    game.extend_adapter(code)
    with pytest.raises(error, match=reason):
        game.new_run(finals_task())
    home = arena_project.arena_home()
    assert not home.exists() or list(home.rglob("*")) == [home / "invented"]


@pytest.mark.parametrize("scale", [0, -0.5, 1.5])
def test_a_scale_outside_its_bounds_is_refused(game, scale):
    with pytest.raises(Refused, match="scale"):
        game.new_run(finals_task(), scale=scale)


def test_runs_of_the_same_moment_get_folders_of_their_own(game):
    game.write_task("task", finals_task())
    catalog = game.catalog()
    first, second = (arena_run.create(catalog, "task", now=0) for _ in range(2))
    assert first.name.startswith("task-19") and second.name == f"{first.name}-2"


def test_a_scaled_run_plays_fewer_seeds_far_away_and_records_nothing(game, played):
    (game.root / "lab" / "played.json").write_text('{"ranges": [{"first": 0, "seeds": 100000, "what": "all"}]}', encoding="utf-8")
    game.block["seedRanges"] = "lab/played.json"
    game.write_rules()
    folder = game.new_run(finals_task(), scale=0.25)
    context = arena_run.execute(folder)
    shift = arena_project.DEFAULT_SCALE_SHIFT
    assert played == [(1000 + shift, 10), (2000 + shift, 8)]  # round(40 * 0.25), round(30 * 0.25)
    assert context.progress == 1.0
    assert not (arena_project.arena_home() / "invented" / "seeds.json").exists()


def test_a_scaled_range_keeps_at_least_two_seeds(game, played):
    arena_run.execute(game.new_run(finals_task(), scale=0.001))
    assert [seeds for _, seeds in played] == [2, 2]


def test_a_scaled_run_may_not_look_at_the_real_seeds(game, played):
    game.extend_adapter("Finals.run = lambda self, context: context.play(['a', 'b'], 1000, 10)")
    with pytest.raises(arena_run.RunFailed, match="only the seeds of `context.range`"):
        arena_run.execute(game.new_run(finals_task(), scale=0.5))
    assert played == []


def test_judged_seeds_another_task_has_played_fail_the_run(game, played):
    first = game.new_run(finals_task())
    second = game.new_run(finals_task(crew=["a", "b"]), name="other")  # both made before either has played
    arena_run.execute(first)
    played.clear()
    with pytest.raises(arena_run.RunFailed, match="'task' has played here as judged"):
        arena_run.execute(second)
    assert played == [] and not (second / "journal.jsonl").exists()
    assert "failed: " in (second / "log.txt").read_text(encoding="utf-8")


def test_a_portion_outside_the_ranges_fails_the_run(game, played):
    game.extend_adapter("Finals.run = lambda self, context: context.play(['a', 'b'], 7, 10)")
    with pytest.raises(arena_run.RunFailed, match="lies in none of its ranges"):
        arena_run.execute(game.new_run(finals_task()))
    assert played == []


def test_a_failing_program_fails_the_run_with_what_it_said(game, played):
    folder = game.new_run(finals_task(failFrom=1025))
    for _ in range(2):
        with pytest.raises(arena_run.RunFailed, match=r"from 1020: the program exited with 3\n.*cannot be played"):
            arena_run.execute(folder)
    assert played == [(1000, 10), (1010, 10), (1020, 10), (1020, 10)]
    assert "cannot be played" in (folder / "log.txt").read_text(encoding="utf-8")


@pytest.mark.parametrize("code, reason", [
    ("Arena.read = lambda self, call, output: {}", "cannot be read: read\\(\\) returned dict"),
    ("Arena.read = lambda self, call, output: int(output)", "cannot be read: ValueError"),
    ("Arena.read = lambda self, call, output: arena_api.Cells([])", "0 entries for 3 participants"),
    ("Arena.command = lambda self, call: call.fields['nothing']", "KeyError"),
    ("Finals.run = lambda self, context: context.range('nothing')", "no range 'nothing'"),
    ("Finals.run = lambda self, context: {}['gone']", "KeyError: 'gone'"),
    ("Finals.run = lambda self, context: context.play('ab', 1000, 10)", "list of names"),
    ("Finals.run = lambda self, context: context.play(['a'], 1000, 0)", "at least 1 seed"),
    ("Finals.run = lambda self, context: context.stage('x', 0, 1)", "a stage is"),
    ("Finals.run = lambda self, context: context.tables([arena_api.Table('t', ['one'], [[None]])])", "a string or a finite number"),
    ("Finals.run = lambda self, context: context.tables([arena_api.Table('t', ['one'], [[1, 2]])])", "a list of 1 cells"),
])
def test_what_the_adapter_or_the_kind_gets_wrong_fails_the_run(game, code, reason):
    game.extend_adapter(code)
    folder = game.new_run(finals_task())
    with pytest.raises(arena_run.RunFailed, match=reason):
        arena_run.execute(folder)
    assert "failed: " in (folder / "log.txt").read_text(encoding="utf-8")


def test_a_kind_cannot_go_on_past_a_failed_portion(game, played):
    game.extend_adapter("def stubborn(self, context):\n"
                        "    for first in (1000, 1010, 1020):\n"
                        "        try:\n"
                        "            context.play(['a', 'b'], first, 10)\n"
                        "        except Exception:\n"
                        "            pass\n"
                        "Finals.run = stubborn")
    with pytest.raises(arena_run.RunFailed, match="from 1010"):
        arena_run.execute(game.new_run(finals_task(failFrom=1015)))
    assert played == [(1000, 10), (1010, 10)]


def test_a_portion_asked_twice_is_played_once_and_counts_once(game, played):
    game.extend_adapter("def twice(self, context):\n"
                        "    one = context.play(['a', 'b'], 1000, 10)\n"
                        "    assert context.play(['a', 'b'], 1000, 10) == one and context.progress == 20 / 180\n"
                        "Finals.run = twice")
    arena_run.execute(game.new_run(finals_task()))
    assert played == [(1000, 10)]


def test_a_range_field_of_the_game_reaches_the_program(game):
    task = one_range(1000, 20)
    task["ranges"][0]["boost"] = 100.0
    task["ranges"][0]["others"] = "wild"
    folder = game.new_run(task)
    arena_run.execute(folder)
    line = journal_of(folder)[0]
    assert line["portion"]["fields"] == {"profile": "base", "boost": 100.0} and line["portion"]["others"] == "wild"
    assert line["cells"][0]["own"]["tally"]["mean"] > 100


def test_a_folder_without_a_run_is_not_executed(tmp_path):
    with pytest.raises(ArenaError, match="not a run"):
        arena_run.execute(tmp_path)
    assert list(tmp_path.iterdir()) == []


def test_a_run_records_where_its_task_came_from(game, tmp_path):
    info = arena_run.read_info(game.new_run(one_range(100, 50)))
    assert info["source"] == {"kind": "folder", "path": "lab/tasks/task.json", "entry": None}
    file = tmp_path / "elsewhere" / "idea.json"
    file.parent.mkdir()
    file.write_text(json.dumps(one_range(100, 50)), encoding="utf-8")
    for name, source in ((None, {"kind": "file", "path": file.as_posix(), "entry": None}),
                         ("an-entry", {"kind": "entry", "path": file.as_posix(), "entry": "an-entry"})):
        task = arena_tasks.read_task_file(game.catalog(), file, name)
        folder = arena_run.create(game.catalog(), task)
        info = arena_run.read_info(folder)
        assert info["source"] == source and info["name"] == task.name and folder.name.startswith(f"{task.name}-")
        assert info["task"] == task.data and info["fingerprint"] == task.fingerprint


def test_a_run_made_from_a_file_plays_without_the_file(game, tmp_path, played):
    file = tmp_path / "idea.json"
    file.write_text(json.dumps(one_range(100, 50)), encoding="utf-8")
    folder = arena_run.create(game.catalog(), arena_tasks.read_task_file(game.catalog(), file))
    file.unlink()
    arena_run.execute(folder)
    assert played and (folder / "report.md").is_file()


def git(folder, *arguments) -> None:
    subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@example.com", "-C", str(folder), *arguments], check=True, capture_output=True)


@pytest.fixture
def repository(tmp_path):
    """A git checkout with a tracked file and one commit; the file `repository / "tracked.txt"`."""
    if shutil.which("git") is None:
        pytest.skip("no git")
    folder = tmp_path / "repository"
    folder.mkdir()
    git(folder, "init", "-q")
    (folder / "tracked.txt").write_text("one", encoding="utf-8")
    git(folder, "add", "tracked.txt")
    git(folder, "commit", "-q", "-m", "one")
    return folder


def head_of(folder) -> str:
    return subprocess.run(["git", "-C", str(folder), "rev-parse", "HEAD"], check=True, capture_output=True, text=True).stdout.strip()


def test_the_commits_of_a_run_are_those_of_its_two_checkouts(repository, tmp_path):
    engine = tmp_path / "engine"
    engine.mkdir()
    git(engine, "init", "-q")
    (engine / "e.txt").write_text("e", encoding="utf-8")
    git(engine, "add", "e.txt")
    git(engine, "commit", "-q", "-m", "e")
    clean = {"root": head_of(repository), "engine": head_of(engine), "dirty": False}
    assert arena_run.commit_of(repository, engine) == clean
    (repository / "untracked.txt").write_text("x", encoding="utf-8")
    assert arena_run.commit_of(repository, engine) == clean  # a file git does not know changes no commit
    (repository / "tracked.txt").write_text("two", encoding="utf-8")
    assert arena_run.commit_of(repository, engine) == {**clean, "dirty": True}
    git(repository, "checkout", "tracked.txt")
    (engine / "e.txt").write_text("changed", encoding="utf-8")
    assert arena_run.commit_of(repository, engine) == {**clean, "dirty": True}


def test_what_git_does_not_answer_is_no_commit_and_no_failure(repository, tmp_path):
    plain = tmp_path / "plain"
    plain.mkdir()
    assert arena_run.commit_of(plain, plain) == {"root": None, "engine": None, "dirty": None}
    assert arena_run.commit_of(tmp_path / "nobody", tmp_path / "nobody") == {"root": None, "engine": None, "dirty": None}
    assert arena_run.commit_of(plain, repository) == {"root": None, "engine": head_of(repository), "dirty": None}
    assert arena_run.commit_of(repository, plain) == {"root": head_of(repository), "engine": None, "dirty": False}

    def raises(error):
        def run(*arguments, **keywords):
            raise error

        return run

    for error in (FileNotFoundError("git"), PermissionError("git"), subprocess.TimeoutExpired("git", 5)):
        assert arena_run.commit_of(repository, repository, raises(error)) == {"root": None, "engine": None, "dirty": None}
    seen = []

    def records(argv, **keywords):
        seen.append(keywords)
        return subprocess.CompletedProcess(argv, 1, "", "")

    arena_run.commit_of(repository, repository, records)
    assert seen and all(keywords["timeout"] > 0 and keywords["stdin"] == subprocess.DEVNULL for keywords in seen)


def test_a_run_holds_the_commits_it_was_made_at(game, repository, monkeypatch):
    assert arena_run.read_info(game.new_run(one_range(100, 50)))["commit"] == {"root": None, "engine": None, "dirty": None}
    monkeypatch.setattr(arena_run, "ENGINE_DIR", repository)
    (repository / "tracked.txt").write_text("changed", encoding="utf-8")
    info = arena_run.read_info(game.new_run(one_range(100, 50)))
    assert info["commit"] == {"root": None, "engine": head_of(repository), "dirty": None}


def test_a_run_of_before_the_source_and_the_commit_still_reads_and_plays(game, played):
    folder = game.new_run(one_range(100, 50))
    info = arena_run.read_info(folder)
    del info["source"], info["commit"]
    (folder / arena_run.RUN_FILE).write_text(json.dumps(info), encoding="utf-8")
    assert "source" not in arena_run.read_info(folder)
    arena_run.execute(folder)
    assert played
