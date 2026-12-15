"""The comparison with a baseline and the report text of the eval: eval_report.py, pure functions over records."""

from types import SimpleNamespace

import pytest

import eval_report
from eval_report import BETTER, BROKEN, FIXED, NEW, REMOVED, SAME, WORSE


def entry(passes: int = 1, runs: int = 1, calls: int = 4, answer: int = 1000, turns: int = 5, group: str = "scenes-ui", budget: int = 8, could_not=None, cost=0.01) -> dict:
    return {
        "group": group, "commit": "abc", "passed": passes == runs, "passes": passes, "runs": runs, "budget": budget,
        "calls": calls, "failedCalls": 0, "answerBytes": answer, "turns": turns, "costUsd": cost, "couldNot": could_not or [],
    }


def record(**scenarios: dict) -> dict:
    return {"model": "haiku", "commit": "abc", "date": "2026-12-15", "toolsListBytes": 9000, "scenarios": scenarios}


def test_a_scenario_that_failed_and_now_passes_is_fixed_and_the_reverse_is_a_regression():
    baseline = record(a=entry(passes=0), b=entry(passes=1))
    comparison = eval_report.compare(record(a=entry(passes=1), b=entry(passes=0)), baseline)
    assert comparison.scenarios["a"].status == FIXED
    assert comparison.scenarios["b"].status == BROKEN
    assert comparison.regressed and any("b passed in the baseline" in text for text in comparison.regressions)


def test_a_change_under_the_threshold_is_noise_and_one_over_it_is_better_or_worse():
    baseline = record(a=entry(calls=10, answer=1000, turns=10))
    comparison = eval_report.compare(record(a=entry(calls=12, answer=1300, turns=5)), baseline, threshold_percent=25.0)
    metrics = comparison.scenarios["a"].metrics
    assert metrics["calls"].verdict == SAME and metrics["calls"].delta == 2 and metrics["calls"].percent == pytest.approx(20.0)
    assert metrics["answerBytes"].verdict == WORSE
    assert metrics["turns"].verdict == BETTER and metrics["turns"].percent == pytest.approx(-50.0)
    assert not comparison.regressed  # worse counts are shown, never a verdict


def test_the_threshold_is_the_callers():
    baseline = record(a=entry(calls=10))
    assert eval_report.compare(record(a=entry(calls=12)), baseline, threshold_percent=10.0).scenarios["a"].metrics["calls"].verdict == WORSE


def test_a_count_that_was_zero_has_no_percent_and_no_verdict():
    change = eval_report.compare(record(a=entry(calls=3)), record(a=entry(calls=0))).scenarios["a"].metrics["calls"]
    assert change.percent is None and change.verdict == SAME and change.delta == 3


def test_new_scenarios_and_removed_ones():
    comparison = eval_report.compare(record(a=entry(), c=entry()), record(a=entry(), b=entry()), known_ids={"a", "c"})
    assert comparison.scenarios["c"].status == NEW
    assert comparison.scenarios["b"].status == REMOVED
    assert not comparison.regressed


def test_a_baseline_scenario_that_exists_but_was_not_selected_is_left_alone():
    comparison = eval_report.compare(record(a=entry()), record(a=entry(), b=entry()), known_ids={"a", "b"})
    assert "b" not in comparison.scenarios and comparison.total.compared == 1


def test_the_total_counts_the_scenarios_in_both_and_a_lower_pass_count_is_a_regression():
    baseline = record(a=entry(passes=1), b=entry(passes=1), gone=entry(passes=1))
    comparison = eval_report.compare(record(a=entry(passes=1), b=entry(passes=0), c=entry(passes=1)), baseline, known_ids={"a", "b", "c"})
    assert comparison.total.compared == 2 and comparison.total.passesOld == 2 and comparison.total.passesNew == 1
    assert any("fewer scenarios pass" in text for text in comparison.regressions)


def test_repeats_compare_by_their_pass_rate():
    comparison = eval_report.compare(record(a=entry(passes=2, runs=3)), record(a=entry(passes=3, runs=3)))
    assert comparison.scenarios["a"].status == BROKEN


class Run(SimpleNamespace):
    pass


def test_the_report_has_a_row_per_scenario_the_totals_and_what_went_wrong():
    current = record(
        a=entry(calls=12, budget=8, could_not=["CANNOT: play the scene"]),
        b=entry(passes=0, group="assets", cost=None),
    )
    baseline = record(a=entry(calls=4), b=entry(passes=1, group="assets"))
    comparison = eval_report.compare(current, baseline)
    results = {"a": [Run(passed=True, failures=[], error=None)], "b": [Run(passed=False, failures=["scene_tree {}: expected /x to be 1"], error=None)]}
    text = eval_report.format_report(current, comparison, results, "mcp-eval-baseline-engine-haiku.md")
    lines = text.splitlines()
    row_a = next(line for line in lines if line.startswith("a "))
    assert "12/8 OVER" in row_a and "calls +200% worse" in row_a
    row_b = next(line for line in lines if line.startswith("b "))
    assert "NO" in row_b and "BROKEN" in row_b
    assert "tools/list: 9000 bytes" in text
    assert "a: CANNOT: play the scene" in text
    assert "FAILED b: scene_tree {}: expected /x to be 1" in text
    assert "REGRESSION: b passed in the baseline" in text
    assert any(line.startswith("assets") and "passed 0/1" in line for line in lines)
    assert any(line.startswith("total") for line in lines)
    assert text.isascii()


def test_a_run_without_a_comparison_says_so_and_an_error_is_named():
    current = record(a=entry())
    text = eval_report.format_report(current, None, {"a": [Run(passed=False, failures=[], error="the editor did not start\nlog")]}, "plan.md", " (none yet)")
    assert "baseline plan.md (none yet)" in text
    assert "ERROR a: the editor did not start" in text
    assert "regression" not in text.lower()
