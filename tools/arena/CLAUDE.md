# tools/arena

The runner of a game's bot arena: a program of the game plays participants on seeds, or on deterministic cases; what is around those calls is here. Standard library only, Python 3.10+.

**The boundary.** The folder knows no game (no game's word in any file of it, and its tests play an invented one): to the runner a participant is a string and a metric is a name with numbers; what they mean, which program plays and how its answer reads is the game's **adapter**.

`arena.py --help` lists the commands. Tests, in the engine: `.venv/bin/python -m pytest tools/arena/tests`; a test reaches no run of the PC (`BAGI_ARENA_HOME` is a temp folder) and leaves no process behind.

Exit code: 0 done, 2 refused (wrong arguments, an invalid task, a refused command; nothing was changed), 1 an error, also `schema --check` of a stale file. Files are UTF-8, and so is what is printed of them, whatever the console's code page.

## The rules block

The first fenced `json` block under `## Arena` of `<root>/.claude/rules/arena-project.md`; the root is `--root`, default the current folder. Every path stays below it. An unknown or a missing key is refused by name.

- `app` (`[a-z0-9-]+`): the folder of the game's runs in the runs' home. `adapter`: a `.py` file in a folder of its own (never the root). `tasks`: the folder of the task files. `runTool`: the run tool ("Contract 1"), a list of strings.
- Optional: `seedRanges` (the game's file of seed ranges already played), `schema` (default `task.schema.json` beside `tasks`), `seedLimit` (seeds lie below it; default 2^32), `scaleShift` (a scaled run plays this far above the real seeds, so they lie below it; at most half of `seedLimit`).

A game commits its schema file and a test that runs `schema --check`; a first task is rehearsed with `start <task> --scale 0.01`. The runs' home (`<home>`) is `~/.bagi-ci/arena`, or `BAGI_ARENA_HOME`.

## Contract 1

What the agent of the todo service and its page rely on. A key may be added; any other change is another contract number.

The agent calls one command, the checkout's **run tool** (`runTool`): from the root, with the call appended, and nothing else. In it `{python}` stands for a Python 3.10+, `{engine}` for the engine's folder, `{root}` for the checkout; the caller fills them in.

| Call | Standard output |
|------|-----------------|
| `list --json` | one JSON object in UTF-8, at most 65536 bytes with its line end, and nothing else |
| `start <task>` or `start --task-file <path> [--name <id>]` | the run's id alone; the run is detached, and queued while another plays |
| `pause <run>`, `resume <run>`, `stop <run>`, `threads <run> <n>` | `ok` ("The worker") |
| `pack <run>` | the folder of the run's result pack alone ("Runs") |

The exit codes are those above; the reason of a 1 or a 2 is on standard error.

`list --json` answers `{"contract": 1, "tasks": [...], "runs": [...]}`; every key below is there.

A **task** (they are listed by name): `name`, what `start` takes; `title` and `description`, strings (the title is the name when the file gives none); `estimateSeconds`, the whole task at the speed the game's latest run of seeds measured, null before one has and for a task with cases (a run of cases measures its `speed` in `case plays/s`, a case counting once per participant, which stays its own); `problem`, why it cannot start now (all `check` says, in one string), or null.

| A run, the newest first | |
|-------------------------|-|
| `id`, `task` | strings |
| `source` | `{"kind": "folder"\|"file"\|"entry", "path", "entry"}` (`entry`: the todo entry's id), or null |
| `commit` | `{"root", "engine", "dirty"}`: the shas of HEAD (null without git), true when either checkout had tracked changes; or null |
| `state` | `queued`, `running`, `paused`, `stopped`, `done`, `failed` ("The worker") |
| `startedAt`, `updatedAt` | UTC, `yyyy-mm-ddThh:mm:ssZ`; null for a run never started |
| `progress` | 0 .. 1 |
| `etaSeconds` | null unless it runs or is paused and its worker has measured a speed |
| `stage` | `{"name", "index", "count"}`, `index` from 1; or null |
| `threads` | a number, or null |
| `cpuPercent` | the load of the whole PC; null when the run is not live or it is not known |
| `speed`, `error`, `report` | `{"value", "unit"}`, a string, markdown; or null |
| `tables` | `[{"title", "columns", "rows"}]`; a cell is a string or a number |
| `log` | the last lines of the run's log |

**Size.** To fit, values are cut, then whole parts and entries dropped (`arena_list.py`).

**`list` reads files only** and starts no program. A task file or a run that cannot be read is shown with its `problem` or `error`, an adapter that cannot be loaded is the problem of every task, and only a broken rules block fails the list.

## The adapter

The module defines `class Arena(arena_api.Arena)`, made without arguments; `task` is the parsed object of a task file. The runner puts its own folder and the adapter's on `sys.path`. **A path is never derived from the adapter's `__file__`:** a run works on copies, so paths are relative to a root the runner chooses.

The contract of each member and type is its docstring in `arena_api.py`. Beyond them: a `program()` ending `.py` is started with the runner's interpreter, and `portion_cells` sets how long a pause waits.

**Cases.** A kind that returns any from `cases(task)` has no seed ranges and plays each with `context.play_case`: one case is one portion, whatever `portion_cells` says. For such a call (`Call.case`) `command` passes the params to the program and `read` answers with `case_cells`: a case is deterministic, so there are values and nothing to pool or pair.

**`sweeps`.** An adapter that handles such a call sets `sweeps = True` and gets the engine's kind `sweep`; without it a game keeps the same kinds and schema, and may have a `sweep` of its own. A game that turns it on writes its schema file again (`schema`).

## Task files

A task is `<tasks>/<name>.json`; its name is the stem (`[A-Za-z0-9._-]+`). A repeated key, an unknown key and `NaN` / `Infinity` are refused; `title` and `kind` (`compare`, `sweep` or one of the adapter's) are required. A game's and a kind's fields are added to the common ones and may not redefine them or each other; only a range's `others` may be redefined, to narrow or require it.

**`compare`** compares `players` with the first of them over `ranges`; its optional `verdict` rests on judged ranges only.

**`sweep`** plays `players` on deterministic cases; it is a kind only of an adapter with `sweeps = True`. The cases are exactly one of `cases`, objects with a `name` whose other keys are params, and `grid`, a param to its values: the product of the axes in the order written, the last fastest. An axis is a list, or `{"from", "to", "count"}` with `count` values evenly spaced, both ends included; other steps are written as a list. The report has a row per case and player and no pooling, interval or verdict; with a `reference`, one of the players, also each value minus the reference's on the same case. With many cases the table and the report are rebuilt every few cases, so those of a run that has not ended may lack the latest.

```json
{"title": "Convergence", "kind": "sweep", "players": ["exact", "euler"], "reference": "exact",
 "grid": {"dt": [0.1, 0.05], "cells": {"from": 16, "to": 64, "count": 4}}}
{"title": "Setups", "kind": "sweep", "players": ["rk4"], "cases": [{"name": "stiff", "k": 1000, "dt": 0.001}]}
```

**`charts`** of a sweep are text inside the report, which is all a reader of it gets: no image file. A list of `{"metric", "x", "y"?, "where"?, "log"?}`: over `x` alone bars in a code block, over `x` and `y` a shaded table per participant; `where` (a param to a value) keeps only those cases, `log` scales over the values above 0. Params other than `x` and `y` that differ make a chart per combination, and nothing is pooled over them. Without the key a grid with one or two axes of 2 or more values draws every metric over them, `x` the last axis; more axes, or named cases, need `charts`. `[]` draws none. A chart is thinned or left out past a size, and says so.

**The validator** is the runner's own, a part of draft-07 (`arena_schema.py`): any other keyword or form in a game's fields is refused, so that nobody believes a constraint is checked when it is not.

A task **cannot start** when its schema or a later check fails (`arena_tasks.py`; a judged range overlaps no other range of the task), for what the register holds against it, or when the adapter's program is not built.

**A task from outside the folder** (`--task-file <path> [--name <id>]` of `check` and `start`): a task written in a todo entry runs without a commit and a push into the game. A name of a folder task is refused, since it would hide that task's declared ranges. The folder's judged ranges and the register hold against it, but a plain `list` never sees it and no folder task is told of its ranges. The game's paragraph on tasks from entries is its own, in `docs/arena-lab.md`.

## Seeds

A player tuned or picked on seeds would pass a verdict on them by its luck there, so the register keeps judged seeds fresh. It is for seed tasks only: a case claims nothing, and a task of cases does not wait for the lists to be readable. Two ranges of different owners conflict when they overlap and **either is judged**; seeds that no verdict rests on may be looked at any number of times.

- The game's `seedRanges` file, `{"ranges": [{"first", "seeds", "judged" (default true), "what"}]}`, has no owner: it holds against every task.
- The ranges the other task files declare are owned by their file (a task that fails its own checks declares nothing).
- `<home>/<game>/seeds.json`, what runs of this PC have played, is owned by the **fingerprint** of the task that played: the hash of the task without `$schema`, `title`, `description` and `portionCells`. So the same task may be run again on its own judged seeds, and a changed one needs fresh ones.

An unscaled run claims each portion before it plays it (against its copy of the game's file and the local list): a portion outside every declared range is a bug of the kind, and one a list holds against the task fails the run. Intervals of one owner that touch are joined. An unreadable list is an error, never an empty one.

## Runs

A run is a folder `<home>/<game>/<task>-<yyyymmdd-hhmmss>[-n]`, executed by **one process at a time** (for a started run its worker). Its `run.json` is written last: a folder without it is no run.

**After it is made a run reads nothing of the checkout**, so no branch switch, rebuild or edit reaches it, and seeds the game adds to its list afterwards do not hold against it. It works on copies, the runner's own included (with `tools/alltests/alltests_host.py`, `tools/common/bagi_files.py` and `bagi_process.py`). A copy that changed or went fails the run, so a program writes nothing into its own files.

**The result pack** (`arena_pack.py`): nothing reads its seed ranges back; the game's file in git stays the only seed list the PCs share. A run of cases takes no seed, so the ranges of its pack are empty; it holds `cases.csv` instead ("Export and rerun").

**The journal** answers a portion it holds: of seeds, or of a case (its name and params). Bytes after the last line end are a line that was being written when the run ended: they are cut off and that portion is played again. A broken whole line is an error, never skipped.

**A kind in its run.** A resumed run calls `Kind.run` again and gets the journal's answers, so a kind is a deterministic function of the task and the answers: no clock, no unseeded random, no file besides what the `context` gives (`arena_run.py`). A failed portion (a non-zero exit, an unreadable answer, a refused claim, an error of the adapter) ends the run past any `except Exception` of the kind.

**A report is a function of the task, the scale and the cells:** no time, duration, thread count, run id or path, so an interrupted run ends with the bytes of an uninterrupted one.

**Scale** `0 < s <= 1`. Below 1 the run is a rehearsal on fewer seeds, `scaleShift` above the declared ones: nothing is checked against the register or written to it, and a portion below `scaleShift` fails the run. A rehearsal of cases plays fewer of them, spread evenly over the task's order.

## Export and rerun

For a run of any kind that plays cases; neither is a call of "Contract 1". Both read the run alone and write nothing into its journal, report or register, so a run may be in any state.

`export <run>` writes `<run>/cases.csv` and prints its path: a row per played case and participant in the journal's order. Columns: `case`, `player`, the params, the metrics (both in the order first seen), `commit`, `engine_commit`, `dirty`, `program_sha256` (of the run's copy of the program), `command`, `rerun`. A param or metric whose name is a column already is `param:<name>` or `metric:<name>`; a value that is not there is empty.

`command` is the program's own line for that case, without the runner: run it from the run's `files` folder. It asks for 1 thread (a case has one answer whatever the threads) and holds no path of the PC, so the CSV of a result pack can be taken elsewhere. It is empty when the run's copy of the adapter cannot tell it. `rerun` is the runner's line for the same.

`rerun <run> <case>` plays that case from the run's copies and compares each participant's values with the journal's; a difference is a result, not an error. A case the journal does not hold (the one that failed the run) is played with the task's `players`, so a kind of a game's own without them cannot.

## The worker

`start` makes a run and its worker, a detached process of its own. The other commands talk to it through files only and need the rules block, not the adapter. **One run of the whole PC plays at a time**, whatever its game. **Runners of other checkouts and versions share the home: a field may be added, never renamed.**

A run of cases pauses between cases, so a pause waits for the one in flight. Its ETA takes the cases still to play to cost what the latest ones did, and is rough when they differ.

States: `queued`, `running`, `paused` (the live ones), `stopped`, `done`, `failed`. A live one whose worker's lock is free reads as `stopped`, "the process is gone" (a launched run no worker has taken yet gets some minutes first). Of the queued runs told to run, the smallest `ticket` plays next.

Commands (each refuses an unknown run; what one finds already done is no error):

- `start` returns once the worker has taken the run, or after a while without it (the run stays queued). Refused: a task with a problem or with a live run.
- `pause` acts after the portion in flight; like `stop` it also holds while a resumed run replays its journal. A run that was playing keeps the PC's lock and lets the PC sleep; one paused in the queue is passed over and keeps its ticket. Refused: stopped, failed, done.
- `resume` gives a stopped, failed or gone run a new worker and ticket. Refused: done, or another live run of the task.
- `stop` kills the portion in flight and returns once no worker holds the run. Refused: failed, done.
- `threads` holds from the next portion on. Refused: done, or a number outside 1 .. processors.

## What a run does to the machine

Portions and a worker that has taken its run have a low priority (`tools/alltests/CLAUDE.md`, "What a run does to the machine"); a stop ends a portion with all it started; the PC stays awake only while a run plays.

## Pooling

Per participant and metric, own and paired apart, the cells of portions are pooled as independent samples weighted by their seeds. A cell of no seeds is left out; with none left there is no cell.

## `compare`

A portion whose answer has no paired `metric` for the verdict's `player` fails the run at once: a misspelt name found at the end would have used up the judged seeds.

## The verdict

`arena_api.judge` looks at the interval of the player's difference to the first participant: for a range of `above` `mean - half > 0` (an interval reaching 0 fails), for one of `notBelow` not `mean + half < 0` (reaching 0 passes). Higher is better; an adapter negates a metric where less is. It passes only when every condition holds. A range, participant or difference the cells lack, or a rule without a condition, is an error, never a pass.
