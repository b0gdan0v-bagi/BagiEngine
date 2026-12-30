# Scenario: play scenarios of a project

A scenario is a file of JSON lines, `scenarios/<name>.jsonl` of a project: the control calls of a play and what each has to answer. The engine plays it itself, because a data-only project in the downloaded editor has no Python. The format is the one of the Python player (`tools/control/CLAUDE.md`, "Scenario files"), plus members only the engine reads.

- `ScenarioFile.h`: `ParseScenario` / `WriteScenario`. A step keeps `params` and `expect` as the JSON text of the line. A file may come from somebody else: it is bounded by `ScenarioLimits`, and `state` and `reference.png` have to stay in the scenario's folder (the Python player refuses only absolute paths).
- `ScenarioExpect.h`: the judge, pure and with no engine service: one call's `ScenarioOutcome` against its `expect`.
- `ScenarioRunner.h`: plays a list of them over the control service and ends with a `ScenarioReport`. What it needs of the program around it is `IScenarioHost` (`EngineScenarioHost` over `CoreManager`).
- `ScenarioMethods.h`: what a line may call.
- `ScenarioRecorder.h`: writes a play session down as a scenario ("Recording").
- `ScenarioControl.h`: the folder of the project, the `scenario_*` methods and the job `scenario` (`ScenarioJobKind.h`) over the runner; `.claude/rules/control-scenario-api.md`. `CoreManager::GetScenarios()`: every start of a run goes through its `Run()`, so a job can follow it.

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

`reference` belongs to a `screenshot` or a `viewport_screenshot` line: in the editor the game's picture is the viewport's. Its `png` ends in `.png`, so an `update` overwrites no file of another kind.

## Pictures and frame time

Every picture a line takes is written under the temp folder of the OS, a new folder per run, and the report lists the files; a failed comparison puts its difference map beside the picture. `ScenarioPictureStore` bounds both: the first picture of a run removes all but the newest run folders, and a run past its byte cap (a file counts once, however often it is written) still compares but writes nothing more. BECore links no decoder, so the module that registers `screenshot` hands the runner a `ScenarioPictureCodec`. The comparison is that of `tools/shots`, and another size fails rather than being scaled. A run with `update` writes a missing or differing reference (under the write folder of the scenarios, so an overlay is respected) and fails no picture.

`maxFrameMs` is judged after the lines, over the game frames that ended while a line ran (not the frame that starts the app, nor held frames). The time is the frame's own work (`cpuMs`), not the gap since the previous one, which on the manual clock is the wait for the next request. It is the whole program's frame, the editor included, and a stepped frame of a headless run may skip painting.

## A run

The runner is a local client that posts one request at a time, so it holds nobody else back. It moves only in `BeforeDrain()` and `AfterDrain()`, which its owner calls around every `ControlService::Drain()`: a reply function only keeps the text. Per scenario:

1. The test values of `bagi.store` are emptied (a scenario gives the same result each time; the person's values are never touched). The header's `scene` is opened, in the frame that runs `play {"paused": true}`, so the scene editor's history of the person's scene is set aside by the Play and not dropped by the switch.
2. One frame starts the app; the header's `state` is loaded; `app` is checked against `list_apps.active` (`flags` are ignored).
3. The lines, in order. `within` tries a call again with a frame of 1/60 before each try, only for a method described `quiet`; an `event` is waited for in such frames too, its `timeout` counted in game time and not on the wall clock. A script error an answer carries fails the line, unless it expects an error.
4. `stop`, on every way out, then the person's scene is opened again in that frame. `logClean` and `logNoErrors` are judged here over the log since the scenario started, and the failure names the line that asked.

A failure does not stop the next scenario. A run is refused while a Play runs, and ends without touching that Play when the person starts one during it; their `stop` ends the whole run. A cancel ends the run after the line under way, which stops waiting.

## Recording

`ScenarioControl::StartRecording` starts a Play as the runner does (the test values emptied, not paused) and `StopRecording` writes the file and stops it; the header's `scene` is the one the Play shows once it has started (an app may show one of its own), the last line judges `logNoErrors`. A recording and a run are never at once. The person's Stop of the Play, or an answered `stop`, ends it and keeps what was played; before the first moving frame nothing is written. A `state_load` is refused while it records, since no line could say it.

A person's input and a client's come through different doors, so neither is written twice:

- **A person's** is seen by `IInputObserver` (`Input/CLAUDE.md`, "Watching the input") outside a control call. A left press that a canvas takes on an element is `ui_click {name, canvas}` when one element alone has the name and the middle of it does what the press did (not a slider, a text field or a control that is held); every other click is `click_at`, a moved press `drag_at`, in scene units. Text is `ui_type`, merged while nothing else happens; a key that edits a field is `ui_type {keys}`; other keys are `key_down` / `key_up`; the movement of the mouse, when the bindings give an axis to it, is summed into `mouse_move` over a few frames.
- **A client's** is the call itself, the input and `ui_*` methods, `perform_action`, `set_state`, `reset` and `set_window` that succeeded, seen whole through `IControlCallObserver` (the journal cuts the params). Its `step` is not copied.

The time between lines is the game time that passed, written as `step` at 1/60, whatever the frame rate was. A client's `input_play` and `walk_to` run frames of their own, which their replay runs again, so those are left out. A person who walks by the keys is recorded as keys.

What a recording does not keep: a gamepad, a button held in the world (a `click_at` presses and releases at once), and the size of the window for `wheel_at`, whose point is in output pixels.

## What a line may call

`ScenarioMethods.cpp` lists it: time, input, the UI and scene reads, the app's actions, the walk of a character (`walk_to`, `.claude/rules/control-scenario-api.md`) and the reads of a run. A scenario is a file of a project that may come from somebody else and a person runs it with one click, so nothing that writes a file, ends the program or reaches the editor is there (`imgui_input` drives the editor's own panels, so it is not either). A file that names another method is refused when it is read. The one path a line may name, of `state_load`, is relative to the scenario's folder and confined to it.
