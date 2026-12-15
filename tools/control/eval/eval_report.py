"""The comparison of a run of the MCP eval with its baseline, and the text of the report. Pure functions over the record of `eval_baseline.py`.

An agent is noisy and a run is one sample (or `--repeat` of them), so a count is called better or worse only when it moved by more than
a threshold in percent; a scenario that passed and now fails is `broken` whatever the counts say. A baseline scenario that this run did
not select is left out of the comparison; one that no scenario file has any more is `removed`.
"""

from dataclasses import dataclass, field
from typing import Any

DEFAULT_THRESHOLD_PERCENT = 25.0
COUNT_METRICS = ("calls", "answerBytes", "turns")  # lower is better for each
FIXED, BROKEN, SAME, NEW, REMOVED = "fixed", "broken", "same", "new", "removed"
BETTER, WORSE = "better", "worse"
OVER_BUDGET = "OVER"
NOTHING = "-"
PASS_RATE_DIGITS = 2


@dataclass
class MetricChange:
    old: float
    new: float
    delta: float
    percent: float | None  # None when the baseline value is 0: a percent of nothing
    verdict: str  # better, worse or same


@dataclass
class ScenarioChange:
    id: str
    status: str
    metrics: dict[str, MetricChange] = field(default_factory=dict)


@dataclass
class TotalChange:
    compared: int  # scenarios in both the run and the baseline
    passesOld: float
    passesNew: float
    metrics: dict[str, MetricChange] = field(default_factory=dict)


@dataclass
class Comparison:
    scenarios: dict[str, ScenarioChange] = field(default_factory=dict)
    total: TotalChange = field(default_factory=lambda: TotalChange(0, 0.0, 0.0))
    regressions: list[str] = field(default_factory=list)  # what makes the run a regression, one line each

    @property
    def regressed(self) -> bool:
        return bool(self.regressions)


def pass_rate(entry: dict[str, Any]) -> float:
    return entry["passes"] / entry["runs"] if entry.get("runs") else 0.0


def compare(
    record: dict[str, Any], baseline: dict[str, Any], threshold_percent: float = DEFAULT_THRESHOLD_PERCENT, known_ids: set[str] | None = None
) -> Comparison:
    """`known_ids` are every scenario the files have: a baseline scenario outside the run but inside them was not selected; outside them it is `removed`."""
    comparison = Comparison()
    current, previous = record["scenarios"], baseline["scenarios"]
    for scenario_id, entry in current.items():
        if scenario_id not in previous:
            comparison.scenarios[scenario_id] = ScenarioChange(scenario_id, NEW)
            continue
        old = previous[scenario_id]
        comparison.scenarios[scenario_id] = ScenarioChange(
            scenario_id, _status(pass_rate(old), pass_rate(entry)), _metric_changes(old, entry, threshold_percent)
        )
    for scenario_id in previous:
        if scenario_id not in current and known_ids is not None and scenario_id not in known_ids:
            comparison.scenarios[scenario_id] = ScenarioChange(scenario_id, REMOVED)
    common = [scenario_id for scenario_id in current if scenario_id in previous]
    comparison.total = _total(current, previous, common, threshold_percent)
    for change in comparison.scenarios.values():
        if change.status == BROKEN:
            comparison.regressions.append(f"{change.id} passed in the baseline and does not now")
    if comparison.total.passesNew < comparison.total.passesOld:
        comparison.regressions.append(
            f"fewer scenarios pass: {_rate(comparison.total.passesNew)} of {comparison.total.compared} against {_rate(comparison.total.passesOld)}"
        )
    return comparison


def _status(old_rate: float, new_rate: float) -> str:
    if new_rate > old_rate:
        return FIXED
    return BROKEN if new_rate < old_rate else SAME


def _metric_changes(old: dict[str, Any], new: dict[str, Any], threshold_percent: float) -> dict[str, MetricChange]:
    return {name: metric_change(old[name], new[name], threshold_percent) for name in COUNT_METRICS}


def metric_change(old: float, new: float, threshold_percent: float) -> MetricChange:
    delta = new - old
    percent = delta / old * 100.0 if old else None
    verdict = SAME
    if percent is not None and abs(percent) >= threshold_percent:
        verdict = WORSE if delta > 0 else BETTER
    return MetricChange(old, new, delta, percent, verdict)


def _total(current: dict[str, Any], previous: dict[str, Any], common: list[str], threshold_percent: float) -> TotalChange:
    total = TotalChange(
        compared=len(common),
        passesOld=round(sum(pass_rate(previous[i]) for i in common), PASS_RATE_DIGITS),
        passesNew=round(sum(pass_rate(current[i]) for i in common), PASS_RATE_DIGITS),
    )
    for name in COUNT_METRICS:
        total.metrics[name] = metric_change(sum(previous[i][name] for i in common), sum(current[i][name] for i in common), threshold_percent)
    return total


def over_budget(entry: dict[str, Any]) -> bool:
    return entry["calls"] > entry["budget"]


def format_report(record: dict[str, Any], comparison: Comparison | None, results: dict[str, list[Any]], baseline_name: str, baseline_note: str = "") -> str:
    """The text of a run. `results` are the runs of each scenario (anything with `failures`, `error`, `editorProblems`): the record keeps numbers, not the failing checks."""
    scenarios = record["scenarios"]
    lines = [f"model {record['model']}, commit {record['commit']}, baseline {baseline_name}{baseline_note}", ""]
    width = max([len("scenario"), *(len(scenario_id) for scenario_id in scenarios)])
    lines.append(f"{'scenario':<{width}}  {'passed':>6}  {'calls':>9}  {'failed':>6}  {'answer B':>9}  {'turns':>5}  {'cost $':>7}  change")
    for scenario_id, entry in scenarios.items():
        change = comparison.scenarios.get(scenario_id) if comparison else None
        lines.append(_row(scenario_id, entry, change, width))
    if comparison:
        for change in comparison.scenarios.values():
            if change.status == REMOVED:
                lines.append(f"{change.id:<{width}}  REMOVED (in the baseline, in no scenario file)")
    lines += ["", *_totals(scenarios, comparison), f"tools/list: {record['toolsListBytes']} bytes"]
    could_not = [f"  {scenario_id}: {text}" for scenario_id, entry in scenarios.items() for text in entry["couldNot"]]
    if could_not:
        lines += ["", "the agent said it could not:", *could_not]
    problems = _problems(results)
    if problems:
        lines += ["", *problems]
    if comparison:
        lines += ["", *(f"REGRESSION: {text}" for text in comparison.regressions)] if comparison.regressed else ["", "no regression against the baseline"]
    return "\n".join(lines)


def _row(scenario_id: str, entry: dict[str, Any], change: ScenarioChange | None, width: int) -> str:
    passed = "yes" if entry["passes"] == entry["runs"] else "NO" if entry["passes"] == 0 else f"{entry['passes']}/{entry['runs']}"
    over = f" {OVER_BUDGET}" if over_budget(entry) else ""
    cost = f"{entry['costUsd']:.4f}" if entry["costUsd"] is not None else NOTHING
    calls = f"{_number(entry['calls'])}/{entry['budget']}{over}"
    return (
        f"{scenario_id:<{width}}  {passed:>6}  {calls:>9}  {_number(entry['failedCalls']):>6}  {_number(entry['answerBytes']):>9}  "
        f"{_number(entry['turns']):>5}  {cost:>7}  {_change_text(change)}"
    )


def _change_text(change: ScenarioChange | None) -> str:
    if change is None:
        return NOTHING
    parts = [change.status.upper()] if change.status != SAME else []
    for name, metric in change.metrics.items():
        if metric.verdict != SAME:
            parts.append(f"{name} {_signed(metric)} {metric.verdict}")
    return ", ".join(parts) or NOTHING


def _totals(scenarios: dict[str, Any], comparison: Comparison | None) -> list[str]:
    lines = []
    groups = sorted({entry["group"] for entry in scenarios.values()})
    for group in [*groups, None]:
        chosen = [entry for entry in scenarios.values() if group is None or entry["group"] == group]
        passes = sum(pass_rate(entry) for entry in chosen)
        sums = {name: sum(entry[name] for entry in chosen) for name in ("calls", "failedCalls", *COUNT_METRICS[1:])}
        costs = [entry["costUsd"] for entry in chosen if entry["costUsd"] is not None]
        cost = f", cost ${sum(costs):.4f}" if costs else ""
        lines.append(
            f"{group or 'total':<14} passed {_rate(passes)}/{len(chosen)}, calls {_number(sums['calls'])}, failed calls {_number(sums['failedCalls'])}, "
            f"answer {_number(sums['answerBytes'])} B, turns {_number(sums['turns'])}{cost}"
        )
    if comparison and comparison.total.compared:
        total = comparison.total
        moves = ", ".join(f"{name} {_signed(metric)} {metric.verdict}" for name, metric in total.metrics.items() if metric.verdict != SAME)
        lines.append(f"against the baseline, over the {total.compared} scenarios in both: passed {_rate(total.passesNew)} (was {_rate(total.passesOld)}){', ' + moves if moves else ''}")
    return lines


def _problems(results: dict[str, list[Any]]) -> list[str]:
    lines: list[str] = []
    for scenario_id, runs in results.items():
        for number, run in enumerate(runs, 1):
            label = scenario_id if len(runs) == 1 else f"{scenario_id} (run {number})"
            if run.error:
                lines.append(f"ERROR {label}: {run.error.splitlines()[0] if run.error else ''}")
            elif not run.passed:
                lines += [f"FAILED {label}: {failure}" for failure in run.failures] or [f"FAILED {label}"]
    return lines


def _signed(metric: MetricChange) -> str:
    return f"{metric.delta:+.0f}" if metric.percent is None else f"{metric.percent:+.0f}%"


def _number(value: float) -> str:
    return f"{value:.0f}" if float(value).is_integer() else f"{value:.1f}"


def _rate(value: float) -> str:
    return f"{value:g}"
