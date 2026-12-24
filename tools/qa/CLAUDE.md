# tools/qa

The library behind the skill `/qa` (`.claude/skills/qa/SKILL.md`): a charter script plays an app over the control API on the manual clock, the library checks every step, keeps what it covered and turns what it finds into reproductions and bug drafts. Standard library only, Python 3.10+, no MCP. It builds on `tools/control`; it never starts a window and never writes inside a git work tree. The entry points are `bagi_qa.py` (the session, `replay`, `shrink`), `bagi_monkey.py` and `bagi_monkey_loop.py`.

## Findings

`Finding.name` is the stable key a reproduction is matched by. `call_index` is the 1-based number of the recorded call after which it showed (the last call so far for a log line). `expect` is the scenario expectation that would have caught it on that line: `None` when the format cannot say it (a version that went back), `{}` when a plain line fails by itself. The same name and message again is not a new finding.

## Generic checks

For every app:

- No new problem line in the log (`generic.log_<level>`). The app's stdout is block-buffered, so a Warning may show only after `quit`: the session checks once more then.
- Every shown `ui_tree` canvas is laid out (`generic.ui_not_laid_out`; a canvas with `visible: false` is skipped) and no canvas has `issues` (`generic.ui_issues`).
- The version of `get_state`, `list_actions` and action answers never goes back (`generic.version_back`).
- An action `list_actions` offered is never refused (`generic.action_refused`).
- The app ends by itself with code 0 (`generic.exit_code`; one killed after the shutdown timeout is `generic.quit_timeout`, never an exit code) and its output, kept as `<out>/app.log`, holds no ThreadSanitizer report (`generic.thread_sanitizer`), which has no log level; all are judged by `finish()`, so in a replay and a shrink too.

## An app's invariants module

A Python file whose path is in the app's `.claude/rules/qa-project.md`, loaded by `load_invariants(path)` by path, never through `sys.path` and without a byte-code cache. Every member is optional:

- `check_state(answer, previous) -> list[Violation]`: `answer` is a full `get_state` result `{app, version, state}`, `previous` the last one or `None`.
- `check_action(action, result, before, after) -> list[Violation]`: `result` is the answer of the action (`None` when refused), `before` / `after` the `get_state` answers around it.
- `monkey_moves(answer, moves) -> list[Move]`: the monkey's candidates (`answer` a full `get_state` result, `moves` the generic ones) with what is too slow dropped and the app's own added; `Move(kind, method, params, label)` is importable from `bagi_qa_checks`. A module that raises or returns anything but a list of `Move` leaves `moves` unchanged.
- `EDITOR_CONTENT_FILES`, `EDITOR_GENERATED` (scene to the nodes whose children a component makes), `EDITOR_ADDED_DEFAULTS` (component type to the attributes Save adds or leaves out, with values).
- `KNOWN_DEVIATIONS`: a set of names that are not bugs; the report keeps them under "known".

A `Violation` is `(name, message)` (a plain pair does too); `bagi_qa_checks.Violation` is importable from the module. A module that raises, or returns something else, is a finding of kind `invariant` named `qa.module_error`, not a crash of the session. A module that cannot be loaded at all (missing, a syntax error, a member of the wrong shape) is an `InvariantsError` before the session starts.

## The session

`QaSession(out_dir, charter, invariants=None, ui_every=10)`; `out_dir` must be outside every git work tree. The methods' docstrings are the reference.

- **What is checked:** the log after every call that acts; after `step`, `act`, `reset` and `call` also the state (version, `check_state`), and `act` the listed action and `check_action`. The `ui_tree`, the dearest check, is read at launch, after a `step` sent by `call`, and every `ui_every` steps of `step` (0: never); it needs a frame since the last change.
- **A refusal is an outcome** (`ActOutcome`) of `act` and `call`, never an exception; `expect_refusal` is for an action the charter invented. `reset` raises on one. A `SessionError` (the app is gone, a label that is not there or is there twice) is raised to the script and kept in `session_errors`.
- **Every control call is recorded** and counted in `session.jsonl`, so a finding's `call_index` is a line of the recording.
- **Editor runs** (`launch(editor=True)`) always start on a content overlay, so Save writes a copy and never a tracked file; each replay and `shrink` probe has its own. `ContentGuard` is the second line: the editor content files are backed up before the start and put back by `finish()` (also after a lost app), and each restore is the finding `editor.content_file_written`. An editor launch that neither passes `content_files` nor has them in the module is refused (an empty list opts out), and the executable must be of their checkout. A build without the editor raises `NoEditorError`: skip, not a finding.
- `shot(label)` writes `shots/<NN>-<label>.png`. An editor charter asks for a `max_size` of 1280: the editor's text is unreadable at the default.
- `finish()` writes the report and the drafts; it can be called twice and works after a lost app.
- `flag` is a finding of the script's own, for what no check sees (a HUD against the state); replay never shows it.

## The editor

`bagi_qa_editor.py` is the engine editor's vocabulary, used by an app's charter as is; its docstrings tell how ImGui is driven, `tools/stress/qa/editor_charter.py` is the example. An editor starts editing: until `call("play")` there is no state and no `ui_tree` to check, `state` and `reset` raise, `act` is refused. No method opens or reloads a scene (another one is an app's `reset` in a Play, "reload" a new launch); nodes are read, written and saved by path (`control-scene-api.md`).

The findings `editor.*` come from `compare_scene_files` (`bagi_qa_scene_file.py`, whose docstring lists them and the tolerances), run on the file before and the overlay's copy, `Path(scene_document(session)["file"])`.

## Reproducing a finding

`python3 tools/qa/bagi_qa.py replay|shrink --exe E [--invariants M] SESSION.jsonl` (`--preset` + `--app` instead of `--exe`). Exit codes: `replay` 0 nothing found (known deviations do not count), 1 findings, 2 a bad file or option, 77 no executable; `shrink` 0 nothing found, 1 the finding recurs and the file is written, 2 a bad file or option or a named finding that does not come back on the whole scenario (nothing written), 77.

- **Replay** sends the recorded calls to a fresh app with the header's flags (they must hold `--headless` and `--manual-clock`, and the app that starts must be the header's `app`) and runs the same checks, which only add reads. A refusal is tolerated.
- **Shrink** matches by the finding's `name`. A result whose last play does not show the finding again is "not deterministic": an error, nothing written.
- **The written file** (`write_reproduction`, for scripts too) gets the expectations of a run of the cut calls, since a cut moves versions and refusals, and the finding's `expect` on the last line. A finding with `expect` None (`version_back`, an app's invariant) passes under `bagi_play.py`, and only `bagi_qa.py replay` reproduces it; otherwise the file must fail under `bagi_play` on its last line, or it is removed.
- A **flagged** finding is not replayed or shrunk: its draft names the recording until the script writes `repro/<finding name>.jsonl` (the calls to the state, the last one with the finding's `expect`) and `bagi_qa.py drafts` picks it up.

## Report and drafts

The out folder holds `session.jsonl`, `report.md` (for a person) and `report.json`, `shots/`, `bugs/<id>.md` (an entry body in the `todo-add` form) and `bugs/<id>-repro.md` (a plan with the commands and the scenario). The library never calls the todo store.

- **One name, one bug:** findings of one `name` make one draft, with an id `bug-` + words.
- **The reproduction in a draft** is the cut file when `shrink` wrote one (`bagi_qa.py drafts DIR` writes the drafts again), else the recording up to the finding, and the text says it is not cut down.
- **Nothing private:** paths are relative to the out folder, and the out folder, the home folder and the login name are replaced, so a draft can be pasted into the store.

## The monkey

`python3 tools/qa/bagi_monkey.py (--exe E | --preset P --app G) --seed S [--steps N] [--minutes M] [--invariants MODULE] [--start JSON] [--kinds a,b] [--out DIR]` is a seeded random walk on a `QaSession`, so the checks, the report, `replay` and the shrinker are the session's. `run_monkey(...)` is the same as a function.

- **Moves** (`bagi_monkey_moves.py`): a listed `action`, a `click` on an interactive element, a `step`, a `reset` (the `--start` parameters) and a `window` change, the last two only when the app lists them. A click or a window move is followed by a `step`, since nothing changes until a frame.
- **The app's say:** of what `monkey_moves` returns the runner keeps only the moves of these kinds that `--kinds` allows, sorted and without duplicates (so a list built from a set is still repeatable); when nothing is left the walk steps one frame.
- **Determinism:** the walk depends only on the seed and the app's answers (sorted candidates, `rng.random()` and integers, never `choice`), so the same seed on the same build writes the same `session.jsonl`.
- **Stopping:** the walk ends at the budget or at the first move after which `session.bugs` is not empty; then the first few bug names are shrunk (`--no-shrink` skips it). A lost app is the finding `monkey.app_lost`, flagged, so never shrunk.
- **Exit codes:** 0 no bug (known deviations do not count), 1 a bug, 2 a bad option, a start the app refused or a session folder inside a git work tree, 77 no executable. The default `--out` is `~/.claude/plans/qa/<date>-monkey-s<seed>/`.

## The loop

`/qa-loop` walks the monkey over seeds, charter after charter; the skill moves the files to and from the store, `bagi_monkey_loop.py` never touches it. The log is the store plan `qa-loop-log-<product>.md`, a row per sweep (the form is in `bagi_monkey_log.py`). The next seeds of a charter go after the highest one any row of it covered; the next charter is the first with no row, else the one walked longest ago.

`python3 tools/qa/bagi_monkey_loop.py <command>`, exit 0 nothing found, 1 a bug (`dupes`: a match), 2 a bad option or file or a start the app refused, 77 no executable (`sweep`):

- `next-seeds --log F --charter T [--charter T ...] --count N` and `log-add --log F --product P (--sweep sweep.json | --charter T --seeds A..B --moves N) [--build] [--result] [--date]`.
- `dupes --repro F [--known F...]`: the rule of "already filed" is `bagi_monkey_dupes.similar`.
- `sweep (--exe E | --preset P --app G) --charter T --first S --count N` runs the seeds in order, seed `s` into `<out-root>/s<s>`, and writes `<out-root>/sweep.json`. `--minutes` is the total, also the limit of the running seed; it stops early on `--stop-after-bugs` or on an app that does not start (the seeds before stay). An `--out-root` inside a git work tree is refused.
