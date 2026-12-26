"""The judgements scenario.py shares with the engine's player of scenarios, over one table both read (tests/BECore/ScenarioExpectTest.cpp)."""

import json
from pathlib import Path

import pytest

import scenario

CASES = json.loads((Path(__file__).parent / "data" / "scenario_expect_cases.json").read_text(encoding="utf-8"))["cases"]


@pytest.mark.parametrize("case", CASES, ids=[case["name"] for case in CASES])
def test_judged_as_the_engine_does(case):
    scenario.check_expect(case["expect"])
    tracker = scenario.VersionTracker()
    tracker.last = case.get("previousVersion")
    error = case.get("error")
    outcome = scenario.Outcome(
        result=case.get("answer"),
        error_code=error["code"] if error else None,
        error_message=error["message"] if error else "",
        version_step=None if error else tracker.step_of(case.get("answer")),
        events=case.get("events", []),
        log_problems=case.get("logProblems", []),
        reference=scenario.ReferenceCheck(case["referenceOk"], "as the reference", "changed") if "referenceOk" in case else None,
    )

    failure = scenario.evaluate(case["expect"], outcome)

    assert (failure.expectation if failure else None) == case["fails"]
