"""The charts of a sweep's report: bars over one param, shaded tables over two, their limits and the refusals of `check`."""

import pytest

import arena_charts
import arena_run
import arena_tasks
from arena_api import Case, case_cells
from conftest import sweep_task


def report_of(game, **changes) -> str:
    folder = game.new_run(sweep_task(**{"reference": None, **changes}))
    arena_run.execute(folder)
    return (folder / "report.md").read_text(encoding="utf-8")


def charts_of(report: str) -> str:
    return report.split("## Charts\n", 1)[1].split("## Cases:", 1)[0]


def blocks_of(report: str) -> list[list[str]]:
    """The lines of every fenced block of bars."""
    return [block.strip("\n").splitlines() for block in report.split("```")[1::2]]


def bar_lengths(block: list[str]) -> list[int]:
    return [line.count("█") for line in block]


def test_one_axis_draws_bars_of_every_metric_over_it_with_its_numbers_ascending(sweeping):
    report = report_of(sweeping, grid={"step": [0.5, 0.25], "size": [16]})
    work, error = blocks_of(report)
    assert error == [f"0.25  a  {'█' * 8:<30}  0.0625",
                     f"0.25  b  {'█' * 6:<30}  0.053125",
                     f"0.5   a  {'█' * 30}  0.25",
                     f"0.5   b  {'█' * 26:<30}  0.2125"]
    assert bar_lengths(work) == [30, 30, 15, 15]
    assert "`error` over `step`. Bars from 0 to 0.25." in report
    assert report.index("arena.py rerun <run> <case>") < report.index("## Charts") < report.index("## Cases:")


def test_two_axes_draw_a_shaded_table_with_the_strongest_shade_on_the_highest_case(sweeping):
    report = report_of(sweeping, players=["a"], grid={"step": [0.5, 0.25], "stiffness": [1, 4]})
    assert "`error` of `a` over `stiffness` (columns) and `step` (rows). Shades from 0 to 1." in report
    assert ("| step \\ stiffness | 1 | 4 |\n| --- | --- | --- |\n"
            "| 0.25 | ░ 0.0625 | ▒ 0.25 |\n| 0.5 | ▒ 0.25 | █ 1 |\n") in charts_of(report)


def test_a_value_a_case_lacks_is_an_empty_cell_and_the_tables_of_a_metric_share_their_scale(sweeping):
    report = report_of(sweeping, grid={"step": [0.5, 0.25], "diverges": ["a", "none"]},
                       charts=[{"metric": "error", "x": "diverges", "y": "step"}])
    assert "| 0.5 |  | █ 0.25 |\n" in report and "| 0.5 | █ 0.2125 | █ 0.2125 |\n" in report
    assert report.count("Shades from 0 to 0.25.") == 2


def test_a_log_scale_has_no_bar_for_a_value_that_is_not_above_0(sweeping):
    report = report_of(sweeping, players=["a"], grid={"stiffness": [-1, 0, 1, 100]},
                       charts=[{"metric": "error", "x": "stiffness", "log": True}])
    (block,) = blocks_of(report)
    assert bar_lengths(block) == [0, 0, 1, 30]
    assert "Bars on a log scale from 1 to 100." in report


def test_a_param_that_is_not_drawn_makes_a_chart_per_value_and_where_keeps_one(sweeping):
    grid = {"step": [0.5, 0.25], "stiffness": [1, 2]}
    over_step = {"metric": "error", "x": "step"}
    report = report_of(sweeping, players=["a"], grid=grid, charts=[over_step])
    assert [block[-1].split()[-1] for block in blocks_of(report)] == ["0.25", "0.5"]
    assert "over `step`, `stiffness=1`." in report and "over `step`, `stiffness=2`." in report
    report = report_of(sweeping, players=["a"], grid=grid, charts=[{**over_step, "where": {"stiffness": 2}}])
    (block,) = blocks_of(report)
    assert [line.split()[-1] for line in block] == ["0.125", "0.5"] and "over `step`, `stiffness=2`." in report


def test_more_than_two_axes_and_named_cases_draw_only_what_is_declared(sweeping):
    report = report_of(sweeping, grid={"step": [0.5, 0.25], "stiffness": [1, 2], "size": [16, 32]})
    assert "Declare `charts` in the task." in report and not blocks_of(report)
    cases = [{"name": "coarse", "step": 0.5}, {"name": "fine", "step": 0.25}, {"name": "again", "step": 0.25}]
    assert "## Charts" not in report_of(sweeping, grid=None, cases=cases)
    report = report_of(sweeping, grid=None, cases=cases, charts=[{"metric": "work", "x": "step"}])
    assert "Cases left out, each in the place of an earlier one: 1." in report and len(blocks_of(report)[0]) == 4


def test_an_empty_list_draws_none_and_a_metric_no_case_has_is_said(sweeping):
    assert "## Charts" not in report_of(sweeping, charts=[])
    report = report_of(sweeping, charts=[{"metric": "wrok", "x": "step"}])
    assert "No chart of `wrok`: no case has it (the metrics: `work`, `error`)." in report


def done_of(grid: dict) -> list:
    """The cases of a grid of two lists, each with a value of its own for two participants."""
    (first, ys), (second, xs) = grid.items()
    return [(Case(f"{y},{x}", {first: y, second: x}), case_cells([{"error": y * 100 + x}, {"error": x}])) for y in ys for x in xs]


def test_a_chart_too_large_to_read_is_thinned_with_both_ends_kept_and_says_so():
    grid = {"step": list(range(30)), "size": list(range(14))}
    said = arena_charts.lines({"players": ["a", "b"], "grid": grid}, done_of(grid))
    tables = [line for line in said if line.startswith("| ")]
    assert len(tables) == 2 * (2 + 24)
    header = [cell.strip() for cell in tables[0].strip("|").split("|")]
    assert len(header) == 1 + 12 and header[1] == "0" and header[-1] == "13"
    assert tables[2].startswith("| 0 |") and tables[25].startswith("| 29 |")
    assert "12 of 14 values of `size` are shown. 24 of 30 values of `step` are shown." in said[0]

    grid = {"stiffness": [1], "step": list(range(40))}
    said = arena_charts.lines({"players": ["a", "b"], "grid": grid}, done_of(grid))
    block = said[said.index("```") + 1:]
    block = block[:block.index("```")]
    assert len(block) == 2 * 24 and block[0].split()[0] == "0" and block[-1].split()[0] == "39"
    assert "24 of 40 values of `step` are shown." in said[0]


def test_no_more_charts_than_the_report_holds_are_drawn():
    grid = {"size": list(range(10)), "step": [1, 2]}
    task = {"players": ["a", "b"], "grid": grid, "charts": [{"metric": "error", "x": "step"}]}
    said = arena_charts.lines(task, done_of(grid))
    assert said[0] == "Charts not drawn: 2, the report holds at most 8." and said.count("```") == 2 * 8


@pytest.mark.parametrize("chart, said", [
    ({"metric": "error"}, "charts[0]"),
    ({"metric": "error", "x": "step", "colour": "red"}, "colour"),
    ({"metric": "error", "x": "dt"}, "charts[0].x: 'dt' is no param of the cases"),
    ({"metric": "error", "x": "step", "y": "dt"}, "charts[0].y: 'dt' is no param of the cases"),
    ({"metric": "error", "x": "step", "where": {"dt": 1}}, "charts[0].where: 'dt' is no param of the cases"),
    ({"metric": "error", "x": "step", "y": "step"}, "charts[0]: 'x' and 'y' are the same param"),
    ({"metric": "error", "x": "step", "where": {"size": [16]}}, "charts[0].where.size: must be a string, a number or a boolean"),
])
def test_a_chart_that_cannot_be_drawn_is_refused(sweeping, chart, said):
    sweeping.write_task("task", sweep_task(charts=[chart]))
    assert any(said in line for line in arena_tasks.problems(sweeping.catalog(), "task"))


def test_a_chart_may_name_a_param_any_of_the_named_cases_has(sweeping):
    cases = [{"name": "one", "step": 0.5}, {"name": "two", "stiffness": 2}]
    sweeping.write_task("task", sweep_task(grid=None, cases=cases, charts=[{"metric": "error", "x": "step", "y": "stiffness"}]))
    assert arena_tasks.problems(sweeping.catalog(), "task") == []
    report = report_of(sweeping, grid=None, cases=cases, charts=[{"metric": "error", "x": "step", "y": "stiffness"}])
    assert "No chart of `error` over `step`: no case to draw." in report
