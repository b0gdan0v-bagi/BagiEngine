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

## The scenario format
<!-- keywords: scenario format, expect, find, pointers, header, reference picture -->

Header: `scenario` (1), `app` (the running app's name; the `name` of `project.xml` for a data-only one), and optional `title`, `scene` (opened before the play), `state` (a `.state.xml` beside the file, of `state_dump`), `maxFrameMs` (the longest frame allowed; leave room, a debug build is slow). A call: `method`, `params`, `expect`, `within`, `note`.

`expect` members, all must hold: `error` (the code), `result`, `equal` (top-level members), `pointers` (`{"/state/score": 10}` of `script_state`), `find` (`where`, then `equal` or `count`; `"count": 0` means gone), `atMost` and `atLeast` (`{"/pointer": number}`), `event` (`{"name": ..., "timeout": 5}`), `logNoErrors`, `logClean` (no warning either), `reference` (`{"png": ...}` on a `viewport_screenshot` line; `scenario_run` with `update` writes it).

A line may call the input calls (`ui_click`, `click_at`, `drag_at`, `key_down`, `input_play`, `mouse_move`), `step`, the reads (`ui_tree`, `scene_get`, `script_state`, `viewport_screenshot`) and `state_load`; a call that writes a file is refused with its line.
