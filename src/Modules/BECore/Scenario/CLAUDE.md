# Scenario: play scenarios of a project

A scenario is a file of JSON lines, `scenarios/<name>.jsonl` of a project: the control calls of a play and what each has to answer. The engine plays it itself, because a data-only project in the downloaded editor has no Python. The format is the one of the Python player (`tools/control/CLAUDE.md`, "Scenario files"), plus members only the engine reads.

- `ScenarioFile.h`: `ParseScenario` / `WriteScenario`. A step keeps `params` and `expect` as the JSON text of the line. A file may come from somebody else: it is bounded by `ScenarioLimits`, and `state` and `reference.png` have to stay in the scenario's folder (the Python player refuses only absolute paths).
- `ScenarioExpect.h`: the judge, pure and with no engine service: one call's `ScenarioOutcome` against its `expect`.

## The same verdict as `scenario.py`

For the members both have, a line must pass or fail alike in both players: a case of `tools/control/tests/data/scenario_expect_cases.json` is read by `ScenarioExpectTest` and by `test_scenario_shared.py`, so a change of a rule adds or changes a case there. The first failing member is named, in a fixed order.

## Members only the engine reads

`bagi_play.py` refuses a file that has any of them.

| Member | Meaning |
|--------|---------|
| header `scene` | the scene opened before the play |
| header `state` | a state dump beside the scenario, loaded after the play starts |
| header `maxFrameMs` | above 0: the longest frame the run may have |
| step `within` | seconds of game time, above 0, in which the expectation has to come true |
| expect `find` | `[{"where": {member: value}, "equal"?: {member: value}, "count"?}]` |
| expect `atMost`, `atLeast` | `{pointer: number}`: the value at the pointer is a number within the bound |
| expect `logNoErrors` | no Error or Fatal line since the scenario started; `logClean` keeps meaning no Warning or above |

`find` looks at every object of the answer, at any depth: the ones that have every member of `where` with that value. `equal` is judged on the first of them in document order, so an element of a UI tree or a value of a script's state is named by what it is, not by where it sits. `count` is how many there are (0: it is gone, and takes no `equal`); without it at least one has to be there.

`reference` belongs to a `screenshot` or a `viewport_screenshot` line: in the editor the game's picture is the viewport's.
