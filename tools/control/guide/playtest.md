# Playtest scenarios

A scenario is a file `scenarios/<name>.jsonl` of the project: the calls of a play and what each has to answer. The editor plays it itself, in the order of the lines, and reports which line failed. It starts its own play and stops it, so it is refused while the app plays.

## Write and run a scenario
<!-- keywords: scenario, playtest, autotest, regression, run scenarios, expect, within -->

`scenario_write(name="<name>", text=...)` takes the whole file, one JSON object per line: a header, then the calls. `app` is the `name` of `project.xml`. `method` and `params` are those of a tool; the names of your app come from `ui_tree()` and `scene_tree()`.

```jsonl
{"scenario": 1, "app": "<app>", "title": "A click shows the label"}
{"method": "ui_click", "params": {"name": "<button>"}}
{"method": "ui_tree", "within": 2, "expect": {"find": [{"where": {"name": "<label>"}, "equal": {"text": "<text>"}}], "logNoErrors": true}}
```

`scenario_run(name="<name>")` answers `job` at once; without `name` it runs every scenario. `job_status(id=..., wait=30)` follows it, and again while `state` is `running`. The end state is `succeeded` or `failed`, and `result` is the report: `passed`, `failed`, and per scenario `name`, `passed` and, for a failed one, `line`, `method`, `expected`, `actual`, `log`.

`within` is seconds of game time: the call is repeated until the expectation holds (only for reads). `find` looks for an object anywhere in the answer, so it names a UI element by `name` and not by its place.

## Walk a character to a node
<!-- keywords: walk_to, walk to a node, pathfinding, walk around walls, navigation -->

`walk_to` walks a hero on foot round walls in place of a write of its transform. It needs a walker (topic `scripts`, "Third-person hero: the walk"; here `Hero`), floor and walls that are `Static` bodies with colliders, and one `PhysicsWorld3DComponent`. A target is any node with a `TransformComponent`. A shop behind a wall, on a floor whose top is at `y` 3:

`scene_add_node(name="Shop", components=[{"type": "TransformComponent", "y": 3, "z": -5}])`, `scene_add_node(name="Wall", components=[{"type": "TransformComponent", "y": 4, "z": -2.5}, {"type": "RigidBodyComponent", "bodyType": "Static"}, {"type": "BoxColliderComponent", "size": {"x": 5, "y": 2, "z": 0.5}}])`.

Then `play(paused=true)`, `step(frames=90)` for the hero to stand, `walk_to(node="Hero", target="Shop")`, which answers `arrived`, and `stop()`. In a scenario it is one line:

```jsonl
{"scenario": 1, "app": "<app>", "title": "The hero walks to the shop"}
{"method": "step", "params": {"frames": 90}}
{"method": "walk_to", "params": {"node": "Hero", "target": "Shop"}, "expect": {"equal": {"arrived": true}, "logNoErrors": true}}
```

`no_path`: the way is closed, or the target stands inside something (`reach`).

## Record a scenario
<!-- keywords: record scenario, record a playtest, recording, scenario.record, stop recording -->

The editor can write the file from a play: yours or the person's. The Scenarios panel has to be open: `editor_command(id="view.scenarios")` toggles it, so skip it when the row `ScenariosPanel` of `editor_panels()` says `open`.

`editor_command(id="scenario.record", argument="<name>")` starts a play of its own, so it is refused while one runs; a scenario of the same name is replaced. `step()` once to start the app, do the input (`ui_click`, `key_down`, `key_up`, `mouse_move`) with `step()` between, then `editor_command(id="scenario.stopRecording")`: it writes `scenarios/<name>.jsonl` and stops the play. `watch` of each of the two answers says what happened, `scenarios.error` why not.

The file holds the input, the `step` frames between and a last line that fails on an error in the log. Add what has to be on the screen: read it with `scenario_list(name="<name>")`, add `expect` and `within` to it and write it back with `scenario_write`. `scenario_run(name="<name>")` plays it.

## The scenario format
<!-- keywords: scenario format, expect, find, pointers, header, reference picture -->

Header: `scenario` (1), `app` (the running app's name; the `name` of `project.xml` for a data-only one), and optional `title`, `scene` (opened before the play), `state` (a `.state.xml` beside the file, of `state_dump`), `maxFrameMs` (the longest frame allowed; leave room, a debug build is slow). A call: `method`, `params`, `expect`, `within`, `note`.

`expect` members, all must hold: `error` (the code), `result`, `equal` (top-level members), `pointers` (`{"/state/score": 10}` of `script_state`), `find` (`where`, then `equal` or `count`; `"count": 0` means gone), `atMost` and `atLeast` (`{"/pointer": number}`), `event` (`{"name": ..., "timeout": 5}`), `logNoErrors`, `logClean` (no warning either), `reference` (`{"png": ...}` on a `viewport_screenshot` line; `scenario_run` with `update` writes it).

A line may call the input calls (`ui_click`, `click_at`, `drag_at`, `key_down`, `input_play`, `mouse_move`), `step`, `walk_to`, the reads (`ui_tree`, `scene_get`, `script_state`, `viewport_screenshot`) and `state_load`; a call that writes a file is refused with its line.
