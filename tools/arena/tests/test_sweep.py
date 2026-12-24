"""The kind `sweep`: the cases a grid makes, the table with its differences to the reference, the refusals of `check` and that
an adapter has the kind only when it says so."""

import json

import pytest

import arena_host
import arena_project
import arena_run
import arena_schema
import arena_tasks
from arena_api import ArenaError
from conftest import results_of, sweep_task
from test_run import StopsBefore


def test_a_grid_is_the_product_of_its_axes_with_the_last_one_fastest(sweeping):
    grid = {"step": [0.5, "fine"], "size": {"from": 16, "to": 64, "count": 4}, "fast": [True],
            "bias": {"from": 0, "to": 0.3, "count": 4}}
    sweeping.write_task("task", sweep_task(grid=grid))
    cases = arena_tasks.load_task(sweeping.catalog(), "task").cases
    assert len(cases) == 32
    assert cases[0].name == "step=0.5,size=16,fast=true,bias=0.0"
    assert [case.params["bias"] for case in cases[:5]] == [0.0, 0.1, 0.2, 0.3, 0.0]
    assert [case.params["size"] for case in cases[:16:4]] == [16, 32, 48, 64]
    assert all(type(case.params["size"]) is int for case in cases)
    assert cases[16].params["step"] == "fine"


def test_a_range_keeps_its_ends_as_written(sweeping):
    grid = {"size": {"from": 0, "to": 1234567890123, "count": 2}, "step": {"from": 0.1234567890123456, "to": 1, "count": 3}}
    sweeping.write_task("task", sweep_task(grid=grid))
    cases = arena_tasks.load_task(sweeping.catalog(), "task").cases
    assert [case.params["size"] for case in cases[::3]] == [0, 1234567890123]
    assert [case.params["step"] for case in cases[:3]] == [0.1234567890123456, 0.561728394506, 1.0]


def test_a_sweep_has_a_row_per_case_and_participant_with_the_difference_to_the_reference(sweeping):
    folder = sweeping.new_run(sweep_task())
    context = arena_run.execute(folder)
    (table,) = context.current_tables
    assert table.title == "cases"
    assert table.columns == ["case", "step", "size", "player", "work", "work vs a", "error", "error vs a"]
    assert [(row[0], row[3]) for row in table.rows[:3]] == [
        ("step=0.5,size=16", "a"), ("step=0.5,size=16", "b"), ("step=0.5,size=64", "a")]
    assert table.rows[0][4:] == [2.0, "", 0.25, ""]
    assert table.rows[1][4:] == [2.0, 0.0, 0.25 * 0.85, 0.25 * 0.85 - 0.25]
    report = (folder / "report.md").read_text(encoding="utf-8")
    assert "## Cases: 4 of 4" in report and "that of `a` on the same case" in report
    assert "| step=0.5,size=16 | 0.5 | 16 | b | 2 | 0 | 0.2125 | -0.0375 |" in report
    assert context.current_stage == {"name": "step=0.25,size=64", "index": 4, "count": 4}


def test_named_cases_may_differ_in_their_params_and_a_value_a_case_lacks_is_empty(sweeping):
    cases = [{"name": "coarse", "step": 0.5, "diverges": "b"}, {"name": "exact", "step": 0.25, "damped": True}]
    context = arena_run.execute(sweeping.new_run(sweep_task(grid=None, cases=cases)))
    (table,) = context.current_tables
    assert table.columns == ["case", "step", "diverges", "damped", "player", "work", "work vs a", "error", "error vs a"]
    assert table.rows[1] == ["coarse", 0.5, "b", "", "b", 2.0, 0.0, "", ""]
    assert table.rows[2][:5] == ["exact", 0.25, "", "true", "a"]


def test_without_a_reference_there_are_values_only(sweeping):
    folder = sweeping.new_run(sweep_task(players=["a"], reference=None), scale=0.5)
    context = arena_run.execute(folder)
    (table,) = context.current_tables
    assert table.columns == ["case", "step", "size", "player", "work", "error"]
    report = (folder / "report.md").read_text(encoding="utf-8")
    assert "**A rehearsal at the scale 0.5:**" in report and "## Cases: 2 of 2" in report and " vs " not in report


def test_an_interrupted_sweep_ends_with_the_report_of_a_whole_one(sweeping):
    whole = sweeping.new_run(sweep_task())
    arena_run.execute(whole)
    folder = sweeping.new_run(sweep_task())
    with pytest.raises(arena_run.Stopped):
        arena_run.execute(folder, StopsBefore(2))
    arena_run.execute(folder)
    assert results_of(folder) == results_of(whole)


def test_a_long_sweep_rebuilds_its_report_a_bounded_number_of_times_also_from_its_journal(sweeping, monkeypatch):
    answer = json.dumps({"participants": [{"own": {"error": 0.5}}, {"own": {"error": 0.25}}]}).encode("utf-8")
    monkeypatch.setattr(arena_host, "run_portion", lambda argv, cwd, stop_requested: arena_host.Finished(0, answer, b""))
    reports, real = [], arena_run.Context.report

    def counted(context, markdown):
        reports.append(markdown)
        real(context, markdown)

    monkeypatch.setattr(arena_run.Context, "report", counted)
    # No multiple of the step between two rebuilds, so the last case has one of its own.
    count = 2011
    folder = sweeping.new_run(sweep_task(grid={"step": {"from": 1, "to": 2, "count": count}}))
    for _ in ("played", "from the journal"):
        reports.clear()
        (table,) = arena_run.execute(folder).current_tables
        assert 1 < len(reports) < 200
        assert len(table.rows) == 2 * count and f"## Cases: {count} of {count}" in reports[-1]


@pytest.mark.parametrize("changes, said", [
    ({"cases": [{"name": "one"}]}, "give 'cases' or 'grid', one of the two"),
    ({"grid": None}, "give 'cases' or 'grid', one of the two"),
    ({"grid": {}}, "grid: needs at least one axis"),
    ({"grid": {"step": []}}, "grid.step: must be a list"),
    ({"grid": {"step": [[1]]}}, "grid.step: must be a list"),
    ({"grid": {"step": 0.5}}, "grid.step: must be a list"),
    ({"grid": {"step": {"from": 1, "to": 2}}}, "grid.step: must be a list"),
    ({"grid": {"step": {"from": 1, "to": "2", "count": 3}}}, "grid.step: must be a list"),
    ({"grid": {"step": {"from": 1, "to": 2, "count": 1}}}, "grid.step: must be a list"),
    ({"grid": {"step": {"from": 1, "to": 2, "count": 2.5}}}, "grid.step: must be a list"),
    ({"grid": {"step": {"from": 1, "to": 2, "count": 3, "log": True}}}, "grid.step: must be a list"),
    ({"grid": {"step": {"from": 1, "to": 1, "count": 2}}}, "two cases are named 'step=1'"),
    ({"grid": {"player": [1]}}, "'player' cannot be the name of a param"),
    ({"grid": {"step": {"from": 0, "to": 1, "count": 10**12}}}, "grid: 1000000000000 cases, at most 4096"),
    ({"grid": {"step": list(range(100)), "size": list(range(41))}}, "grid: 4100 cases, at most 4096"),
    ({"grid": None, "cases": [{"name": str(number)} for number in range(4097)]}, "cases: 4097 cases, at most 4096"),
    ({"grid": None, "cases": [{"step": 1}]}, "cases[0]: needs a 'name', a string"),
    ({"grid": None, "cases": [{"name": "one", "case": 1}]}, "cases[0]: 'case' cannot be the name of a param"),
    ({"grid": None, "cases": [{"name": "one"}, {"name": "one"}]}, "two cases are named 'one'"),
    ({"grid": None, "cases": [{"name": "one", "step": [1]}]}, "case 'one': 'step' must be"),
    ({"reference": "c"}, "reference: 'c' is not one of the players"),
    ({"players": ["a"]}, "reference: there is no other player"),
])
def test_a_sweep_that_cannot_be_played_is_refused(sweeping, changes, said):
    sweeping.write_task("task", sweep_task(**changes))
    assert any(said in line for line in arena_tasks.problems(sweeping.catalog(), "task"))


def test_without_the_attribute_sweep_is_no_kind_and_the_schema_is_as_before(game):
    before = game.catalog()
    game.write_task("task", sweep_task())
    assert any('there is no kind "sweep"' in line for line in arena_tasks.problems(before, "task"))
    game.extend_adapter("Arena.sweeps = True")
    after = game.catalog()
    others = {name: schema for name, schema in after.schemas.items() if name != arena_project.SWEEP_KIND}
    assert set(after.schemas) - set(others) == {arena_project.SWEEP_KIND}
    assert arena_schema.schema_text(others) == arena_schema.schema_text(before.schemas)
    assert arena_tasks.problems(after, "task") == []


def test_a_kind_of_the_game_may_be_named_sweep_only_without_the_engines(game):
    game.extend_adapter('Arena.kinds = lambda self: {"sweep": Finals()}')
    assert type(game.catalog().kinds["sweep"]).__name__ == "Finals"
    game.extend_adapter("Arena.sweeps = True")
    with pytest.raises(ArenaError, match="redefines the engine's kind 'sweep'"):
        game.catalog()


def test_sweeps_that_is_no_boolean_is_refused(game):
    game.extend_adapter('Arena.sweeps = "yes"')
    with pytest.raises(ArenaError, match="'sweeps' must be True or False"):
        game.catalog()
