"""The record of a run, the baseline plan and its store: eval_baseline.py (the store is faked, nothing leaves the process)."""

import json

import pytest

import eval_agent
import eval_baseline
import eval_journal
import eval_runner
import perf_baseline
from eval_scenarios import Call, Check, EvalScenario


def scenario(identifier: str = "a", group: str = "scenes-ui", budget: int = 6) -> EvalScenario:
    return EvalScenario(id=identifier, group=group, title="t", prompt="p", checks=[Check("status", {"equal": {"x": 1}})], solution=[Call("status")], budget_calls=budget)


def result(passed: bool = True, calls: int = 3, failed: int = 0, answer: int = 100, turns: int = 4, cost: float | None = 0.02, could_not=(), error=None) -> eval_runner.ScenarioResult:
    run = eval_agent.AgentRun(turns=turns, answerBytes=answer, costUsd=cost, couldNot=list(could_not))
    return eval_runner.ScenarioResult("a", passed=passed, journal=eval_journal.JournalSummary(calls=calls, failed=failed), agent=run, error=error)


def test_a_record_holds_the_medians_of_the_repeats_and_the_pass_count():
    runs = [result(True, calls=2, answer=100), result(False, calls=9, answer=500, could_not=["CANNOT: play"]), result(True, calls=4, answer=300, could_not=["CANNOT: play"])]
    record = eval_baseline.record([eval_baseline.ScenarioRuns(scenario(), runs)], "haiku", "abc123", "2026-12-15", 9000)
    entry = record["scenarios"]["a"]
    assert (entry["passes"], entry["runs"], entry["passed"]) == (2, 3, False)
    assert (entry["calls"], entry["answerBytes"]) == (4, 300)
    assert entry["couldNot"] == ["CANNOT: play"] and entry["budget"] == 6 and entry["commit"] == "abc123" and entry["group"] == "scenes-ui"
    assert record["toolsListBytes"] == 9000 and record["model"] == "haiku"
    assert record["totals"]["scenarios"] == 1 and record["totals"]["passes"] == pytest.approx(0.67)


def test_a_run_that_could_not_be_carried_out_is_left_out_of_the_numbers():
    entries = [
        eval_baseline.ScenarioRuns(scenario("a"), [result(True, calls=2), result(False, calls=0, error="the editor did not start")]),
        eval_baseline.ScenarioRuns(scenario("b"), [result(False, error="the editor did not start")]),
    ]
    record = eval_baseline.record(entries, "haiku", "abc", "2026-12-15", 0)
    assert list(record["scenarios"]) == ["a"] and record["scenarios"]["a"]["runs"] == 1 and record["scenarios"]["a"]["calls"] == 2


def test_a_cost_is_none_when_the_stream_gave_none():
    record = eval_baseline.record([eval_baseline.ScenarioRuns(scenario(), [result(cost=None)])], "haiku", "abc", "2026-12-15", 0)
    assert record["scenarios"]["a"]["costUsd"] is None and record["totals"]["costUsd"] is None
    assert eval_baseline.mean_cost(record) is None


def test_the_mean_cost_is_per_priced_scenario():
    entries = [eval_baseline.ScenarioRuns(scenario("a"), [result(cost=0.02)]), eval_baseline.ScenarioRuns(scenario("b"), [result(cost=0.04)]), eval_baseline.ScenarioRuns(scenario("c"), [result(cost=None)])]
    record = eval_baseline.record(entries, "haiku", "abc", "2026-12-15", 0)
    assert eval_baseline.mean_cost(record) == pytest.approx(0.03)
    assert eval_baseline.mean_cost(None) is None


def test_the_plan_is_named_by_area_and_model():
    assert eval_baseline.plan_name("engine", "haiku") == "mcp-eval-baseline-engine-haiku.md"
    assert eval_baseline.plan_name("engine", "Claude Sonnet/4.5") == "mcp-eval-baseline-engine-claude-sonnet-4.5.md"


def test_an_update_of_some_scenarios_keeps_the_others_of_the_previous_record():
    first = eval_baseline.record([eval_baseline.ScenarioRuns(scenario("a"), [result()]), eval_baseline.ScenarioRuns(scenario("b"), [result()])], "haiku", "old", "2026-12-01", 8000)
    second = eval_baseline.record([eval_baseline.ScenarioRuns(scenario("b"), [result(calls=7)])], "haiku", "new", "2026-12-15", 9000)
    merged = eval_baseline.merge_record(first, second)
    assert set(merged["scenarios"]) == {"a", "b"}
    assert merged["scenarios"]["a"]["commit"] == "old" and merged["scenarios"]["b"]["commit"] == "new" and merged["scenarios"]["b"]["calls"] == 7
    assert merged["totals"]["scenarios"] == 2 and merged["toolsListBytes"] == 9000


def test_the_plan_keeps_its_history_and_the_last_record_is_the_baseline():
    one = eval_baseline.record([eval_baseline.ScenarioRuns(scenario(), [result(calls=3)])], "haiku", "c1", "2026-12-01", 1)
    two = eval_baseline.record([eval_baseline.ScenarioRuns(scenario(), [result(calls=5)])], "haiku", "c2", "2026-12-15", 1)
    text = eval_baseline.append_record(eval_baseline.append_record(None, "engine", "haiku", one), "engine", "haiku", two)
    assert text.count("```json") == 2 and text.startswith("# MCP eval baseline: engine, model haiku")
    assert perf_baseline.latest_record(text)["scenarios"]["a"]["calls"] == 5
    assert json.loads(text.split("```json\n")[1].split("\n```")[0])["scenarios"]["a"]["calls"] == 3


def test_the_area_comes_from_the_benchmark_set_of_the_repository_else_engine(tmp_path):
    assert eval_baseline.default_area(tmp_path) == "engine"
    rules = tmp_path / ".claude" / "rules"
    rules.mkdir(parents=True)
    (rules / "perf-project.md").write_text('# Perf\n\n## Benchmark set\n\n```json\n{"area": "match3", "benchmarks": []}\n```\n', encoding="utf-8")
    assert eval_baseline.default_area(tmp_path) == "match3"


def test_a_local_file_is_read_and_appended_to(tmp_path):
    path = tmp_path / "local.md"
    baseline = eval_baseline.read_baseline("engine", "haiku", str(path), None)
    assert baseline.content is None and baseline.record is None
    new = eval_baseline.record([eval_baseline.ScenarioRuns(scenario(), [result()])], "haiku", "c1", "2026-12-15", 1)
    assert "baseline written to" in eval_baseline.write_baseline(baseline, "engine", "haiku", new)
    again = eval_baseline.read_baseline("engine", "haiku", str(path), None)
    assert again.record["scenarios"]["a"]["calls"] == 3


def test_the_store_is_written_as_the_eval_and_never_as_perf(monkeypatch):
    calls = []
    monkeypatch.setattr(perf_baseline, "read_store", lambda name, env_file=None: None)
    monkeypatch.setattr(perf_baseline, "write_store", lambda name, content, env_file=None, actor="perf", kind="owner": calls.append((name, actor, env_file)) or "written")
    baseline = eval_baseline.read_baseline("engine", "haiku", None, "x.env")
    new = eval_baseline.record([eval_baseline.ScenarioRuns(scenario(), [result()])], "haiku", "c1", "2026-12-15", 1)
    assert eval_baseline.write_baseline(baseline, "engine", "haiku", new) == "baseline: written"
    assert calls == [("mcp-eval-baseline-engine-haiku.md", "mcp-eval", "x.env")]


def test_a_store_that_cannot_be_read_is_an_error_never_an_absent_plan(monkeypatch):
    def down(name, env_file=None):
        raise perf_baseline.StoreError("the todo service does not answer")

    monkeypatch.setattr(perf_baseline, "read_store", down)
    with pytest.raises(perf_baseline.StoreError):
        eval_baseline.read_baseline("engine", "haiku", None, None)
