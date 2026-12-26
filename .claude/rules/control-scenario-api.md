---
paths:
  - "src/Modules/BECore/Scenario/**/*"
  - "src/Modules/BECore/Control/**/*"
  - "src/Widgets/Scenarios/**/*"
  - "tests/BECore/Scenario*"
  - "tools/control/**/*"
---

# Playtest scenarios over the control API: `scenario_list`, `scenario_write`, `scenario_run`

Additive to protocol version 2. The file format and what a run does: `src/Modules/BECore/Scenario/CLAUDE.md`; the methods: `Scenario/ScenarioControl.{h,cpp}`, registered by `CoreManager`.

## The folder

`scenarios/` of the top content root (a project folder when one is open), one file `<name>.jsonl` each. With a content overlay, files are written to `<overlay>/scenarios` and looked for there before the root's folder. It is no mount point, and exports take only `config/` and `assets/`, so scenarios never ship. A name is 1 to 64 characters of `A-Z a-z 0-9 _ -`; other files of the folder are ignored. The paths a scenario names (`state`, `state_load`, `reference.png`) are relative to the folder of its own file.

## Methods

| Method | Params | Answer |
|--------|--------|--------|
| `scenario_list` (quiet) | none | `{scenarios: [{name, title?, error?}]}`, sorted by name; `error` is why the file cannot be run |
| `scenario_list` (quiet) | `{name}` | `{name, text, title?, error?}` |
| `scenario_write` | `{name, text}` | `{name, path, steps}` |
| `scenario_run` | `{name?, update?}` | `{job, scenarios}`; without `name` every scenario |

`scenario_write` replaces the whole file, atomically, after the reader and the allowlist of calls passed it: a refused text changes nothing.

`update` writes the missing and differing reference pictures from this run and changes no expectation.

`scenario_run` answers at once. The job (`control-jobs-api.md`, kind `scenario`) is the run: `job_status {id, wait}` follows it, `job_cancel` ends it after the line under way. One line per ended scenario (a failed one has kind `error`); it ends `succeeded` when every scenario passed, `failed` when one did not, `cancelled` when the run was ended early (the person's Stop included).

## Recording

There is no method of its own: the editor commands `scenario.record` (argument: the name) and `scenario.stopRecording` of the Scenarios panel (`control-editor-api.md`), which has to be open.

## The report, the job's `result`

`{cancelled, passed, failed, scenarios: [{name, passed, frames, seconds, worstFrameMs, pictures?, updated?, ...}]}`, the scenarios that ran, in order. `pictures` are the files of the pictures the lines took (in the temp folder), `updated` the references an `update` wrote, `worstFrameMs` the longest work time of a game frame of the lines. A failed one has `line` (of the file; 1 for the header and the start of the run, 0 for the file as a whole), `expectation`, `expected`, `actual`, and where there is something to say `method`, `params`, `error` (`code: message` of the line's call) and `log` (the first Error lines of its run). Long texts are cut.

## Errors

| Code | When |
|------|------|
| `invalid_params` | a name outside the allowed characters, a missing or mistyped member |
| `unknown_scenario` | no file of that name; `scenario_run` without `name` in a project with none |
| `bad_scenario` | `scenario_write` of a text the reader refuses; the message has `file:line` |
| `not_editor`, `playing`, `busy` | `scenario_run` outside the Editor run mode, during a Play, during a run or a recording |
| `internal_error` | the file could not be read or written |
