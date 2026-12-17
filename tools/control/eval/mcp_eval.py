#!/usr/bin/env python3
"""Measures how well a model agent uses the editor's own MCP server. Standard library only; never run by ctest (a run costs model money).

    mcp_eval.py [--preset P [--game G] | --exe PATH] [--group a,b] [--only ids] [--model haiku] [--repeat N] [--yes]
                [--update-baseline] [--baseline-file F] [--json FILE]
    mcp_eval.py --validate ...     no model: the checks fail after `setup` and pass after `solution`
    mcp_eval.py --list             the scenarios

Per scenario one headless editor and an agent that sees only its MCP server (`eval_runner.py`); `--preset` picks the editor of each scenario's own
game, `--exe` or `--game` one for all. A run prints its price first and asks;
`--yes` goes on. Exit codes: 0 no regression, 3 a regression against the baseline, 1 a run that could not be carried out (also a
scenario `--validate` does not prove), 2 bad input, 77 skipped (no executable, no `claude`).
"""

import argparse
import datetime
import json
import shutil
import sys
import tempfile
from dataclasses import asdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import eval_agent  # noqa: E402
import eval_baseline  # noqa: E402
import eval_report  # noqa: E402
import eval_runner  # noqa: E402
import eval_scenarios  # noqa: E402
import perf_baseline  # noqa: E402
from game_process import preset_executable  # noqa: E402

EXIT_OK, EXIT_FAILED, EXIT_BAD_INPUT, EXIT_REGRESSION, EXIT_SKIPPED = 0, 1, 2, 3, 77
SKIP_PREFIX = "skip:"
DEFAULT_GAME = "BagiStress"
PROJECT_GAME = "BagiPlayer"  # the one game whose editor opens a project folder (`ProjectGame`) that the templates' bindings name
DEFAULT_BUDGET_USD = 0.50  # the cap of one scenario run (`--max-budget-usd` of the CLI); the price line is this times the runs
SCENARIO_FOLDER = Path(__file__).resolve().parent / "scenarios"
DEFAULT_SCRATCH = Path(tempfile.gettempdir()) / "bagi-mcp-eval"  # outside every git work tree: the folders hold the MCP token
YES_ANSWERS = ("y", "yes")


class InputError(Exception):
    """A bad argument or file: exit 2."""


def parse_arguments(argv: list[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--exe", help="the editor executable (a BagiStress, or a game, built with the editor)")
    parser.add_argument("--preset", help="the build preset whose executable is meant (with --game)")
    parser.add_argument("--game", help=f"the game of --preset for every scenario (default: per scenario, {DEFAULT_GAME}, {PROJECT_GAME} for a `project`, a `checkout`'s own game)")
    parser.add_argument("--scenarios", default=str(SCENARIO_FOLDER), help="the folder of the scenario files")
    parser.add_argument("--group", help="comma-separated groups (the file stems)")
    parser.add_argument("--only", help="comma-separated scenario ids")
    parser.add_argument("--model", default=eval_agent.DEFAULT_MODEL, help=f"the agent's model (default {eval_agent.DEFAULT_MODEL}; sonnet on request)")
    parser.add_argument("--agent-command", help="replaces the claude command; placeholders {prompt} {mcp_config} {model} {url}")
    parser.add_argument("--max-budget-usd", type=float, default=DEFAULT_BUDGET_USD, help="the cap of one scenario run, handed to the CLI")
    parser.add_argument("--repeat", type=int, default=1, help="runs per scenario; the numbers are medians, `passed` is passes/N")
    parser.add_argument("--threshold-percent", type=float, default=eval_report.DEFAULT_THRESHOLD_PERCENT, help="a count counts as better or worse above this change")
    parser.add_argument("--validate", action="store_true", help="no model: the checks fail after setup and pass after the solution")
    parser.add_argument("--list", action="store_true", help="print the scenarios and stop")
    parser.add_argument("--yes", action="store_true", help="go on after the price line without asking")
    parser.add_argument("--update-baseline", action="store_true", help="append this run to the baseline in the store (the owner's word only)")
    parser.add_argument("--baseline-file", help="a local baseline plan instead of the store's")
    parser.add_argument("--env-file", help="the .env whose token reads and writes the baseline in the store")
    parser.add_argument("--area", help="the todo area of the baseline plan (default: the area of .claude/rules/perf-project.md, else engine)")
    parser.add_argument("--json", help="write the report to this file")
    parser.add_argument("--keep", action="store_true", help="keep the scratch folders (they hold the MCP token)")
    parser.add_argument("--scratch", default=str(DEFAULT_SCRATCH), help="where the scratch folders go (outside every git work tree)")
    args = parser.parse_args(argv)
    if args.repeat < 1:
        parser.error("--repeat is at least 1")
    if args.validate and (args.update_baseline or args.agent_command):
        parser.error("--validate runs no agent and writes no baseline")
    return args


def select(args: argparse.Namespace) -> tuple[list[eval_scenarios.EvalScenario], set[str]]:
    """The chosen scenarios and the ids of every scenario the folder has."""
    try:
        everything = eval_scenarios.load_all(Path(args.scenarios))
    except eval_scenarios.EvalScenarioError as error:
        raise InputError(str(error)) from error
    known = {item.id for item in everything}
    chosen = everything
    if args.only:
        wanted = [part for part in args.only.split(",") if part]
        unknown = [name for name in wanted if name not in known]
        if unknown:
            raise InputError(f"unknown scenarios: {', '.join(unknown)}")
        chosen = [item for item in chosen if item.id in wanted]
    if args.group:
        groups = [part for part in args.group.split(",") if part]
        unknown = [name for name in groups if name not in {item.group for item in everything}]
        if unknown:
            raise InputError(f"unknown groups: {', '.join(unknown)} (the files have {', '.join(sorted({item.group for item in everything}))})")
        chosen = [item for item in chosen if item.group in groups]
    if not chosen:
        raise InputError("no scenario to run")
    return chosen, known


def game_of(args: argparse.Namespace, item: eval_scenarios.EvalScenario) -> str:
    """The game of --preset for one scenario: the given one, else the editor the scenario needs (a project, a game's checkout, or the stress app)."""
    if args.game:
        return args.game
    if item.checkout is not None:
        return item.checkout
    return PROJECT_GAME if item.project is not None else DEFAULT_GAME


def executable(args: argparse.Namespace, item: eval_scenarios.EvalScenario) -> Path:
    if args.exe:
        return Path(args.exe)
    if args.preset:
        return preset_executable(args.preset, game_of(args, item))
    raise InputError("give --exe PATH or --preset P (with --game G)")


def runnable(args: argparse.Namespace, chosen: list[eval_scenarios.EvalScenario]) -> list[tuple[eval_scenarios.EvalScenario, Path]]:
    """Each scenario with its editor build. A scenario whose build is missing is skipped with the usual line, never the others."""
    found: list[tuple[eval_scenarios.EvalScenario, Path]] = []
    missing: set[Path] = set()
    for item in chosen:
        exe = executable(args, item)
        if exe.is_file():
            found.append((item, exe))
        elif exe not in missing:
            missing.add(exe)
            print(f"{SKIP_PREFIX} no executable {exe} (build the editor: cmake --build --preset <preset> --target {exe.stem})")
    return found


def confirm(question: str) -> bool:
    print(question, end="", file=sys.stderr, flush=True)
    return sys.stdin.readline().strip().lower() in YES_ANSWERS


def price_line(count: int, repeat: int, args: argparse.Namespace, typical: float | None) -> str:
    cap = count * repeat * args.max_budget_usd
    text = f"{count} scenarios x {repeat} runs, model {args.model}, at most ${cap:.2f} ({args.max_budget_usd:g} cap per scenario)"
    return f"{text}, typical ${typical * count * repeat:.2f} (the baseline's mean cost)" if typical is not None else text


def list_scenarios(chosen: list[eval_scenarios.EvalScenario]) -> None:
    for item in chosen:
        print(f"{item.id:<40} {item.group:<14} budget {item.budget_calls:<3} {item.title}")


def validate(planned: list[tuple[eval_scenarios.EvalScenario, Path]], args: argparse.Namespace) -> int:
    failed = 0
    for item, exe in planned:
        result = eval_runner.validate_scenario(exe, item, Path(args.scratch), keep=args.keep)
        if result.ok:
            print(f"ok      {item.id}")
            continue
        failed += 1
        print(f"NOT OK  {item.id}: {result.error or '; '.join(result.problems)}")
    print(f"{len(planned) - failed} of {len(planned)} scenarios proven")
    return EXIT_FAILED if failed else EXIT_OK


def read_baseline(args: argparse.Namespace, area: str) -> tuple[eval_baseline.Baseline | None, str]:
    """The baseline and the reason it is missing. A store that cannot be read stops an update; a plain run goes on with none."""
    try:
        return eval_baseline.read_baseline(area, args.model, args.baseline_file, args.env_file), ""
    except perf_baseline.StoreError as error:
        if args.update_baseline:
            raise
        print(f"mcp-eval: baseline unavailable, nothing is compared: {error}", file=sys.stderr)
        return None, str(error)


def run_all(
    planned: list[tuple[eval_scenarios.EvalScenario, Path]], args: argparse.Namespace, settings: eval_agent.AgentSettings
) -> list[eval_baseline.ScenarioRuns]:
    results: list[eval_baseline.ScenarioRuns] = []
    for number, (item, exe) in enumerate(planned, 1):
        runs = []
        for attempt in range(args.repeat):
            run = eval_runner.run_scenario(exe, item, settings, Path(args.scratch), keep=args.keep)
            runs.append(run)
            verdict = f"ERROR {run.error.splitlines()[0]}" if run.error else "passed" if run.passed else "FAILED"
            print(f"[{number}/{len(planned)}] {item.id} run {attempt + 1}/{args.repeat}: {verdict}, {run.journal.calls} calls", file=sys.stderr)
        results.append(eval_baseline.ScenarioRuns(item, runs))
    return results


def run(args: argparse.Namespace) -> int:
    chosen, known = select(args)
    if args.list:
        list_scenarios(chosen)
        return EXIT_OK
    planned = runnable(args, chosen)
    if not planned:
        return EXIT_SKIPPED
    chosen = [item for item, _ in planned]
    if args.validate:
        return validate(planned, args)
    if args.agent_command is None and shutil.which(eval_agent.DEFAULT_COMMAND) is None:
        print(f"{SKIP_PREFIX} the `{eval_agent.DEFAULT_COMMAND}` command is not on PATH (--agent-command names another agent)")
        return EXIT_SKIPPED
    area = args.area or eval_baseline.default_area(Path.cwd())
    if args.update_baseline and not args.baseline_file:
        perf_baseline.require_area(area, args.env_file)
    baseline, unavailable = read_baseline(args, area)
    previous = baseline.record if baseline else None
    if args.agent_command is not None:
        print("custom agent command: cost not known", file=sys.stderr)
    else:
        print(price_line(len(chosen), args.repeat, args, eval_baseline.mean_cost(previous)), file=sys.stderr)
        if not args.yes:
            if not sys.stdin.isatty():
                print("mcp-eval: no terminal to ask on: pass --yes to go on", file=sys.stderr)
                return EXIT_BAD_INPUT
            if not confirm("go on? [y/N] "):
                print("mcp-eval: stopped, nothing was run", file=sys.stderr)
                return EXIT_BAD_INPUT
    settings = eval_agent.AgentSettings(command_template=args.agent_command, model=args.model, max_budget_usd=args.max_budget_usd)
    results = run_all(planned, args, settings)
    return report(args, area, baseline, unavailable, results, known)


def report(args: argparse.Namespace, area: str, baseline: eval_baseline.Baseline | None, unavailable: str, results: list[eval_baseline.ScenarioRuns], known: set[str]) -> int:
    runs = [run for entry in results for run in entry.runs]
    tools_list_bytes = next((run.toolsListBytes for run in runs if run.toolsListBytes), 0)
    record = eval_baseline.record(results, args.model, eval_baseline.commit_name(Path.cwd()), datetime.date.today().isoformat(), tools_list_bytes)
    previous = baseline.record if baseline else None
    comparison = eval_report.compare(record, previous, args.threshold_percent, known) if previous and record["scenarios"] else None
    name = baseline.name if baseline else eval_baseline.plan_name(area, args.model)
    note = " (unavailable: nothing compared)" if unavailable else "" if previous else " (none yet)"
    errors = [(entry.item.id, run.error) for entry in results for run in entry.runs if run.error]
    print(eval_report.format_report(record, comparison, {entry.item.id: entry.runs for entry in results}, name, note))
    if args.json:
        data = {"area": area, "baseline": name, "record": record, "comparison": asdict(comparison) if comparison else None, "errors": dict(errors),
                "editorProblems": {entry.item.id: sorted({text for run in entry.runs for text in run.editorProblems}) for entry in results}}
        if unavailable:
            data["baselineError"] = unavailable
        Path(args.json).write_text(json.dumps(data, indent=2), encoding="utf-8")
    if args.update_baseline:
        if errors:
            print(f"mcp-eval: not written to the baseline: {len(errors)} runs could not be carried out", file=sys.stderr)
        elif baseline is not None:
            print(eval_baseline.write_baseline(baseline, area, args.model, record))
    if errors:
        return EXIT_FAILED
    return EXIT_REGRESSION if comparison and comparison.regressed else EXIT_OK


def main(argv: list[str] | None = None) -> int:
    args = parse_arguments(argv)
    try:
        return run(args)
    except InputError as error:
        print(f"mcp-eval: {error}", file=sys.stderr)
        return EXIT_BAD_INPUT
    except (perf_baseline.StoreError, OSError) as error:
        print(f"mcp-eval: {error}", file=sys.stderr)
        return EXIT_FAILED


if __name__ == "__main__":
    sys.exit(main())
