# tools/arena

The runner of a game's bot arena: a program of the game plays participants on seeds; what is around those calls is here. Standard library only, Python 3.10+.

**The boundary.** The folder knows no game: no game's word in any file of it, and its tests play an invented one (`tests/invented/`). To the runner a participant is a string and a metric is a name with numbers; what they mean, which program plays and how its answer reads is the game's **adapter**.

`arena.py` is the command line, `arena_api.py` all an adapter imports; each other module's head says what it holds. Tests, in the engine: `.venv/bin/python -m pytest tools/arena/tests`. A test never reaches the runs of the PC (`BAGI_ARENA_HOME` is a temp folder) and leaves no process behind; `tests/conftest.py` lays the invented game out as a checkout.

For a person, from the root of a game:

```bash
python3 <engine>/tools/arena/arena.py [--root DIR] check <task>      # "ok", or every reason why it cannot start
python3 <engine>/tools/arena/arena.py [--root DIR] schema [--check]  # writes the schema file; --check only compares
python3 <engine>/tools/arena/arena.py [--root DIR] start <task>      # and pause, resume, stop, threads ("The worker")
python3 <engine>/tools/arena/arena.py [--root DIR] list [--json]     # tasks and runs
python3 <engine>/tools/arena/arena.py [--root DIR] report <run>      # the whole report
```

Exit code: 0 done, 2 refused (wrong arguments, an invalid task, a refused command; nothing was changed), 1 an error, also `schema --check` of a stale file. Files are UTF-8, and so is what is printed of them, whatever the console's code page.

## Plugging a game in

1. Put the adapter and every Python module it needs in a folder of its own: a run copies only that folder's Python. Whatever the program reads belongs in `files(task)`.
2. Add the rules block.
3. Write a first task with its `$schema`, run `schema`, commit the schema file and add a test of the game that runs `schema --check`.
4. Build the program, `check` the task, and rehearse it with `start <task> --scale 0.01`.

## The rules block

The first fenced `json` block under `## Arena` of `<root>/.claude/rules/arena-project.md`; the root is `--root`, default the current folder. Every path stays below it. An unknown or a missing key is refused by name.

| Key | Meaning |
|-----|---------|
| `game` | `[a-z0-9-]+`: the folder of the game's runs in the runs' home |
| `adapter` | the adapter, a `.py` file in a folder of its own (never the root) |
| `tasks` | the folder of the task files |
| `runTool` | the run tool ("Contract 1"), a list of strings |
| `seedRanges` | optional: the game's file of seed ranges already played |
| `schema` | optional: the schema file; default `task.schema.json` beside the `tasks` folder |
| `seedLimit` | optional: seeds lie below it; default 2^32 |
| `scaleShift` | optional: a scaled run plays its seeds this far above the real ones, so real seeds lie below it; at most half of `seedLimit` |

```json
{"game": "mygame", "adapter": "tools/lab/adapter.py", "tasks": "tools/lab/tasks",
 "runTool": ["{python}", "{engine}/tools/arena/arena.py", "--root", "{root}"]}
```

The runs' home (`<home>`) is `~/.claude/arena`, or `BAGI_ARENA_HOME`.

## Contract 1

What the agent of the todo service and its page rely on. A key may be added; any other change is another contract number.

The agent calls one command, the checkout's **run tool** (`runTool`): from the root, with the call appended, and nothing else. In it `{python}` stands for a Python 3.10+, `{engine}` for the engine's folder, `{root}` for the checkout; the caller fills them in.

| Call | Standard output |
|------|-----------------|
| `list --json` | one JSON object in UTF-8, at most 65536 bytes with its line end, and nothing else |
| `start <task>` | the run's id alone; the run is detached, and queued while another plays |
| `pause <run>`, `resume <run>`, `stop <run>`, `threads <run> <n>` | `ok` ("The worker") |

The exit codes are those above; the reason of a 1 or a 2 is on standard error.

`list --json` answers `{"contract": 1, "tasks": [...], "runs": [...]}`; every key below is there.

A **task** (they are listed by name): `name`, what `start` takes; `title` and `description`, strings (the title is the name when the file gives none); `estimateSeconds`, the whole task at the speed the game's latest run measured, null before one has; `problem`, why it cannot start now (all `check` says, in one string), or null.

| A run, the newest first | |
|-------------------------|-|
| `id`, `task` | strings |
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

**Size.** Every value is cut first (limits: the head of `arena_list.py`): a table that lost rows says so in its title, a long report ends with a note, only the latest finished runs are listed. An answer still too big loses, the oldest first: report, tables and log of finished runs; the descriptions of tasks; finished runs; then the same of live ones; at last tasks.

**`list` reads files only:** it writes nothing, starts no program, verifies no copy and reads only the end of a log. A task file or a run that cannot be read is shown with its `problem` or `error`, an adapter that cannot be loaded is the problem of every task, and only a broken rules block fails the list.

## The adapter

The module defines `class Arena(arena_api.Arena)`, made without arguments; `task` is the parsed object of a task file. The runner puts its own folder and the adapter's on `sys.path`. **A path is never derived from the adapter's `__file__`:** a run works on copies, so paths are relative to a root the runner chooses.

| Member | Contract |
|--------|----------|
| `portion_cells` | participant x seed pairs of one portion; the game sizes it for about 5 s, the span a pause waits for |
| `unit` | the unit of a run's speed (default `plays/s`) |
| `program()` | the program of a portion, relative to the root; one ending `.py` is started with the runner's interpreter |
| `files(task)` | what the program reads for the task, relative to the root; a folder means all of it |
| `command(call)` | the arguments after the program; the program starts in `call.root` |
| `read(call, output)` | the portion's `Cells` from its standard output |
| `kinds()` | the game's own kinds of run by name; `compare` is the engine's and cannot be redefined |
| `task_fields()`, `range_fields()` | the game's fields of a task and of a seed range, each `{"properties": {...}, "required": [...]}` |

- **`Call`:** one portion: `participants`, `first`, `seeds`, `others` (or None), `threads`, `fields` (the game's task fields, then the range's over them) and `root`, the folder it runs in, laid out like the checkout.
- **`Cells`:** one `Entry` per participant, in the call's order. `own` and `paired` are dicts of metric name to `Cell(mean, half, seeds)`, `half` the half-width of the 95 % interval. `paired` is the difference to the first participant on the same seeds: None for the first, a dict for every other. Cells that do not answer the call (the count, `paired`, a number that is not finite, a negative `half` or `seeds`) are an error naming the field.
- **`Kind`:** `fields()` (its task fields), `check(task)` (what a schema cannot say), `ranges(task)` (every `Range(name, first, seeds, judged, others, fields)` the task can play), `work(task, ranges)` (participant x seed pairs of the whole run; an upper estimate is fine) and `run(context)` ("A kind in its run").
- **`Table(title, columns, rows)`:** results so far, strings and numbers only, every row as wide as the columns.
- **`Range.of(object)`** makes the `Range` of a task's range object; **`pool(portions)`** pools cells ("Pooling"), **`judge`** gives a verdict ("The verdict").

## Task files

A task is `<tasks>/<name>.json`; its name is the stem (`[A-Za-z0-9._-]+`). A repeated key, an unknown key and `NaN` / `Infinity` are refused.

| Common field | Meaning |
|--------------|---------|
| `$schema` | for the editor: the way to the schema file |
| `title`, `description` | words for people; `title` is required |
| `kind` | required: `compare` or one of the adapter's |
| `portionCells` | optional: the size of a portion, over the adapter's |

A kind's schema is one object: the common fields, `task_fields()` and the kind's `fields()`, nothing else allowed. Neither may redefine a common field, nor the two one name. A range object is `name`, `first`, `seeds`, `judged` (default false), `others` (a string) and `range_fields()`; of the common names a game may redefine only `others`, to narrow or require it.

**`compare`** (its fields): `players` (at least 2, unique; the first is what the others are compared with), `ranges` (at least 1) and optional `verdict`: `player` (not the first), `metric`, `above` and `notBelow` (names of judged ranges, at least one of them in either).

**The validator** is the runner's own: `type` (one name), `properties`, `required`, `additionalProperties` (false only), `enum`, `const`, `items` (one schema), `minItems`, `uniqueItems`, `minimum`, `maximum`, `minLength`, `pattern`, beside annotations. Any other keyword or form in a game's fields is refused, so that nobody believes a constraint is checked when it is not. A boolean is no integer, nor is `10.0`.

**After the schema**, what it cannot say: range names are unique, a range has at least 2 seeds, its seeds lie below both `seedLimit` and `scaleShift`, a judged range overlaps no other range of the task, the verdict's names fit, then the kind's `check`. A task **cannot start** for any of these, for what the register holds against it, or when the adapter's program is not built.

**The schema file** is draft-07, `anyOf` over the kinds' schemas. The same schemas give the same bytes; `schema --check` ignores converted line ends.

## Seeds

A player tuned or picked on seeds would pass a verdict on them by its luck there, so the register keeps judged seeds fresh. Two ranges of different owners conflict when they overlap and **either is judged**; seeds that no verdict rests on may be looked at any number of times.

| Source | Owner of an entry |
|--------|-------------------|
| the game's `seedRanges` file: `{"ranges": [{"first", "seeds", "judged" (default true), "what"}]}` | nobody: it holds against every task |
| the ranges the other task files declare (a task that fails its own checks declares nothing) | that task file |
| `<home>/<game>/seeds.json`: what runs of this PC have played | the **fingerprint** of the task that played |

The fingerprint is the hash of the task without `$schema`, `title`, `description` and `portionCells`: the same task may be run again on its own judged seeds, a changed one is another task and needs fresh ones. An unscaled run claims each portion before it plays it (`Register.claim`, against its copy of the game's file and the local list): a portion outside every declared range is a bug of the kind, and one a list holds against the task fails the run. Intervals of one owner that touch are joined. A list that cannot be read is an error, never an empty list.

## Runs

A run is a folder `<home>/<game>/<task>-<yyyymmdd-hhmmss>[-n]`, executed by **one process at a time** (for a started run its worker).

| In it | What |
|-------|------|
| `run.json` | fixed when the run is made: format and version, the task and its fingerprint, scale, portion cells, seed limits, program and adapter, the hash of every copy. Written last: a folder without it is no run |
| `files/` | the program, the `*.dll` / `*.dylib` / `*.so` beside it and the adapter's `files(task)`, each at its path from the root; the portions run here |
| `adapter/` | the `.py` files of the adapter's folder, without `tests/` and `__pycache__` |
| `tool/` | the runner's own copy (`tool/arena/`, `tool/alltests/alltests_host.py`) |
| `register/`, `journal.jsonl`, `log.txt`, `report.md` | the game's `seedRanges` file, the portions played, what happened, the report |

**After it is made a run reads nothing of the checkout**: no branch switch, rebuild or edit reaches it, and seeds the game adds to its list afterwards do not hold against it. A copy that changed or went fails the run, so a program writes nothing into its own files. Only the local list of seeds is shared, beside the runs.

**Portions and the journal.** `context.play` names a portion by the hash of its participants, first seed, seeds, `others` and fields: everything its answer depends on, so not the threads. A portion in the journal is answered from it; any other is claimed, played and appended as one line, flushed to the disk. Bytes after the last line end are a line that was being written when the run ended: they are cut off and that portion is played again. A broken whole line is an error, never skipped. A stop kills the portion in flight.

**A kind in its run.** A resumed run calls `Kind.run` again and gets the journal's answers, so a kind is a deterministic function of the task and the answers: no clock, no unseeded random, no file besides what the context gives. A failed portion (a non-zero exit, an unreadable answer, a refused claim, an error of the adapter) ends the run past any `except Exception` of the kind; the log gets the end of the program's stderr.

The `context` has `task`, `portion_cells` (fixed with the run), `scale`, `range(name)` (the `Range` the run plays for a declared one), `play(participants, first, seeds, others=None, fields=None)` (the `Cells` of a portion; `fields` are the range's, laid over the game's task fields in `Call.fields`), `stage(name, index, count)` (`index` from 1), `tables(list)` and `report(markdown)` (the results so far; the report is replaced whole), `log(line)` and `progress` (pairs asked for over `Kind.work`, 1 when done).

**A report is a function of the task, the scale and the cells:** no time, duration, thread count, run id or path, so an interrupted run ends with the bytes of an uninterrupted one.

**Scale** `0 < s <= 1`. Below 1 the run is a rehearsal: `context.range` gives `first + scaleShift` and `max(2, round(seeds * s))` seeds, nothing is checked against the register or written to it, and a portion below `scaleShift` fails the run, so a rehearsal never looks at a real seed.

## The worker

`start` makes a run and its worker, a detached process of the run's own copy of the runner. The other commands talk to it through files only and need the rules block, not the adapter. **One run of the whole PC plays at a time**, whatever its game.

| File | Contract |
|------|----------|
| `<run>/state.json` | written by the worker, also every 1 to 2 s while it waits or plays; by a command only while the run has no worker |
| `<run>/control.json` | `want` (`run`, `pause`, `stop`) and `threads`; written by the commands, under `command.lock` |
| `<run>/alive.lock` | held by the worker for its life |
| `<home>/pc.lock` | held by the run that plays |
| `<home>/<game>/speed.json`, `start.lock` | the latest measured speed; held while it is decided that a run may start to live |

**Runners of other checkouts and versions share the home: a field may be added, never renamed.**

States: `queued`, `running`, `paused` (the live ones), `stopped`, `done`, `failed`. A live one whose `alive.lock` is free reads as `stopped`, "the process is gone" (after a reboot all of them; a person resumes); a launched run no worker has taken yet counts as alive for some minutes; a later worker leaves it. `read_status` writes nothing. Every queued run has its own waiting worker; the smallest `ticket` among the live queued runs told to run takes `pc.lock`.

| Command | Effect | Refused (and any unknown run) |
|---------|--------|-------------------------------|
| `start <task> [--scale s]` | returns once the worker has taken the run, or after a while without it: the run stays queued | a task with a problem or with a live run |
| `pause <run>` | after the portion in flight. A run that was playing keeps `pc.lock` (a pause usually means the PC is wanted) and lets the PC sleep; one paused in the queue is passed over and keeps its ticket | stopped, failed, done |
| `resume <run>` | goes on; a stopped, failed or gone run gets a new worker and ticket | done; another live run of the task |
| `stop <run>` | kills the portion in flight; returns once no worker holds the run | failed, done |
| `threads <run> <n>` | from the next portion on; a new run leaves two processors free | done; `n` outside 1 .. processors |

What a command finds already done is no error. `speed` is participant x seed pairs a second over the worker's latest portions, never journal replays.

## What a run does to the machine

In `arena_host.py` what differs between systems takes the system and its calls as arguments, so every branch has a test on any of them. Portions have a low priority, a worker once it has taken its run (a low one could keep a busy PC from getting it there), a stop ends a portion with all it started, the PC is kept awake only while a run plays (a failure costs a line of the log), and the load shown is the whole PC's.

- A worker gets no stream of its starter (a caller that reads the output of `start` would wait for the run), no terminal and, on Windows, leaves the starter's job when the job lets go. It reopens its stderr to append to the log: the handle it is passed would write over it on Windows.
- The file of a lock holds no data: a lock of Windows is mandatory.
- A worker ended from outside does not take its portion with it; the portion ends by itself.
- On macOS a worker leaves the background band that the todo service's agent passes on before it takes a lock, as the last resort replaces the process (`tools/alltests/CLAUDE.md`, "What a run does to the machine").

## Pooling

Per participant and metric, own and paired apart, over cells of `n_i` seeds in portion order: `N = sum n_i`, `mean = sum(m_i * n_i) / N`, `half = sqrt(sum((h_i * n_i)^2)) / N` (independent samples). A cell of no seeds is left out; with none left there is no cell.

## `compare`

Each range is a stage, in file order, played by all `players` with the range's `others` and fields. A portion has `max(2, portion cells // players)` seeds, the last one the rest; a rest of one seed, which has no interval, joins the portion before it.

After each portion the run has a table per range played so far and the report, which gets the verdict once every range is complete. Without `verdict` there are tables only. A portion whose answer has no paired `metric` for the verdict's `player` fails the run at once: a misspelt name found at the end would have used up the judged seeds.

## The verdict

`arena_api.judge(cells_by_range, rule, player=None)`, also for a game's own kinds: `cells_by_range` is `{range name: {participant: pooled Entry}}`, `rule` is the task's `verdict`; a kind that finds its winner itself passes `player`. It looks at the interval of the player's difference to the first participant: for a range of `above` `mean - half > 0` (an interval reaching 0 fails), for one of `notBelow` not `mean + half < 0` (reaching 0 passes). Higher is better; an adapter negates a metric where less is. It passes only when every condition holds and returns a `Verdict(passed, lines)`, a line per condition with its numbers. A range, participant or difference the cells lack, or a rule without a condition, is an error, never a pass.
