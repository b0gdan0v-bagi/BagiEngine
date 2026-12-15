"""The baseline record of the MCP eval and where it is kept.

Kept as `/perf` keeps its baseline (`tools/perf/perf_baseline.py`): one plan of the todo store without an entry, a fenced JSON record per
update, the newest record is the baseline and the older ones its history. The plan is per area and model, `mcp-eval-baseline-<area>-<model>.md`:
the numbers follow the model, not the machine. A record holds the medians of each scenario over its repeats, so a noisy agent is one number.
"""

import json
import statistics
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Any

PERF_DIR = Path(__file__).resolve().parents[2] / "perf"
sys.path.insert(0, str(PERF_DIR))

import perf  # noqa: E402  (commit_of: the commit name of a baseline is the one `/perf` writes)
import perf_baseline  # noqa: E402
from eval_scenarios import EvalScenario  # noqa: E402

ACTOR = "mcp-eval"  # who the store's journal names for a write
PLAN_PREFIX = "mcp-eval-baseline"
DEFAULT_AREA = "engine"
RULES_FILE = Path(".claude/rules/perf-project.md")


@dataclass
class ScenarioRuns:
    """One scenario and its runs (`--repeat` of them); `runs` hold `ScenarioResult`s."""

    item: EvalScenario
    runs: list[Any]


def plan_name(area: str, model: str) -> str:
    return f"{PLAN_PREFIX}-{area}-{_slug(model)}.md"


def _slug(text: str) -> str:
    return "".join(char if char.isalnum() or char in ".-" else "-" for char in text.lower()).strip("-") or "model"


def default_area(root: Path) -> str:
    """The todo area of the repository: the one its benchmark set names (the same token and the same plans), else `engine`."""
    try:
        match = perf.SET_RE.search((root / RULES_FILE).read_text(encoding="utf-8"))
        area = json.loads(match.group(1)).get("area") if match else None
    except (OSError, ValueError):
        area = None
    return area if isinstance(area, str) and area else DEFAULT_AREA


def commit_name(root: Path) -> str:
    return perf.commit_of(root)


def record(results: list[ScenarioRuns], model: str, commit: str, date: str, tools_list_bytes: int) -> dict[str, Any]:
    """The record of a run. A run that could not be carried out (`error`) says nothing about the agent and is left out; a scenario with no other run is left out whole."""
    scenarios: dict[str, Any] = {}
    for entry in results:
        runs = [run for run in entry.runs if not run.error]
        if runs:
            scenarios[entry.item.id] = _scenario_entry(entry.item, runs, commit)
    return {"date": date, "commit": commit, "model": model, "toolsListBytes": tools_list_bytes, "scenarios": scenarios, "totals": totals(scenarios)}


def _scenario_entry(item: EvalScenario, runs: list[Any], commit: str) -> dict[str, Any]:
    costs = [run.agent.costUsd for run in runs if run.agent and run.agent.costUsd is not None]
    could_not: list[str] = []
    for run in runs:
        for text in run.agent.couldNot if run.agent else []:
            if text not in could_not:
                could_not.append(text)
    passes = sum(1 for run in runs if run.passed)
    return {
        "group": item.group,
        "commit": commit,
        "passed": passes == len(runs),
        "passes": passes,
        "runs": len(runs),
        "budget": item.budget_calls,
        "calls": _median(run.journal.calls for run in runs),
        "failedCalls": _median(run.journal.failed for run in runs),
        "answerBytes": _median(run.agent.answerBytes if run.agent else 0 for run in runs),
        "turns": _median(run.agent.turns if run.agent else 0 for run in runs),
        "costUsd": round(statistics.median(costs), 6) if costs else None,
        "couldNot": could_not,
    }


def _median(values: Any) -> float:
    median = statistics.median(list(values))
    return int(median) if float(median).is_integer() else median


def totals(scenarios: dict[str, Any]) -> dict[str, Any]:
    costs = [entry["costUsd"] for entry in scenarios.values() if entry["costUsd"] is not None]
    return {
        "scenarios": len(scenarios),
        "passes": round(sum(entry["passes"] / entry["runs"] for entry in scenarios.values()), 2),
        "calls": sum(entry["calls"] for entry in scenarios.values()),
        "failedCalls": sum(entry["failedCalls"] for entry in scenarios.values()),
        "answerBytes": sum(entry["answerBytes"] for entry in scenarios.values()),
        "turns": sum(entry["turns"] for entry in scenarios.values()),
        "costUsd": round(sum(costs), 6) if costs else None,
        "pricedScenarios": len(costs),
    }


def merge_record(previous: dict[str, Any] | None, new: dict[str, Any]) -> dict[str, Any]:
    """A run of some scenarios updates those and keeps the others of the previous record, each with the commit it was measured on."""
    scenarios = dict(previous["scenarios"]) if previous else {}
    scenarios.update(new["scenarios"])
    return {**new, "scenarios": scenarios, "totals": totals(scenarios)}


def mean_cost(baseline: dict[str, Any] | None) -> float | None:
    """What one run of a scenario cost on average in the baseline; None without a baseline or without a price in it."""
    if not baseline:
        return None
    priced = baseline["totals"].get("pricedScenarios")
    cost = baseline["totals"].get("costUsd")
    return cost / priced if priced and cost is not None else None


def append_record(content: str | None, area: str, model: str, new: dict[str, Any]) -> str:
    """The plan text with `new` as its newest section (a new plan when `content` is None)."""
    if not content:
        content = (
            f"# MCP eval baseline: {area}, model {model}\n\n"
            "Written by `tools/control/eval/mcp_eval.py --update-baseline` on the owner's word. "
            "The newest record (the last section) is the baseline; the ones above it are its history.\n"
        )
    commits = sorted({entry["commit"] for entry in new["scenarios"].values()})
    heading = f"## {new['date']} {', '.join(commits)} ({model})"
    return f"{content.rstrip()}\n\n{heading}\n\n```json\n{json.dumps(new, indent=2, sort_keys=True)}\n```\n"


@dataclass
class Baseline:
    name: str
    content: str | None  # the plan's text, None when there is none yet
    record: dict[str, Any] | None
    local_file: Path | None = None
    env_file: str | None = None


def read_baseline(area: str, model: str, local_file: str | None, env_file: str | None) -> Baseline:
    """Raises `perf_baseline.StoreError` when the store cannot be read: an update must never take that for a plan that does not exist."""
    name = plan_name(area, model)
    if local_file:
        path = Path(local_file)
        content = path.read_text(encoding="utf-8") if path.is_file() else None
        return Baseline(name, content, _latest(content), path, env_file)
    content = perf_baseline.read_store(name, env_file)
    return Baseline(name, content, _latest(content), None, env_file)


def _latest(content: str | None) -> dict[str, Any] | None:
    try:
        return perf_baseline.latest_record(content) if content else None
    except ValueError as error:
        raise perf_baseline.StoreError(f"the baseline plan holds a record that is not JSON: {error}") from error


def require_area(area: str, env_file: str | None) -> None:
    perf_baseline.require_area(area, env_file)


def write_baseline(baseline: Baseline, area: str, model: str, new: dict[str, Any]) -> str:
    """Appends `new` (merged over the previous record) to the plan; returns the line to print."""
    updated = append_record(baseline.content, area, model, merge_record(baseline.record, new))
    if baseline.local_file:
        baseline.local_file.write_text(updated, encoding="utf-8")
        return f"baseline written to {baseline.local_file}"
    return f"baseline: {perf_baseline.write_store(baseline.name, updated, baseline.env_file, actor=ACTOR)}"
