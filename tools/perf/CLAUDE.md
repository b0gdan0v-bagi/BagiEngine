# tools/perf

The benchmark runner of the skills `perf`, `perf-investigate` and `perf-render` (`.claude/skills/perf*/`) and of the merge sentinel of `todo-merge`. Standard library only, Python 3.10+. The engine knows nothing of it; what a repository measures is its benchmark set in `.claude/rules/perf-project.md`.

| File | Purpose |
|------|---------|
| `perf.py` | the runner: builds, runs the set N times, compares with the baseline, `--update-baseline`, `--trace NAME` |
| `perf_stats.py` | mean, t interval, Welch comparison, the verdicts |
| `perf_baseline.py` | the machine fingerprint, the baseline plan (read, merge, append), the todo store through `tools/todo/todo.py` |
| `headless_frames.py` | a game's benchmark command (the engine's own set uses `stress_frames.py`): a game `--headless --manual-clock`, N frames stepped over the control API, one JSON line of `frame_stats` means (`gpuMs` over the frames that have a value: headless there is none); `--backend sdl-gpu|sdl-gpu-api|vulkan` runs in a hidden window, with the skip of `stress_frames.py` |
| `stress_frames.py` | a benchmark command: `BagiStress` `--headless --control --manual-clock` with the `--stress-*` flags, stepped in chunks until the game quits by itself, then the game's own JSON line (fixed run or `--ramp`) printed unchanged; no line, a non-zero exit code, the step bound or the time limit is an error with the game's log tail. `--backend sdl-gpu|sdl-gpu-api|vulkan` runs in a hidden window instead of `--headless` (`--no-batching` turns the batcher off, `--budget-ms` sets a ramp's frame budget, `--sprite-size` and `--world` load the `sprites` scene, `--physics-mode` and `--physics-threads` are the `physics` scene's, whose step bound allows for its waits until it is ready; `--scene cubes` and `crowd` are 3D, so only on `vulkan` and `sdl-gpu-api`, `--no-shadow` drops their shadow map); a machine without the backend ends in `skip: <reason>` and exit code 77 |
| `stress_matrix.py` | the ramps (`--measure cpu`) of the stress scenes that draw (`sprites`, `ui`, `cubes`, `crowd`) on every backend as one markdown table of `objectsAt60fps` with the machine's fingerprint, by hand, no benchmark: a backend the machine lacks and a 3D scene without 3D are marked, as are capped, aborted and unverified counts (the options: its docstring) |
| `editor_frames.py` | the command of `editor-frame`: `BagiStress` as a headless editor (`--editor`, 1920x1080, a temporary `BAGI_EDITOR_DIR`), its game started with `play`, on the scene `sprites`, the Viewport, Scene Editor (node `Run`, `TransformComponent`) and Game panels open, the pointer parked; stepped from outside in chunks with `frame_stats` read after each (the game's own `--stress-frames` would count the frames that open the panels), one JSON line of `workMs` / `cpuMs` nearest-rank p50 and p99 and the counter means. A game measures its own scene with `--reset JSON` (its `reset` parameters; no `--stress-*` flag, no `--count`), `--select` / `--component` (its node and component; empty: none) and `--game-flag=--flag` (repeatable, the `=` form); the BagiStress values are the defaults. Never clicks Save. A missing executable or a build without the editor (`status.runMode` not `Editor`) ends in `skip: <reason>` and exit code 77; a move of the editor that fails (a renamed label) is exit code 1, never a skip |
| `trace_summary.py` | a Chrome trace of the profiler: zones by self / total time and allocations (with `otherData.allocNames` and `allocSizes`: by name, by size bucket), the frame-time distribution, the counters; a window of the ring (`WriteRingTraceJson`: `Frame` instants, `otherData.ringFrames`) reads the same way |
| `tests/` | pytest of all of it (a whole run over a fake benchmark and a fake store; no build) |

```bash
python3 <engine>/tools/perf/perf.py --list                   # from the root of the repository whose set is meant
python3 <engine>/tools/perf/perf.py [--group perf|tests|all] [--fast] [--only a,b] [--repetitions N] [--no-build] [--json FILE]
python3 <engine>/tools/perf/perf.py --update-baseline [--env-file F]  # the owner's word only (the skill asks): measures, then writes
python3 <engine>/tools/perf/perf.py --update-baseline --from-report FILE   # the owner's word only: writes the run of a --json report
python3 <engine>/tools/perf/perf.py --trace NAME [--trace-file F]   # the profile preset, one run with a trace (build/perf/), its summary
python3 <engine>/tools/perf/stress_frames.py --exe build/macos-release/bin/BagiStress --scene sprites --count 5000 --frames 300 --warmup 30   # or --ramp, --backend sdl-gpu
python3 <engine>/tools/perf/stress_matrix.py --exe build/macos-release/bin/BagiStress [--repetitions 3] [--out table.md]
python3 <engine>/tools/perf/trace_summary.py trace.json [--top N] [--json]
.venv/bin/python -m pytest tools/perf/tests                  # in the engine
```

Exit code of `perf.py`: 0 (no regression), 3 (a regression), 1 (a failed build, a bad set, any failed or timed-out benchmark, which wins over a regression; a store that cannot be read or written, for `--update-baseline` only). A command that exits 77 after printing a `skip: <reason>` line (a backend or an editor build the machine lacks; `stress_frames.py`, `editor_frames.py`) is **skipped**, not failed: `skipped: <name>: <reason>` on stderr, `SKIPPED` in the report, a `skipped` map in `--json`; it has no verdict, no `results` and no baseline record, and does not change the exit code. A failed run prints the tails of its stdout and stderr apart and writes the whole output to `build/perf/<name>-failed.log`, the next failure of that benchmark overwriting it. **A failed or timed-out benchmark is that benchmark's failure, not the run's:** `failed: <name>: <reason>` on stderr, `<name>: FAILED (<first line>)` in the report, a `failed` map (name to the whole reason) in `--json`; the others keep their results, verdicts and `--json`, and the run exits 1. A run with a failure writes nothing to the baseline (the measured ones are in the report: `--update-baseline --from-report`). A command runs in a process group of its own; on `timeoutSeconds` the group is killed (SIGKILL) and waited for at most `KILL_WAIT_SECONDS`, and a child that still does not end (a process in kernel sleep, `UE` on macOS, survives the kill) is named by its pid as stuck in the reason and left behind, so the run never waits for it.

## The benchmark set

A fenced `json` block under `## Benchmark set` of `.claude/rules/perf-project.md` (the runner finds the first one after that heading):

| Key | Meaning |
|-----|---------|
| `area` | the todo area: names the baseline plan `perf-baseline-<area>-<machine>.md` |
| `preset`, `targets` | what is built and measured (a Release preset: no profiler, no asserts); also under `benchmarks[]` (below). The set's preset is a name, or an object keyed by platform (`{"macos": ..., "windows": ..., "linux": ...}`) for a set measured on more than one OS: the runner takes the running OS's and stops when it is missing |
| `profilePreset` | the build of `--trace` (default `macos-profile`); a name or a per-platform object like `preset` |
| `repetitions`, `thresholdPercent` | runs per benchmark (default 5) and the smallest change that counts (default 3) |
| `benchmarks[]` | `name`, `about`, `group` (default `perf`: a run without `--group` or `--only` measures only that group, so a slow, rarer kind such as the time of the tests names its own and runs with `--group <name>`; `--group all` runs every one, `--only` picks by name across them; `--list` shows it), `fast` (in the sentinel's subset), `preset`, `profilePreset` (each a name or a per-platform object, as the set's), `targets` (a benchmark that needs another build, such as the editor's: its `{bin}` is that preset's, and so is its `--trace`; the set's preset is built only when a selected benchmark has none of its own, each own preset once with the union of its benchmarks' targets; `--list` shows it in brackets and a `--json` result carries it), `command`, `traceCommand` (optional: the same work writing a trace into `{trace}`), `repetitions`, `warmup` (runs thrown away first, default 1), `timeoutSeconds` (600), `metrics` |
| `metrics.<name>` | `source`: `regex` (`pattern`, group 1 of the first match, multiline), `json` (`key` of the last stdout line that starts with `{`) or `wall` (the wall seconds of the command); `unit`; `better` `lower` / `higher`; `gate` (default true; false: shown, never a verdict); `thresholdPercent` |

Placeholders in a command: `{bin}` (`<root>/build/<preset>/bin`), `{root}`, `{engine}` (the engine folder), `{python}` (the interpreter of the runner), `{trace}`. Anything else in braces stays as written (JSON parameters are safe).

A benchmark prints its numbers; it never reads the baseline. A metric of the time of a decision, a frame or a test run is fine; a metric that a seed changes (the draw calls of a random deal) is `gate: false`.

## Statistics and verdicts

Each metric: the mean of the repetitions and the half-width of its 95 % interval by Student's t (five runs are too few for the 1.96 of the normal approximation). Against the baseline: Welch's interval of the difference of the means. **Regression** or **improvement** needs both: the interval excludes 0, and the change is at least `thresholdPercent` of the baseline's mean (a machine drifts a percent or two between days; five runs of one day do not see that drift). Otherwise **noise**; a metric without a baseline is **new**. A benchmark takes its worst gated verdict. A count that a deterministic run repeats exactly takes `thresholdPercent` 0, so any change of it is a verdict; equal samples summarize to exactly their value, so runs with different numbers of repetitions compare equal.

## The baseline

A plan of the todo store, one per area and machine, without an entry and of kind `owner` (the store has no kind of its own for it; the name `perf-baseline-*.md` tells it apart). The machine is named by a fingerprint (model, CPU, cores, memory, OS and its major version); the slug of the plan name keeps model, cores and OS (`mac16-7-14c-macos26`). Each `--update-baseline` appends a section (the date, the commits, the preset) with a fenced JSON record; the last record is the baseline, the ones above are its history. A record holds every benchmark of the area, each with the commit it was measured on and its samples, so updating a few keeps the others. The commit is `<repo>[-dirty]` (changes to tracked files; untracked ones do not count) plus `+engine-<commit>[-dirty]` in a game; `--update-baseline` refuses a dirty tree unless `--allow-dirty`. `--baseline-file F` uses a local file instead of the store (tests, offline).

A token reads and writes the baselines of the areas it holds. `--update-baseline` checks that with `todo.py ping` before it builds or measures, so a run is not spent on a baseline the token cannot write: a token without the set's `area` stops at once, naming the area and the ways out (`--env-file F` with a token that holds it, or `--baseline-file`). A refusal of the write itself is reported as a missing right.

**A store that cannot be read** (no settings and no cached CLI, no sign-in, no answer within `STORE_TIMEOUT_S`) leaves a plain run measuring with no baseline: every metric is `new`, one stderr line and `baselineError` in the `--json` report give the reason, and exit code 0 claims no comparison. `--update-baseline` stops there instead and writes nothing: a plan that could not be read is never taken for an absent one, or the history would be written over. `--baseline-file` needs no store.

**A run the owner has seen** is recorded without measuring again: the `--json` report carries the samples (`results`), and `--update-baseline --from-report FILE` writes them, each benchmark with the commit it was measured on. The owner decides on the numbers the report showed, so they are the numbers written. A report is refused when it was measured on another machine, for another area or preset, of a benchmark or metric list the set no longer has (the set changed since), or with uncommitted changes (`--allow-dirty`); a report of an older runner (no `results`) too. It is the whole report or nothing: `--only`, `--fast`, `--repetitions` do not go with it.

## Caveats

- Headless frames are mostly the software renderer's present (`SDLRenderer::PresentFrame`): `workMs` (`cpuMs` minus the `Present` stage) is the part that follows the scene, and it is small and noisy in an idle scene. The software renderer also rasterizes the queued sprites inside the present, so for `BagiStress` `sprites` `workMs` is the scene and the `IRenderer` calls only; a ramp that must see the pixels takes `--measure cpu`.
- The runner measures one machine against itself. Other load on the machine (a build of a worker) makes noise or false regressions: the skill checks the load first.
- Allocation counts need `ENGINE_PROFILER_ALLOC` (the profile preset); Release reports 0, so allocations are read through `--trace` (the `E` events' `allocs`) and `zone_allocs`, not gated in the Release set; the editor benchmark's trace is its own `profilePreset`, `macos-profile-editor`.
