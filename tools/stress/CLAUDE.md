# BagiStress: the engine's own stress app

## Overview

`BagiStress` is an executable of the engine repository with an `IGame` of its own (`StressGame`, name `Stress`, namespace `BECore::Stress`) and no game rules: scenes that load the engine in different ways, chosen by argument. It is the target of the engine's benchmarks (`tools/perf`), of a control smoke and of a recorded control scenario; it is the engine's own runnable program, so a change to the renderer, the scene or the UI is measured and tried without a game. How a game plugs into the engine: `src/Modules/Games/CLAUDE.md`.

| Scene (`SceneConfig.xml`) | Flag value | Loads |
|---------------------------|------------|-------|
| `StressSprites` | `sprites` | N spinning sprites, one `IRenderer` call each |
| `StressEntities` | `entities` | N nodes with a transform and a tween, nothing drawn |
| `StressUi` | `ui` | one canvas of N text labels, English and Russian |
| `StressCube` | `cube` | a turning lit rounded box in 3D, its shadow on a floor, 2D over it, all engine components in XML; the count changes nothing (no benchmark) |
| `StressPhysics` | `physics` | N balls in a box, a body each (`src/Stress/CLAUDE.md`) |
| `StressCubes` | `cubes` | N lit turning cubes in 3D, instanced, with a shadow map (`--stress-no-shadow` drops it; `src/Stress/CLAUDE.md`) |
| `StressCrowd` | `crowd` | N animated characters in 3D, a node of engine components each, with a shadow map (`src/Stress/CLAUDE.md`) |
| `StressRmlUi` | `rmlui` | N RmlUi documents and a scrollable panel; only with `ENGINE_UI_RMLUI` (`src/Stress/RmlUi/CLAUDE.md`) |

Each scene is 1920 x 1080 and has a node `Field` for the scene's component and a node `Run` (after it) for `StressRunComponent`.

## Layout

```
CMakeLists.txt        be_add_module(Stress), the reflection, BagiStress, StressTests (no standalone block: not a game of its own repository)
config/               ApplicationConfig.xml (Game mode), SceneConfig.xml: kept at the engine's content version by ContentFilesVersionTest; UIStrings.xml (the `{#key}` labels of the `ui` scene)
src/Stress/           StressSettings (the flags), StressState (what is shown now), StressGame (the IGame), StressNames (the scene and counter names the game and its tests share), StressGameControl (the control adapter), SpriteField, EntityField, UiField, BallField, CubeField and CrowdField (pure placement, and the texts of the labels), StressStage3D (what `cubes` holds on a renderer), StressPage (the flags and the result of a browser's page), StressRandom (the keyed numbers they share, over `BECore::Rng`), StressRecorder (the samples, the percentiles, the JSON line of a run and the `JsonLineWriter` that both lines go through), RampController (the pure search of the ramp and its line)
src/Stress/RmlUi/     the `rmlui` scene (its own `CLAUDE.md`)
src/Stress/Components/ the component of each scene (StressSpritesComponent, StressEntitiesComponent, StressUiComponent, StressCubeComponent, StressPhysicsComponent, StressCubesComponent, StressCrowdComponent, StressRunComponent: the measurement, fixed and ramp)
tests/                gtest sources of StressTests; StressSceneFixture.h is the shipped scene file on a RecordingRenderer with the StressGame active (the setup of every scene component's test)
tests/stress_smoke.py the control smoke (BagiStressControlSmoke); tests/scenarios/ the recorded control sessions (BagiStressScenario.<file> and, through `qa/invariants.py`, BagiStressQaReplay.<file>; `be_add_game_scenario_tests`, `tools/control/CLAUDE.md`); `ui_reference.jsonl` holds the `ui` scene to `references/stress_ui.png` at threshold 0 (the software renderer repeats to the pixel)
```

## The arguments and the state

- **The flags** reach the game through `CoreManager::GetCommandLine()` (`BECore/Application/CommandLine.h`; `Application::SetArguments` fills it), never through `Application`, so a test sets them. `StressGame` parses them in its constructor, because `GameManager` asks `GetSceneName()` before `Start()`. A browser's page adds those of its address (`src/Stress/CLAUDE.md`, "In a browser's page"). `ParseStressSettings` documents every flag; a wrong one is an error that names the flag (a bad value, an empty value, a value on a bare flag, no value on a valued one), the game logs it once as a warning and starts with the defaults. Nothing is defaulted silently inside the parser.
- **`StressState`** is the live scene, count and language. Every component and the control adapter read it and rebuild what they show only when `Version()` moved; a change to an equal value does not move it, and it never goes back (it starts at 1, so a component's own 0 means "nothing built yet"). A count is `0..kMaxCount` here (the command line and the control API ask for at least 1).
- A component reaches the game through `StressGame::GetActive()` and does nothing when it is null (the game is not the active one).

## Control API

`StressGameControl` (`AsControllable()`, owned by `StressGame`) drives the `StressState` by reference; there is no model in a scene. State `{"scene", "count", "language", "maxCount", "scenes"}`, actions `set_scene`, `set_count`, `set_language`. Rules that a controller can lean on:

- `list_actions` shows the other scenes, the half and the double of the count and the other language; `perform_action` takes any `count` in `1..maxCount`, not only the listed ones.
- A malformed or out-of-range value is `invalid_params`; an action that is well-formed and changes nothing is accepted (the version does not move); `illegal_action` is only for an unknown `type`.
- A scene change makes the game switch the active scene (`SetActiveScene` through a callback, so a test needs no scene manager). `reset` takes an optional `{"scene", "count"}` and puts the rest to the defaults, so a measurement starts from a known state; the options are checked before anything changes.
- `get_state` version is `StressState::Version()`. `WriteState` / `WriteActions` write without a DOM (no allocation once the reply text has grown), the outcome of an action is `{count, language, scene}` written by hand, and one visitor decides which actions are listed.

**The reflected surface.** `StressGame` is a `BE_CLASS` with two fields and two methods, the proof that `get_property`, `set_property` and `call_method` work on a real game (the root `game`, `src/Modules/BECore/Control/CLAUDE.md`): `runNumber` (written and read back, no scene shows it), `stateVersion` (`readonly`, `StressState::Version()` as of the last frame: `StressRunComponent` calls `SyncStateVersion()` each update, so it lags a control action by up to one frame), `SetObjectCount(count)` (clamps to `kMaxCount` like `StressState::SetCount`, while the `set_count` action refuses it) and the const `Describe()` (`scene=... count=... language=...`).

## The `sprites` scene

The field, its component and the loads on top of it (flags of this scene): `src/Stress/CLAUDE.md`.

## The `entities` scene

The nodes, their looping tweens, and why a run is one scene per process: `src/Stress/CLAUDE.md`.

## The `ui` scene

The grid of labels, their texts and what a language switch costs: `src/Stress/CLAUDE.md`.

## Fixed mode

`--stress-frames=F` makes `StressRunComponent` (the node `Run`) measure: the warm-up, F recorded frames, one JSON line on stdout, then `QuitEvent` (a browser's page shows the line and goes on). Without `--stress-frames` or `--stress-ramp` (`StressSettings::IsMeasuring`) a run only shows the scene; the default `frames` alone starts nothing. A measuring run (either mode) of `cubes` or `crowd` on a renderer without 3D logs one error and quits **without a line**: a number for drawing nothing would read as a very fast machine. A `Stress objects` counter (the state's count) is set every frame in every mode, for the overlay and the smoke.

- **Which frames count.** The component's update runs inside a frame and reads the `FrameStats` of the **last finished** one, once per frame id; a held frame is left out. When `StressState::Version()` moves, the frame that notices it is the one that builds the nodes, textures and glyphs, so it and the next `warmup` frames are skipped, and the samples taken so far are dropped: a change of scene, count or language restarts the run. A scene that is not yet ready to measure (`physics`) keeps the warm-up ahead and feeds the ramp nothing. The samples buffer is reserved then (`StressRecorder::Reserve`), so recording allocates nothing.
- **The measured number is `workMs`**: `cpuMs` minus the `Present` and `Wait` stages (headless the present is the software renderer's copy; with vsync `Wait` is the display wait of the Vulkan backend). `frameMs` is the end-to-end time: on a manual clock it includes the idle between `step`s, so the line says `manualClock` and nothing gates on it. All three are read from `CoreManager::GetFrameStats()`, never from a wall clock.
- **The stages** (`StageTimes`, from the same `FrameStats`): `updateMs` is the `Update` stage; `drawMs` is `SceneDraw` minus `Submit`, so the draw-list walk and the quad building together (a clock read per sprite would cost what it times) and the whole cost of unbatched draws (software renderer, `--stress-no-batching`); `submitMs` is `SubmitBatch` (Vulkan: the vertex copy and the command record; SDL: only the queueing, the upload is in `presentMs`); `presentMs` and `waitMs` are `Present` and `Wait`. `gpuMs` (Vulkan only) is of a frame two before its sample, which the warm-up and settle frames cover; a 0 is no value, so its statistics are of the frames that have one, and a driver may leave most frames without (`Vulkan/CLAUDE.md`).
- **Percentiles are nearest rank** (`NearestRank`: `sorted[ceil(p * n) - 1]`; one sample is every percentile): a reported p99 is a frame that happened, never an interpolation. p50 and p99 of `frameMs`, `cpuMs`, `workMs`; the means of the draw counters and allocations. `allocsPerFrame` is 0 unless `allocTracking` (`ENGINE_PROFILER_ALLOC`) and leaves out the graphics driver's, `driverAllocsPerFrame`. Each stage below has its mean under its name and its median as `<name>P50`, `gpuMs` also `gpuMsP99`; every key is always there, 0 without a value.
- **The line** (`FormatJsonLine`, keys sorted as `headless_frames.py` writes them): `scene count frames warmup interleave atlases spriteSize world churn mix batching manualClock allocTracking backend platform shadow` (`backend`: as `--backend` spells it, `webgl2` in a page; `platform`: `SDL_GetPlatform()`; `shadow`: true for `cubes` and `crowd` with the shadow map; `spriteSize`, `world`, `churn`, `mix`: the loads, `src/Stress/CLAUDE.md`; `batching` is 1 when the renderer batched, else 0), `physicsMode physicsThreads stepMs stepMsP50 contacts awakeBodies` (`src/Stress/CLAUDE.md`; `awakeBodies` counts the box too), `frameMsP50/P99 cpuMsP50/P99 workMsP50/P99`, `cpuMs workMs drawCalls primitives triangles textureSwitches batchBreak<Reason> geometryUploadBytes textureUploadBytes allocsPerFrame allocBytesPerFrame driverAllocsPerFrame` (means per frame of the renderer's counters, `.claude/rules/rendering-module.md`, "Draw counters"; one `batchBreak` key per `BatchBreak`); `frames` is the samples taken. Numbers are plain decimals. It goes out with `fputs` and `fflush` because it is not a log line: the perf runner reads the last stdout line that starts with `{` (`tools/perf/CLAUDE.md`). A test gives the component a sink (`SetLineSink`) and a clock (`FrameStatsCollector::SetClock`).

## Ramp mode

`--stress-ramp` (it wins over `--stress-frames`) finds the largest count whose frames fit the budget and prints one line, `objectsAt60fps` being the number per scene and machine. `--stress-budget-ms` (`kMinRampBudgetMs..kMaxRampBudgetMs`, a decimal) is the budget; the key keeps its name whatever it is, `budgetMs` says which. `RampController` is pure (no clock, no scene): `StressRunComponent` feeds it the measure of every new frame (`--stress-measure`: `work` by default, `cpu` or `frame`, for `workMs`, `cpuMs` or `frameMs`) and sets the count it answers into `StressState`. `StressGame` puts `kRampStart` into the state when `--stress-ramp` is given, so a big `--stress-count` is never built first. The algorithm is written in the header; the reasons:

- **`frame`** is the interval from the frame before, so what a vsynced display shows and the one measure that sees a browser's GPU. Its default budget (`kDefaultFrameBudgetMs`) is above a 60 Hz interval and below a missed refresh, so set a faster screen to 60 Hz. On a manual clock it warns: the interval holds the idle between steps.
- **A step is 10 settle frames, then 30 measured:** the frame that builds a new count (nodes, textures, glyph pages) is the slow one, and a change reaches the scene a frame late, so the settle frames cover it. No warm-up logic is needed in the component.
- **p95 of the measured frames, nearest rank** (the recorder's `NearestRank`): one slow frame (the OS, a glyph page) must not end the ramp, so not the max; a 60 fps game loses its frame to the tail, so not the mean. Of 30 frames the 29th: one outlier is forgiven, two fail the step.
- **Grow x1.5, then bisect to 2 %**, so a result costs about twenty steps and is within 2 % of the cliff; the cliff can be anywhere, so nothing smarter than a search over a monotone cost is assumed.
- **The result is re-measured once more:** the bisection ends on a count that passed once, and one pass can be noise. A result that fails its re-measure steps down by one resolution (2 %, at least 1) and is measured again, at most three times, then published with `verified: false`. A noisy machine therefore never publishes a count the frame does not hold without saying so.
- **`capped`** (kMaxCount fit: the app cannot ask for more), **`aborted`** (`kMaxRampFrames` frames went first: the best passing count so far, `verified: false`) and `objectsAt60fps` 0 (even `kRampStart` fails) are all in the line. The default budget is a frame that fits 60 fps.
- **The line** (keys sorted): `aborted allocTracking atlases backend budgetMs capped churn frames interleave manualClock measure measureFrames mix mode objectsAt60fps platform scene settleFrames shadow spriteSize steps verified world`, the six stages and the physics keys of the fixed line but `stepMsP50`. `frames` is the frames the ramp took, `steps` the steps (settle + measure). A stage, like `stepMs`, `contacts` and `awakeBodies`, is the mean over the measured frames of the last full step run at the published count (the re-measure; after an abort the step that passed it), 0 when that count is 0. The measure `work` does not see the GPU (compare `gpuMs` with the budget); `cpu` includes `Wait`, so a driver that stalls some frames for about a display refresh fails a smaller budget at any count. Same stdout rule as the fixed line. `FormatRampLine`.
- The count of a ramp is a number of **this** scene's objects: the scenes do not compare with one another.
- **A `verified: false` count** is a lower-confidence number: read it with `steps` and the repetitions, and do not gate on it (the ramp benchmarks have no gate).

## Running it

- **The perf runner** drives it through `tools/perf/stress_frames.py` and `.claude/rules/perf-project.md` (`stress-*`, `stress-*-ramp`). `stress-sprites-gpu` / `-vulkan` / `-vulkan-500k` (the stages and GPU time of a heavy frame) and one per load, `stress-sprites-world-vulkan` / `-fill-vulkan` / `-churn-vulkan` / `-mix-vulkan`, run it with `--backend` on a hidden window, skipped where the backend is missing; each `-vulkan` one has a `sdl-gpu-api` twin. `stress-physics*` read the step and the world.
- **The 3D loads** are `stress-cubes-*` and `stress-crowd-*`; `tools/perf/stress_matrix.py` prints the ramps of the scenes that draw on every backend as one table.
- **The control smoke** is the ctest entry `BagiStressControlSmoke` (`tests/stress_smoke.py`, on the helpers of `smoke.py` and `GameProcess`; its log check needs `smoke.play`'s log path): fresh games on the manual clock per scene, the world over `physics_pause`, over the reflected surface, as a headless editor (skipped without one) and in a hidden window on each GPU backend, `sdl-gpu`, `vulkan` and `sdl-gpu-api` (skipped where the game logs `is not available on this machine`); no log may hold a Warning or Error. Its XSD check of the engine's `config/*.xml` skips without `xmllint`.
- **The frames smoke** is `BagiStressFramesSmoke` (`tools/control/tests/frames_smoke.py`): the `ui` scene on the real clock with `--frames=` (`src/Modules/BECore/Time/CLAUDE.md`, "The loop").
- **The QA invariants** are `qa/invariants.py` (the module of `tools/qa`, `.claude/rules/qa-project.md`): the state's ranges, a version that moves exactly when the state changes, an action that shows what was asked; `monkey_moves` keeps a walk of `tools/qa/bagi_monkey.py` off counts a Debug build cannot lay out and off the 3D scenes, which log an error headless by design. They state the rules of "Control API" above, so a change to those rules changes the module and `tools/qa/tests/test_stress_invariants.py`.
- **The editor's pictures** are `qa/editor_shots.py`, the `command` of the engine's screenshot set (`.claude/rules/qa-project.md`, "Screenshots"; `tools/shots/CLAUDE.md`): a crop per panel of a headless editor, no Save.
- **The editor charters** are `qa/editor_charter.py` (`.claude/rules/qa-project.md`, "Editor charter"): a headless editor edits, saves into a content overlay and reloads `StressEntities`, and opens every panel and the palette; `EDITOR_CONTENT_FILES`, `EDITOR_GENERATED` and `EDITOR_ADDED_DEFAULTS` of `qa/invariants.py` say what its compare of the saved file allows. The `ui` canvas takes the viewport panel's shape in the editor (labels `OutsideCanvas`), so its `ui_tree` is not checked there.
- **In the editor** (an editor build, Ctrl+Shift+E; an editor started with `--editor` needs Play first): the Game panel (`view.game`, Ctrl+Shift+G; `src/Widgets/GamePanel/CLAUDE.md`) switches the scene, the count and the language with the listed actions, sets any count through `SetObjectCount`, and shows the state. A process switched away from `entities` keeps its tweens running ("The `entities` scene"), so it is for looking, not for measuring (the editor's frame: benchmark `editor-frame`).
- **A phone** or another browser: the single-thread page, because plain `http://` on a LAN address is not cross-origin isolated. `cmake --preset web-release-single-thread && cmake --build --preset web-release-single-thread --target BagiStress`, `python3 tools/web/package.py build/web-release-single-thread/bin build/stress-web --game BagiStress --single-thread`, `python3 tools/web/serve.py --root build/stress-web` (open to the network, port 8080), then `http://<this machine>:8080/?stress-scene=ui&stress-ramp&stress-measure=frame`. The line appears over the scene, to select and copy.
