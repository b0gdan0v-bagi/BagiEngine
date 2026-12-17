"""The shipped scenario set: what every scenario of `tools/control/eval/scenarios` must hold to be worth a model run.

Needs no executable; that the checks fail after `setup` and pass after `solution` is proven against a real editor by
`mcp_eval.py --validate`.
"""

import json
import re
from pathlib import Path

import pytest

import eval_scenarios

SCENARIO_FOLDER = Path(__file__).resolve().parents[1] / "scenarios"
EDITOR_TOOLS = Path(__file__).resolve().parents[4] / "assets" / "mcp" / "editor.json"
GROUPS = {"scenes-ui", "assets", "gameplay-play", "navigation", "project-config", "editor-commands", "orientation"}
MIN_PER_GROUP = 4
MIN_PROJECT_SCENARIOS = 2  # the group that runs in a project folder is smaller: each one costs a whole project
MIN_BUDGET_CALLS = 4
PATH_PARAMS = ("path", "script")  # params that name a file, and the overlay is where a write may go


@pytest.fixture(scope="module")
def scenarios() -> list[eval_scenarios.EvalScenario]:
    return eval_scenarios.load_all(SCENARIO_FOLDER)


def test_seven_groups_with_enough_scenarios_each(scenarios):
    per_group: dict[str, int] = {}
    for item in scenarios:
        per_group[item.group] = per_group.get(item.group, 0) + 1
    assert set(per_group) == GROUPS
    assert all(count >= (MIN_PROJECT_SCENARIOS if group == "orientation" else MIN_PER_GROUP) for group, count in per_group.items()), per_group


def test_the_orientation_group_is_the_one_that_works_in_a_folder_and_holds_the_content_files_fixed(scenarios):
    orientation = [item for item in scenarios if item.group == "orientation"]
    assert [item.id for item in orientation if item.project is None and item.checkout is None] == []
    assert [item.id for item in orientation if item.untouched == []] == []
    assert any(item.project is not None for item in orientation) and any(item.checkout is not None for item in orientation)
    assert [item.id for item in scenarios if item.group != "orientation" and (item.project is not None or item.checkout is not None or item.untouched)] == []
    for item in orientation:
        assert any(path.endswith("config/SceneConfig.xml") for path in item.untouched), item.id


def test_every_scenario_has_a_solution_and_a_budget_that_fits_it(scenarios):
    for item in scenarios:
        assert item.solution, item.id
        assert item.checks, item.id
        assert item.budget_calls >= MIN_BUDGET_CALLS, item.id
        assert item.budget_calls >= len(item.solution), f"{item.id}: a budget below its own solution cannot be met"


def test_a_prompt_names_no_tool(scenarios):
    tools = {tool["name"] for tool in json.loads(EDITOR_TOOLS.read_text(encoding="utf-8"))["tools"]}
    for item in scenarios:
        words = set(re.findall(r"[a-z_]+", item.prompt))  # a tool is lower case: a button called "Play" is the scenario's own name
        assert not words & tools, f"{item.id}: the prompt names {sorted(words & tools)}"


def test_no_call_reaches_outside_the_overlay(scenarios):
    for item in scenarios:
        for call in [*item.setup, *item.solution, *item.checks]:
            for name in PATH_PARAMS:
                value = (call.params or {}).get(name)
                if isinstance(value, str) and "/" in value and value.endswith((".luau", ".xml")):
                    assert not value.startswith("/") and ".." not in value.split("/"), f"{item.id}: {name}={value}"


def test_a_solution_asks_for_no_tool_the_editor_lacks(scenarios):
    # A solution call the editor's MCP does not serve would make an unfair scenario.
    tools = {tool["name"] for tool in json.loads(EDITOR_TOOLS.read_text(encoding="utf-8"))["tools"]}
    unserved = {call.method for item in scenarios for call in item.solution if call.method not in tools}
    assert unserved == set(), unserved
