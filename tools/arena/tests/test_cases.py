"""A kind that plays cases instead of seeds: a case per portion, no register, the same end after an interruption. The kind
is one a game adds to the invented adapter."""

import json

import pytest

import arena_api
import arena_host
import arena_run
import arena_tasks
from conftest import journal_of, results_of
from test_run import StopsBefore

STEPS_KIND = '''
class Steps(arena_api.Kind):
    def fields(self):
        name = {"type": "string", "minLength": 1}
        return {"properties": {"crew": {"type": "array", "items": name}, "steps": {"type": "array", "items": {"type": "number"}},
                               "ranges": {"type": "array", "items": {"type": "object"}}},
                "required": ["crew", "steps"]}

    def ranges(self, task):
        return [arena_api.Range.of(declared) for declared in task.get("ranges", [])]

    def cases(self, task):
        return [arena_api.Case(f"step={step}", {"step": step}) for step in task["steps"]]

    def work(self, task, ranges):
        return len(task["crew"]) * len(task["steps"])

    def run(self, context):
        crew, cases = tuple(context.task["crew"]), context.cases()
        lines = [context.task["title"]]
        for number, case in enumerate(cases, 1):
            context.stage(case.name, number, len(cases))
            cells = context.play_case(crew, case)
            lines += [f"{case.name} {name} {entry.own['error'].mean}" for name, entry in zip(crew, cells)]
            context.report("\\n".join(lines) + "\\n")


Arena.kinds = lambda self: {"finals": Finals(), "steps": Steps()}
'''
STEPS = [0.8, 0.4, 0.2, 0.1, 0.05, 0.025, 0.0125, 0.00625]


@pytest.fixture
def game(game):
    game.extend_adapter(STEPS_KIND)
    return game


@pytest.fixture
def stepped(monkeypatch) -> list:
    """The step of every case the runner starts the program for, in this process."""
    started = []
    real = arena_host.run_portion

    def counted(argv, cwd, stop_requested):
        started.append(json.loads(argv[argv.index("--case") + 1])["step"])
        return real(argv, cwd, stop_requested)

    monkeypatch.setattr(arena_host, "run_portion", counted)
    return started


def steps_task(**changes) -> dict:
    task = {"title": "Steps of the invented game", "kind": "steps", "profile": "base", "crew": ["a", "b"], "steps": STEPS[:3]}
    task.update(changes)
    return task


def test_every_case_is_played_once_and_no_seed_is_claimed(game, stepped):
    folder = game.new_run(steps_task())
    context = arena_run.execute(folder)
    assert stepped == STEPS[:3]
    assert journal_of(folder)[0]["portion"] == {"participants": ["a", "b"], "case": {"name": "step=0.8", "params": {"step": 0.8}},
                                                "fields": {"profile": "base"}}
    assert journal_of(folder)[0]["cells"][1]["paired"] is None
    assert context.progress == 1.0 and context.remaining == 0 and context.unit == "case plays/s"
    assert not (folder.parent / "seeds.json").exists()
    assert "on the case 'step=0.4'" in (folder / "log.txt").read_text(encoding="utf-8")


def test_a_stopped_run_of_cases_goes_on_to_the_same_end(game, stepped):
    whole = game.new_run(steps_task())
    arena_run.execute(whole)
    stepped.clear()
    folder = game.new_run(steps_task())
    with pytest.raises(arena_run.Stopped):
        arena_run.execute(folder, StopsBefore(1))
    arena_run.execute(folder)
    assert stepped == STEPS[:3]
    assert results_of(folder) == results_of(whole)


def test_a_stop_during_a_replay_of_the_journal_ends_the_run_before_the_last_case(game, stepped, monkeypatch):
    folder = game.new_run(steps_task())
    arena_run.execute(folder)
    stepped.clear()
    monkeypatch.setattr(arena_run, "REPLAY_LOOK_SECONDS", 0)

    class StopsAtTheSecondLook(arena_run.Control):
        looks = 0

        def begin(self, context):
            self.context = context

        def replaying(self):
            self.looks += 1
            if self.looks == 2:
                raise arena_run.Stopped()

    control = StopsAtTheSecondLook()
    with pytest.raises(arena_run.Stopped):
        arena_run.execute(folder, control)
    assert control.context.current_stage["index"] == 2 and stepped == []


@pytest.mark.parametrize("scale, played", [(0.5, STEPS[::2]), (0.01, STEPS[:1])])
def test_a_rehearsal_plays_cases_spread_over_the_task(game, stepped, scale, played):
    context = arena_run.execute(game.new_run(steps_task(steps=STEPS), scale=scale))
    assert stepped == played
    # Not `progress`, which a finished run reports as whole whatever it counted.
    assert context.remaining == 0


@pytest.mark.parametrize("changes, said", [
    ({"steps": [0.5, 0.25, 0.5]}, "two cases are named 'step=0.5'"),
    ({"ranges": [{"name": "main", "first": 0, "seeds": 10}]}, "seed ranges or cases, not both"),
])
def test_cases_that_cannot_be_played_are_refused(game, changes, said):
    game.write_task("task", steps_task(**changes))
    assert any(said in line for line in arena_tasks.problems(game.catalog(), "task"))


def test_a_case_without_a_name_or_with_an_odd_param_is_refused(game):
    game.extend_adapter('Steps.cases = lambda self, task: [arena_api.Case("", {"step": None})]')
    game.write_task("task", steps_task())
    said = "; ".join(arena_tasks.problems(game.catalog(), "task"))
    assert "needs a name" in said and "'step' must be" in said


def test_a_list_of_seeds_that_cannot_be_read_blocks_no_task_of_cases(game):
    game.block["seedRanges"] = "data/seed_ranges.json"
    game.write_rules()
    (game.root / "data" / "seed_ranges.json").write_text("not a list", encoding="utf-8")
    folder = game.new_run(steps_task())
    assert arena_tasks.problems(game.catalog(), "task") == []
    arena_run.execute(folder)


def test_the_answer_of_a_case_is_values_only():
    cells = arena_api.case_cells([{"error": 0.5}, {}])
    cells.check(("a", "b"), case=True)
    with pytest.raises(arena_api.ArenaError, match="values only"):
        arena_api.Cells([arena_api.Entry({"error": arena_api.Cell(0.5, 0.1, 1)})]).check(("a",), case=True)
