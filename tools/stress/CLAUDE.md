# BagiStress: the engine's own stress app

## Overview

`BagiStress` is an executable of the engine with an `IApp` of its own (`StressGame`, name `Stress`, namespace `BECore::Stress`) and no game rules: scenes that load the engine in different ways, chosen by argument. It is the target of the engine's benchmarks (`tools/perf`), of a control smoke and of recorded control scenarios, so a change to the renderer, the scene or the UI is measured and tried without an app. How an app plugs in: `src/Modules/Apps/CLAUDE.md`. Each scene and its flags: `src/Stress/CLAUDE.md` (`rmlui`: `src/Stress/RmlUi/CLAUDE.md`).

| Scene (`SceneConfig.xml`) | Flag value | Loads |
|---------------------------|------------|-------|
| `StressSprites` | `sprites` | N spinning sprites, one `IRenderer` call each |
| `StressEntities` | `entities` | N nodes with a transform and a tween, nothing drawn |
| `StressUi` | `ui` | one canvas of N text labels, English and Russian |
| `StressCube` | `cube` | a lit rounded box in 3D with a shadow, 2D over it; the count changes nothing (no benchmark) |
| `StressPhysics` | `physics` | N balls in a box, a body each |
| `StressPhysics3D` | `physics3d` | N objects of one shape in a box in 3D, Jolt |
| `StressCubes` | `cubes` | N lit cubes in 3D, instanced, with a shadow map |
| `StressCrowd` | `crowd` | N animated characters in 3D with a shadow map, with levels of detail on a flag |
| `StressVegetation` | `vegetation` | N plants of a field in 3D (grass, flowers, a few trees) in the wind, with a shadow map |
| `StressTerrain` | `terrain` | N tiles of generated land in 3D, chunked with levels of detail, a road's strip each, with shadow cascades |
| `StressRide` | `ride` | a streamed world of N tiles of ground with colliders, which a moving camera brings and drops all the time |
| `StressRmlUi` | `rmlui` | N RmlUi documents and a scrollable panel; only with `ENGINE_UI_RMLUI` |

Each scene has a node `Field` for the scene's component and a node `Run` (after it) for `StressRunComponent`. `config/SceneConfig.xml` is kept at the engine's content version by `ContentFilesVersionTest`. `tests/StressSceneFixture.h` puts the shipped scene file on a `RecordingRenderer` with the `StressGame` active: the setup of every scene component's test.

## The arguments and the state

- **The flags** reach the app through `CoreManager::GetCommandLine()`, never through `Application`, so a test sets them. `StressGame` parses them in its constructor, because `AppManager` asks `GetSceneName()` before `Start()`. `ParseStressSettings` documents every flag; a wrong one is an error naming the flag, logged once as a warning, and the app starts with the defaults. Nothing is defaulted silently inside the parser.
- **`StressState`** is the live scene, count and language. Every reader rebuilds only when `Version()` moved; an equal value does not move it, and it never goes back (it starts at 1, so a component's own 0 means "nothing built yet"). A count is `0..kMaxCount` (the command line and the control API ask for at least 1).
- A component reaches settings and state through `FindStressContext(GetScene())` and does nothing when it is null: the active `StressGame`'s context, else the one of the scene's `StressStateComponent` (a stress scene inside another app: the kind comes from the scene's name), else none. **BagiDemo carries copies of the stress scenes** (`tools/demo/CLAUDE.md`, "The stress scenes"): this repository's files are the source, and `DemoStressDriftTest` fails until the copies match.

## Control API

`StressGameControl` (owned by `StressGame`) drives the `StressState` by reference. State `{"scene", "count", "language", "maxCount", "scenes"}`, actions `set_scene`, `set_count`, `set_language`. Rules a controller can lean on:

- `list_actions` shows the other scenes, the half and the double of the count and the other language; `perform_action` takes any `count` in `1..maxCount`.
- A malformed or out-of-range value is `invalid_params`; a well-formed action that changes nothing is accepted (the version does not move); `illegal_action` is only for an unknown `type`.
- `reset` takes an optional `{"scene", "count"}` and puts the rest to the defaults; the options are checked before anything changes. The `get_state` version is `StressState::Version()`. Replies are written without a DOM, so nothing allocates once the reply text has grown.

**The reflected surface** (the root `app`, `src/Modules/BECore/Control/CLAUDE.md`) proves `get_property`, `set_property` and `call_method` on a real app: `runNumber`, the readonly `stateVersion` (synced by `StressRunComponent` each update, so it lags a control action by up to one frame), `SetObjectCount(count)` (clamps to `kMaxCount`, where the `set_count` action refuses) and the const `Describe()`.

## Fixed mode

`--stress-frames=F` makes `StressRunComponent` measure: the warm-up, F recorded frames, one JSON line on stdout (`FormatJsonLine`), then `QuitEvent` (a browser's page shows the line and goes on). Without `--stress-frames` or `--stress-ramp` a run only shows the scene. A measuring run of `cubes`, `crowd`, `vegetation`, `terrain` or `ride` on a renderer without 3D logs an error and quits **without a line**: a number for drawing nothing would read as a very fast machine.

- **Which frames count.** The update reads the `FrameStats` of the **last finished** frame, once per frame id; a held frame is left out. When `StressState::Version()` moves, the frame that builds the nodes, textures and glyphs and the next `warmup` frames are skipped and the samples so far dropped: a change of scene, count or language restarts the run. The samples buffer is reserved then, so recording allocates nothing.
- **The measured number is `workMs`**: `cpuMs` minus the `Present` and `Wait` stages. `frameMs` is end-to-end: on a manual clock it includes the idle between `step`s, so the line says `manualClock` and nothing gates on it. All are read from `CoreManager::GetFrameStats()`, never from a wall clock.
- **The stages** come from the same `FrameStats`. `drawMs` is `SceneDraw` minus `Submit`: per-sprite clock reads would cost what they time. `gpuMs` (Vulkan only) is of a frame two before its sample; a 0 is no value, so its statistics cover only the frames that have one.
- **Percentiles are nearest rank**: a reported p99 is a frame that happened, never an interpolation. `workMsMax` is the one longest frame, which a p99 of a long run hides. `allocsPerFrame` is 0 unless `ENGINE_PROFILER_ALLOC`, and leaves out the driver's (`driverAllocsPerFrame`). Every key is always present, 0 without a value; the draw counters are those of `.claude/rules/rendering-module.md`, "Draw counters" (`culledInstances` and `culledShadowInstances` among them: what `primitives` no longer counts; `localLights`, `droppedLights` and `lightLimitedInstances` of the 3D lights).
- **stdout:** the line goes out with `fputs` and `fflush`, not as a log line: the perf runner reads the last stdout line that starts with `{` (`tools/perf/CLAUDE.md`). A test gives the component a sink (`SetLineSink`) and a clock (`FrameStatsCollector::SetClock`).

## Ramp mode

`--stress-ramp` (it wins over `--stress-frames`) finds the largest count whose frames fit the budget (`--stress-budget-ms`) and prints one line (`FormatRampLine`) with `objectsAt60fps`, the number per scene and machine; the key keeps its name whatever the budget, `budgetMs` says which. `RampController` is pure (no clock, no scene): `StressRunComponent` feeds it the measure of each new frame (`--stress-measure`: `work` by default, `cpu` or `frame`) and sets the count it answers. `StressGame` starts the state at `kRampStart`, so a big `--stress-count` is never built first. The algorithm is in the header; the reasons:

- **`frame`** is the interval from the frame before: what a vsynced display shows and the one measure that sees a browser's GPU. Its default budget is above a 60 Hz interval and below a missed refresh, so set a faster screen to 60 Hz.
- **A step is settle frames, then measured ones:** the frame that builds a new count is the slow one and a change reaches the scene a frame late; the settle frames cover both, so the component needs no warm-up logic.
- **p95, nearest rank:** one slow frame (the OS, a glyph page) must not end the ramp, so not the max; a 60 fps app loses its frame to the tail, so not the mean.
- **Grow, then bisect:** the cliff can be anywhere, so nothing smarter than a search over a monotone cost is assumed.
- **The result is re-measured:** one pass can be noise. A failing result steps down and is measured again a bounded number of times, then published with `verified: false`, so a noisy machine never publishes a count the frame does not hold without saying so. Read such a count with `steps` and the repetitions; the ramp benchmarks have no gate.
- **`capped`** (`kMaxCount` fit), **`aborted`** (`kMaxRampFrames` ran out: the best passing count, `verified: false`) and `objectsAt60fps` 0 (even `kRampStart` fails) are in the line. The stages are the means of a step that passed at the published count (only a count published unverified after the last step-down has those of the step that failed it). `work` does not see the GPU (compare `gpuMs` with the budget); `cpu` includes `Wait`, so a driver that stalls for a refresh fails a small budget at any count.
- A ramp's count is a number of **this** scene's objects: scenes do not compare with one another.

## Running it

- **The perf runner** drives it through `tools/perf/stress_frames.py` and `.claude/rules/perf-project.md` (`stress-*`, `stress-*-ramp`); the `-vulkan` benchmarks run a hidden window and are skipped where the backend is missing. `tools/perf/stress_matrix.py` prints the ramps of the drawing scenes on every backend as one table.
- **The control smoke** (`tests/stress_smoke.py`): fresh apps on the manual clock per scene; no log may hold a Warning or Error. `BagiStressControlSmoke` is the headless part (the scenes, the reflected surface, the editor), `BagiStressControlSmoke.<backend>` the hidden windows of one GPU backend (skipped where unavailable); `--part` runs one by hand. **The frames smoke** `BagiStressFramesSmoke` runs the `ui` scene on the real clock (`src/Modules/BECore/Time/CLAUDE.md`, "The loop").
- **The exit loop** `qa/exit_loop.py` (no ctest) starts and closes a GPU backend many times under load, for a crash that shows only at exit, on a driver's own thread, and rarely: run it after a change of the shutdown order, of a backend's start or of a graphics driver.
- `BagiStressNonAsciiPathSmoke` (`tests/Smoke/`, Windows) opens a project, a content overlay and a model, restarts the editor and, where `BagiMigrate` is built, migrates a project, from folders with non-ASCII names: the program's arguments are UTF-8.
- **Recorded scenarios** in `tests/scenarios/` (`BagiStressScenario.<file>`, `BagiStressQaReplay.<file>`; `tools/control/CLAUDE.md`); `ui_reference.jsonl` holds the `ui` scene to `references/stress_ui.png` at threshold 0 (the software renderer repeats to the pixel).
- **QA** (`.claude/rules/qa-project.md`): `qa/invariants.py` states the rules of "Control API" above, so a change to those rules changes it and `tools/qa/tests/test_stress_invariants.py`; `monkey_moves` keeps the monkey off counts a Debug build cannot lay out and off the 3D scenes (a headless game draws no 3D). `qa/editor_shots.py` is the engine's screenshot command; `qa/editor_charter.py` edits, saves and reloads `StressEntities` in a headless editor.
- **In the editor:** the App panel (`src/Widgets/AppPanel/CLAUDE.md`) switches scene, count and language. A process switched away from `entities` keeps its tweens running, so it is for looking, not measuring (the editor's frame: benchmark `editor-frame`).
- **A phone or another browser:** the single-thread web build (plain `http://` on a LAN is not cross-origin isolated); the page has no shader tools, so build `BagiStressCook` on the desktop first and pass its output as `ENGINE_WEB_SHADER_DIR`; packaged with `tools/web/package.py --app BagiStress --single-thread` and served by `tools/web/serve.py` (`tools/web/CLAUDE.md`); open `?stress-scene=ui&stress-ramp&stress-measure=frame`, the line appears over the scene.
