# runlog

`runlog.py` runs a build or `ctest` exactly as before and records how it went in the todo store, so that slow targets, cache misses and flaky tests show up over time. The output passes through, the exit code is cmake's or ctest's; one `runlog:` line on stderr says what was recorded. Standard library only (Python 3.10+).

```bash
python3 tools/runlog/runlog.py build --preset <p> [--configure] [--fresh] [--clean-first] [--target <T> ...] [--verbose] [-- <cmake build args>]
python3 tools/runlog/runlog.py test (--preset <p> | --test-dir <d>) [--deadline <s>] [-- <ctest args>]
... --save-json <file>    # write the record there, send nothing (a check of what would be recorded)
```

`build` runs `cmake --preset <p>` only for `--configure` / `--fresh` or when `build/<p>/CMakeCache.txt` is missing, then `cmake --build --preset <p>`. `test` adds `--output-junit` and `--test-output-size-passed|failed` to ctest (an option you give is kept); with `--deadline` it runs `CI/scripts/run_ctest.py` (`.claude/rules/build-project.md`, "Tests"), whose stuck-process handling stays as it is.

## What a run holds

The store's run record has fixed fields and drops others, so what does not fit goes into `command` and the item names.

- **Context:** `repository` (the git top folder; for a worker folder `<x>.workers/w<k>` the name `<x>`, with `worker` `w<k>`), `commit`, `dirty`, `branch`, `machine`, `entry` (the `<id>` of a branch `todo/.../<id>`). `TODO_ENTRY` and `TODO_RUNS_AREA` override the entry and the area.
- **`kind build`:** `command` is `build <p> mode=full|incremental steps=<n> configure=<seconds|none> ccache=<hits>/<cacheable> (<pct>%) os=<system> targets=<..>`. `mode` and `ccache` are in the text because the record has no field for them, and they are what tells a slow build from a cold one: `full` is `--clean-first`, `--fresh` or a build folder with no `.ninja_log` entries before; `ccache=n/a` when no ccache is on `PATH` or the owner's own `CCACHE_STATSLOG` is set (the log of this run is separate, so workers sharing a cache do not mix). Items: `<p>:configure`, the slowest compile steps of this run (200) and its slowest link steps (100) as `<p>:<output relative to the build folder>`. "This run's" steps are the `.ninja_log` entries whose output is not older than the build's start minus 2 s; the outputs of one command count as one step.
- **`kind test`:** `command` is `test <p> entries=<n> cases=<n>` (`junit=missing` when the file could not be read; the run then has no items). Items: every gtest case of a shard entry (`<Exe>.Shard<k>`) as `<p>:<Exe>:<Suite.Case>` with its own time; a case with no result after its `[ RUN      ]` line is a crash or timeout and `failed`. Any other ctest entry is `<p>:<ctest name>`. A shard with no case in its output, or one that failed with no failed case, is an item itself. A skip (exit 77) is `skipped`. The counts are over the items.
- **How a test failed** (`parsers.failure_kind`): `timeout` or `crash` by ctest's reason in the JUnit file, `crash` also by a case that started and has no result. A shard that timed out or crashed is an item of its own besides its cases, with the whole shard's time: the case that was running may only have been the one on the clock. `command` adds `timeout=<k> crash=<k> notrun=<n>` (cases announced and never started), each only when not zero.
- A failed run leaves its JUnit file as `build/<preset>/runlog-failed-junit.xml` (the next run in the folder removes it), or the caller's own `--output-junit`; the `runlog:` line names it.
- The preset prefix keeps macOS and Windows, Debug and Release apart in the reports.

## The build stamp

ctest runs whatever executables are in the folder, so results of other sources would be recorded as failures of HEAD. `build` leaves `build/<preset>/bagi-build.json` (recording off included): the id of the build inputs of the working tree (`freshness.py` says which files count), whether the build passed, and the targets. The tree compared is that of the repository that holds the folder (a `--test-dir` of another checkout), the current folder when it is in none. A folder is stale when its last build failed, the id is not that of the tree, or a target is behind. Then `test` still runs ctest and returns its code, says so, and records `stale=1` with no items, so that the flaky report never lists them; `CI/scripts/baseline_cache.py put` refuses, as it does for a CMake folder with no stamp. A folder with no stamp is recorded as usual.

- Named targets add up while the inputs are equal. A target built at other inputs and not rebuilt is behind until a build that passed names it; a build of everything clears them; `--clean-first` or `--target clean` starts again.
- Limits: a build of everything names no targets, so a named build after it vouches only for what it names. A plain `cmake --build` leaves the stamp as it was: the folder reads as stale after a change until a `runlog.py build`, and as fresh if the sources return to the stamped ones though the executables are newer.

## Never fails or waits

Recording is outside the build's way: the record goes to a temp file and a detached helper runs `todo.py runs put --file` (the CLI queues it locally and sends it or keeps it for later), then deletes the file. Any exception of the recorder is printed as one line and the exit code stays the child's.

Nothing is recorded (the line says why) when:

- `TODO_RUNS=0`, or the run is inside pytest (`PYTEST_CURRENT_TEST`) and `TODO_RUNS=1` is not set;
- the checkout has no store settings: no `TODO_API_URL` in the environment or a `.env` above the folder, and no `todo.py login` file. A bare clone grows no queue.

## Reading the history

`python3 tools/todo/todo.py runs list|report days|slowest|flaky|failures --repo <name>` (`todo.py runs --help`).

## Files

- `record.py`: the context, the settings check, the record and the detached send. It is also the helper (`record.py --helper <file>`).
- `freshness.py`: the id of the build inputs and the stamp; `baseline_cache.py` imports it.
- `parsers.py`: pure parsers of `.ninja_log` (v5 to v7), `ccache --print-log-stats`, ctest's JUnit file and a gtest shard's output.
- Tests: `.venv/bin/python -m pytest tools/runlog/tests` (fake `cmake`, `ccache` and `ctest` on `PATH`; no build needed).
