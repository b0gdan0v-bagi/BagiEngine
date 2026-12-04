"""The kind `compare`: how a range is cut into portions, the verdict's rule and a whole run with its tables and report."""

import pytest

import arena_api
import arena_compare
import arena_project
import arena_run
from arena_api import ArenaError, Cell, Entry
from conftest import compare_task, journal_of, one_range, results_of


@pytest.mark.parametrize("seeds, size, counts", [
    (100, 50, [50, 50]),
    (100, 30, [30, 30, 30, 10]),
    (92, 30, [30, 30, 30, 2]),
    (91, 30, [30, 30, 31]),
    (31, 30, [31]),
    (20, 30, [20]),
    (2, 2, [2]),
    (7, 2, [2, 2, 3]),
])
def test_a_range_is_cut_into_portions_with_no_seed_left_alone(seeds, size, counts):
    parts = arena_compare.split(1000, seeds, size)
    assert [count for _, count in parts] == counts
    assert [first for first, _ in parts] == [1000 + sum(counts[:index]) for index in range(len(counts))]


@pytest.mark.parametrize("cells, players, counts", [
    (40, ["a", "b"], [20, 20, 11]),
    (13, ["a", "b", "c"], [4] * 12 + [3]),
    (2, ["a", "b", "c"], [2] * 24 + [3]),  # fewer cells than players: still seeds enough for an interval
])
def test_a_portion_of_a_run_is_participants_times_seeds(game, played, cells, players, counts):
    seeds = sum(counts)
    task = compare_task(players=players, portionCells=cells, ranges=[{"name": "only", "first": 1000, "seeds": seeds}], verdict=None)
    arena_run.execute(game.new_run(task))
    assert [count for _, count in played] == counts


def cells_of(**differences) -> dict:
    """The entries of one range by participant: the first, and `b` with the differences given as metric=(mean, half)."""
    return {"a": Entry({}), "b": Entry({}, {metric: Cell(mean, half, 100) for metric, (mean, half) in differences.items()})}


@pytest.mark.parametrize("condition, difference, holds", [
    ("above", (1.0, 0.5), True),
    ("above", (0.4, 0.5), False),
    ("above", (0.5, 0.5), False),  # the interval reaches 0
    ("above", (-1.0, 0.5), False),
    ("notBelow", (1.0, 0.5), True),
    ("notBelow", (-0.4, 0.5), True),
    ("notBelow", (-0.5, 0.5), True),  # the interval reaches 0
    ("notBelow", (-0.6, 0.5), False),
    ("notBelow", (0.0, 0.0), True),
    ("above", (0.0, 0.0), False),
])
def test_each_condition_looks_at_the_interval_of_the_difference(condition, difference, holds):
    verdict = arena_api.judge({"main": cells_of(tally=difference)}, {"player": "b", "metric": "tally", condition: ["main"]})
    assert verdict.passed is holds
    assert len(verdict.lines) == 1 and verdict.lines[0].startswith("main: tally of b, ")
    assert verdict.lines[0].endswith("holds" if holds else "fails")


@pytest.mark.parametrize("one, two, side, passed", [
    (1.0, 1.0, 0.0, True), (1.0, -1.0, 0.0, False), (-1.0, 1.0, 0.0, False), (1.0, 1.0, -1.0, False)])
def test_every_condition_of_a_rule_must_hold(one, two, side, passed):
    ranges = {"one": cells_of(tally=(one, 0.5)), "two": cells_of(tally=(two, 0.5)), "side": cells_of(tally=(side, 0.5))}
    verdict = arena_api.judge(ranges, {"player": "b", "metric": "tally", "above": ["one", "two"], "notBelow": ["side"]})
    assert verdict.passed is passed and len(verdict.lines) == 3


def test_a_kind_may_name_the_player_it_found():
    rule = {"metric": "tally", "above": ["main"]}
    assert arena_api.judge({"main": cells_of(tally=(1.0, 0.5))}, rule, player="b").passed
    with pytest.raises(ArenaError, match="needs a metric and a player"):
        arena_api.judge({"main": cells_of(tally=(1.0, 0.5))}, rule)


@pytest.mark.parametrize("cells, rule, reason", [
    (cells_of(tally=(1.0, 0.5)), {"above": ["gone"]}, "lack the range 'gone'"),
    (cells_of(tally=(1.0, 0.5)), {"player": "c", "above": ["main"]}, "lack the participant 'c'"),
    (cells_of(tally=(1.0, 0.5)), {"player": "a", "above": ["main"]}, "'a' is the first participant"),
    (cells_of(reach=(1.0, 0.5)), {"notBelow": ["main"]}, "lacks the difference of 'tally'"),
    ({"b": Entry({}, {"tally": Cell(0.0, 0.0, 0)})}, {"notBelow": ["main"]}, "lacks the difference of 'tally'"),
    ({"b": Entry({}, {"tally": Cell(float("nan"), 0.0, 5)})}, {"notBelow": ["main"]}, "lacks the difference of 'tally'"),
    (cells_of(tally=(1.0, 0.5)), {"above": []}, "would always pass"),
    (cells_of(tally=(1.0, 0.5)), {"metric": None, "above": ["main"]}, "needs a metric"),
])
def test_what_the_cells_lack_is_an_error_never_a_pass(cells, rule, reason):
    with pytest.raises(ArenaError, match=reason):
        arena_api.judge({"main": cells}, {"player": "b", "metric": "tally", **rule})


def task_of_two_verdict_ranges(**changes) -> dict:
    """`b` is stronger than `a` in the invented game and `c` is weaker."""
    ranges = [{"name": "main", "first": 1000, "seeds": 90, "others": "calm", "judged": True},
              {"name": "side", "first": 5000, "seeds": 41, "judged": True}]
    verdict = {"player": "b", "metric": "tally", "above": ["main"], "notBelow": ["side"]}
    return compare_task(**{"description": "Whether b is better.", "players": ["a", "b", "c"], "portionCells": 60, "ranges": ranges,
                           "verdict": verdict, **changes})


class Watches(arena_run.Control):
    """Keeps the tables and the report as they are before each portion, and stops before the portion number `stop`."""

    def __init__(self, stop: int | None = None):
        super().__init__()
        self.stop = stop
        self.seen = []

    def begin(self, context):
        self.context = context

    def before_portion(self):
        report = self.context.folder / "report.md"
        self.seen.append((self.context.current_tables, report.read_text(encoding="utf-8") if report.exists() else None))
        if len(self.seen) - 1 == self.stop:
            raise arena_run.Stopped()
        return 1


def test_a_run_of_compare_pools_its_portions_into_tables_a_verdict_and_a_report(game):
    folder = game.new_run(task_of_two_verdict_ranges())
    control = Watches()
    context = arena_run.execute(folder, control)
    lines = journal_of(folder)
    assert [(line["portion"]["first"], line["portion"]["seeds"], line["portion"]["others"]) for line in lines] == [
        (1000, 20, "calm"), (1020, 20, "calm"), (1040, 20, "calm"), (1060, 20, "calm"), (1080, 10, "calm"),
        (5000, 20, None), (5020, 21, None)]

    main, side = context.current_tables
    assert (main.title, side.title) == ("main", "side")
    assert main.columns == ["player", "reach", "reach vs a", "reach excludes 0", "tally", "tally vs a", "tally excludes 0"]
    assert [row[0] for row in main.rows] == ["a", "b", "c"]
    assert main.rows[0][2:4] == ["", ""]
    # The pooled difference of `b` over the 90 seeds, from the portions of the journal.
    cells = [(line["cells"][1]["paired"]["tally"], line["portion"]["seeds"]) for line in lines[:5]]
    mean = sum(cell["mean"] * seeds for cell, seeds in cells) / 90
    assert main.rows[1][5].startswith(f"{mean:+.6g} ± ") and main.rows[1][6] == "yes" and mean > 1
    assert main.rows[2][5].startswith("-") and main.rows[2][6] == "yes"

    report = (folder / "report.md").read_text(encoding="utf-8")
    assert report.startswith("# Two of the invented game\n\nWhether b is better.\n\n## Rule\n")
    assert "- `main`: above 0, the whole interval\n- `side`: not below 0" in report
    assert "## main: 90 of 90 seeds\n\nSeeds 1000 .. 1089, others: \"calm\", judged.\n\n| player |" in report
    assert "## side: 41 of 41 seeds" in report
    assert "## Verdict\n\n**passed**\n\n- main: tally of b, difference to the first +" in report
    assert "rehearsal" not in report

    # The report grows: a verdict only when every range is complete.
    assert control.seen[0] == ([], None)
    tables, midway = control.seen[2]
    assert [table.title for table in tables] == ["main"]
    assert "## main: 40 of 90 seeds" in midway and "## side: 0 of 41 seeds\n\nSeeds 5000 .. 5040, judged.\n" in midway
    assert all("## Verdict" not in report for _, report in control.seen[1:])
    assert context.current_stage == {"name": "side", "index": 2, "count": 2} and context.progress == 1.0


@pytest.mark.parametrize("portion", [0, 2, 5, 6])
def test_an_interrupted_compare_ends_with_the_same_report(game, played, portion):
    reference = game.new_run(task_of_two_verdict_ranges())
    arena_run.execute(reference)
    folder = game.new_run(task_of_two_verdict_ranges())
    played.clear()
    with pytest.raises(arena_run.Stopped):
        arena_run.execute(folder, Watches(stop=portion))
    arena_run.execute(folder)
    assert len(played) == len(set(played)) == 7
    assert results_of(folder) == results_of(reference)


def test_a_verdict_that_fails_says_which_condition(game):
    verdict = {"player": "c", "metric": "tally", "above": ["main"], "notBelow": ["side"]}
    folder = game.new_run(task_of_two_verdict_ranges(verdict=verdict))
    arena_run.execute(folder)
    report = (folder / "report.md").read_text(encoding="utf-8")
    assert "**not passed**" in report and report.count(": fails") == 2


def test_without_a_verdict_there_are_tables_only(game):
    folder = game.new_run(one_range(1000, 30))
    context = arena_run.execute(folder)
    report = (folder / "report.md").read_text(encoding="utf-8")
    assert "## only: 30 of 30 seeds" in report and "| player |" in report
    assert "## Rule" not in report and "## Verdict" not in report
    assert len(context.current_tables) == 1


def test_a_scaled_compare_reports_the_seeds_it_plays_and_that_it_decides_nothing(game):
    folder = game.new_run(task_of_two_verdict_ranges(), scale=0.1)
    arena_run.execute(folder)
    shift = arena_project.DEFAULT_SCALE_SHIFT
    report = (folder / "report.md").read_text(encoding="utf-8")
    assert "**A rehearsal at the scale 0.1:**" in report
    assert f"## main: 9 of 9 seeds\n\nSeeds {1000 + shift} .. {1008 + shift}" in report
    assert "## side: 4 of 4 seeds" in report and "## Verdict" in report


def test_a_metric_the_program_does_not_give_fails_at_the_first_portion(game, played):
    verdict = {"player": "b", "metric": "tallies", "above": ["main"]}
    with pytest.raises(arena_run.RunFailed, match="the program gives no 'tallies', only reach, tally"):
        arena_run.execute(game.new_run(task_of_two_verdict_ranges(verdict=verdict)))
    assert len(played) == 1


def test_text_of_a_task_cannot_break_the_report(game):
    task = compare_task(title="One\ntwo | ü", players=["a|x", "b"], verdict=None)
    folder = game.new_run(task)
    arena_run.execute(folder)
    report = (folder / "report.md").read_text(encoding="utf-8")
    assert report.startswith("# One two | ü\n")
    assert "| a\\|x |" in report and "b vs" not in report and "tally vs a\\|x" in report
