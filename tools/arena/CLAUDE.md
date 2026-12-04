# tools/arena

The runner of a game's bot arena: a program of the game plays participants on seeds, and everything around those calls that knows no game is here. Standard library only, Python 3.10+.

**The boundary.** The folder knows no game: no game's word in its code, comments, docs or tests (`tests/test_boundary.py`), and its tests play an invented one (`tests/invented/`). To the runner a participant is a string and a metric is a name with numbers; what they mean, which program plays and how its answer reads is the game's **adapter**.

| File | Purpose |
|------|---------|
| `arena.py` | the command line |
| `arena_api.py` | all an adapter imports |
| `arena_project.py` | the rules block of a checkout, the runs' home, loading an adapter, how a program is started |
| `arena_schema.py` | the schema of a task file, the schema file, the validator |
| `arena_tasks.py` | reading and checking task files |
| `arena_seeds.py` | the register of seed ranges |
| `arena_compare.py` | the kind `compare` |
| `arena_host.py` | what asks the OS: reading and replacing files |
| `tests/` | pytest; `invented/` is the invented game's adapter, program and data, which `conftest.py` lays out as a checkout in a temp folder |

```bash
python3 <engine>/tools/arena/arena.py [--root DIR] check <task>      # "ok", or every reason why it cannot start
python3 <engine>/tools/arena/arena.py [--root DIR] schema [--check]  # writes the schema file; --check only compares
.venv/bin/python -m pytest tools/arena/tests                         # in the engine
```

Exit code: 0 done, 2 refused (wrong arguments, an invalid task, a refused command; nothing was changed), 1 an error, which includes `schema --check` of a stale file. Files are UTF-8, and what a task says is printed as UTF-8 bytes, whatever the console's code page is. A test never reaches the runs of the PC (`BAGI_ARENA_HOME` is a temp folder) and leaves no process behind.

## The rules block

A game names its arena in the first fenced `json` block under `## Arena` of `<root>/.claude/rules/arena-project.md`. The root is `--root`, default the current folder. Every path is relative to it and stays below it. An unknown or a missing key is refused by name.

| Key | Meaning |
|-----|---------|
| `game` | `[a-z0-9-]+`: the folder of the game's runs in the runs' home |
| `adapter` | the adapter, a `.py` file in a folder of its own (never the root: a run copies the folder's Python) |
| `tasks` | the folder of the task files |
| `runTool` | the command, a list of strings run from the root, that calls this runner for the checkout; placeholders `{python}`, `{engine}`, `{root}` |
| `seedRanges` | optional: the game's file of seed ranges already played |
| `schema` | optional: the schema file of the task files; default `task.schema.json` beside the `tasks` folder |
| `seedLimit` | optional: seeds lie below it; default 2^32 |
| `scaleShift` | optional: a scaled run plays its seeds this far above the real ones, so real seeds lie below it; at most half of `seedLimit` |

```json
{"game": "mygame", "adapter": "tools/lab/adapter.py", "tasks": "tools/lab/tasks",
 "runTool": ["{python}", "{engine}/tools/arena/arena.py", "--root", "{root}"]}
```

The runs' home is `~/.claude/arena`, or `BAGI_ARENA_HOME`; a game's folder in it is `<home>/<game>`.

## The adapter

The module defines `class Arena(arena_api.Arena)`, made without arguments. The runner puts its own folder and the adapter's on `sys.path`. **A path is never derived from the adapter's `__file__`:** a run works on copies, so paths are relative to a root the runner chooses.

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

- `task` is the parsed JSON object of the task file.
- **`Call`:** one portion: `participants`, `first`, `seeds`, `others` (or None), `threads`, `fields` (the game's task fields, then the range's over them) and `root`, the folder it runs in, laid out like the checkout.
- **`Cells`:** one `Entry` per participant, in the call's order. `own` and `paired` are dicts of metric name to `Cell(mean, half, seeds)`, `half` the half-width of the 95 % interval. `paired` is the difference to the first participant on the same seeds: None for the first, a dict for every other. Cells that do not answer the call (the count, `paired`, a number that is not finite, a negative `half` or `seeds`) are an error naming the field.
- **`Kind`:** `fields()` (its task fields), `check(task)` (what a schema cannot say), `ranges(task)` (every `Range(name, first, seeds, judged, others, fields)` the task can play), `work(task, ranges)` (participant x seed pairs of the whole run; an upper estimate is fine) and `run(context)`. A kind is a deterministic function of the task and the answers it gets: a resumed run calls `run` again from the start.
- **`Table(title, columns, rows)`:** results of a run so far, strings and numbers only.
- **`Range.of(object)`** makes the `Range` of a task's range object.

## Task files

A task is `<tasks>/<name>.json`; its name is the stem (`[A-Za-z0-9._-]+`). A repeated key, an unknown key and `NaN` / `Infinity` are refused.

| Common field | Meaning |
|--------------|---------|
| `$schema` | for the editor: the way to the schema file |
| `title`, `description` | words for people; `title` is required |
| `kind` | required: `compare` or one of the adapter's |
| `portionCells` | optional: the size of a portion, over the adapter's |

A kind's schema is one object: the common fields, `task_fields()` and the kind's `fields()`, nothing else allowed. Neither may redefine a common field, nor the two one name. A range object is `name`, `first`, `seeds`, `judged` (default false), `others` (a string) and `range_fields()`; of the common names a game may redefine only `others`, to narrow or require it.

**`compare`:** `players` (at least 2, unique; the first is what the others are compared with), `ranges` (at least 1) and optional `verdict`: `player` (not the first), `metric`, `above` and `notBelow` (names of judged ranges, at least one of them in either).

**The validator** is the runner's own: `type` (one name), `properties`, `required`, `additionalProperties` (false only), `enum`, `const`, `items` (one schema), `minItems`, `uniqueItems`, `minimum`, `maximum`, `minLength`, `pattern`, beside annotations. Any other keyword or form in a game's fields is refused, so that nobody believes a constraint is checked when it is not. A boolean is no integer, nor is `10.0`.

**After the schema**, what it cannot say: range names are unique, a range has at least 2 seeds, its seeds lie below both `seedLimit` and `scaleShift`, a judged range overlaps no other range of the task, the verdict's names fit, then the kind's `check`. A task **cannot start** (`check`) for any of these, for what the register holds against it, or when the adapter's program is not built.

**The schema file** (`schema`) is draft-07 with `anyOf` over the kinds' schemas, so an editor that follows a task's `$schema` completes and checks it. The same schemas give the same bytes; commit it with the game and keep a test that runs `schema --check`, which ignores line ends a checkout converted.

## Seeds

A verdict is only worth something on seeds nobody has looked at: a player tuned or picked on them would pass by its luck there. So the register keeps judged seeds fresh. Two ranges of different owners conflict when they overlap and **either is judged**; seeds that no verdict rests on may be looked at any number of times.

| Source | Owner of an entry |
|--------|-------------------|
| the game's `seedRanges` file: `{"ranges": [{"first", "seeds", "judged" (default true), "what"}]}` | nobody: it holds against every task |
| the ranges the other task files declare (a task that fails its own checks declares nothing) | that task file |
| `<home>/<game>/seeds.json`: what runs of this PC have played | the **fingerprint** of the task that played |

The fingerprint is the hash of the task without `$schema`, `title`, `description` and `portionCells`: the same task may be run again on its own judged seeds, a changed one is another task and needs fresh ones. A run claims each portion before it plays it (`Register.claim`): a portion outside every declared range is a bug of the kind, and one the game's file or the local list holds against the task is refused. Intervals of one owner that touch are joined. A list that cannot be read is an error, never an empty list.
