---
paths:
  - "src/Modules/BECore/Control/ControlJobs*"
  - "src/Widgets/Export/**/*"
  - "src/Widgets/ArtGen/**/*"
  - "src/Widgets/EditorLayout/**/*"
  - "tests/BECore/ControlJobs*"
  - "tools/control/**/*"
---

# Long operations an agent follows: `job_status`, `job_cancel`, `job_list`

The registry: `src/Modules/BECore/Control/ControlJobs.h`; the methods: `ControlJobsControl.{h,cpp}`, registered by `CoreManager`. Additive to protocol version 2. A job is a **view over a panel's own operation** (an export, a generate run): the Export and Generate windows and the status bar show the same run, and Cancel in the window and `job_cancel` take the same path.

## What is a job

- **A job is made by the `editor_command` of a long row** (`control-editor-api.md`, "editor_commands, editor_command"), and only for an operation that call itself started: the answer carries `job` when the panel took the command, none when it refused (a run is already going; `watch` says why). An operation the person started with the button has no job, and an agent's command that the panel refuses does not adopt it.
- Kinds: `export` (`export.start`, `export.upload`, `export.uploadAnyway`, `export.runOnDevice`, whose `result.device` is the report of `src/Widgets/Export/Device/CLAUDE.md`; a send that is held makes none, nor does `export.listDevices`), `artgen.run` (`artgen.run` with `generate`), `artgen.setup` (`artgen.setup` with `install` / `start`). `export.check` is no job: it ends inside one frame.
- A command of an app's document that declares its operation (`AppDocumentCommand::job`, `src/Widgets/AppDocuments/CLAUDE.md`) is a job too, of the kind `<document kind>.<name>`: its answer has `job` alone, no `started` and no `watch`, and none when the run started nothing.
- `scenario_run` makes a job too, of kind `scenario`, for the run it started (`control-scenario-api.md`).
- Ids are `<kind>-<n>` (`export-1`, `demomap.scatter-2`), counted over all kinds and never reused in a run. One operation has one job, whoever asks.
- A job ends `succeeded`, `failed` (also: another operation took the kind's place before the end was seen) or `cancelled` (also: the kind went away with its panel). It keeps its final reading and the last `kMaxJobKeptLines` lines; the last `kMaxFinishedJobs` finished jobs are kept, older ones answer `unknown_job`.

## `job_status {id, wait?, since?}`

Answers `{client, elapsedSeconds, error?, fraction?, id, kind, lines: [{kind?, n, text}], logNext, result?, state, text, truncated?, waited}`.

- `state` is `running`, `succeeded`, `failed` or `cancelled`; `text` is one status line; `fraction` is 0 to 1 and absent when unknown; `error` is why it failed; `result` is the kind's own JSON (the export's folder, the run's variants) once it ended; `client` is who started it.
- **Lines** are numbered from 0 for ever (`n`). `since` is a `logNext` read before: only the lines from it on come back. `truncated` is true when lines before the kept tail were asked for and are gone. The cursor is `logNext`, never `next`, which the MCP layer adds to answers.
- **`wait`** (seconds, 0 to `kMaxJobWaitSeconds` = 30, a larger value is clamped, default 0: answer at once) parks the call until the job ends or the time is up (`ControlCall::Park`): the answer is `running` after the time, with `waited` = what passed. The call is **no barrier**: requests behind it are answered at once, so its answer may follow later ones (the `id` ties it, `Control/CLAUDE.md`, "Frame and threads"). Inside a `batch` a `wait` over 0 is `invalid_params`.
- The status is read when the call runs (and at its end), so it is as fresh as the last frame.
- Errors: `unknown_job` (the message names `job_list`), `invalid_params` (`id`, `wait` below 0 or not a number, `since` not an integer from 0).

## `job_cancel {id}`, `job_list {}`

- `job_cancel` asks the kind to cancel (once, however often it is called) and answers `{id, state}`; the panel may need frames to end, so the state is often still `running`: poll with `job_status`. A job that already ended answers its state, no error. A job whose run another one replaced, before the registry saw it end, ends `failed` without the kind being asked: the kind's cancel would stop the newer run.
- `job_list` answers `{jobs: [{client, elapsedSeconds, fraction?, id, kind, state, text}]}`, the running jobs first (newest first), then the finished, the one that ended last first.
- `job_status` and `job_list` are described `quiet`; `job_cancel` is journaled under its client (the Activity panel), like the `editor_command` that started the job. The job logs `Job <id> started by <client>` and `Job <id> ended: <state>`.

## Adding a kind

A panel model implements `IControlJobKind` (`GetOperation` a serial that moves at each start, `IsRunning`, `Read`, `ReadLines`, `Cancel`: its own cancel path) and keeps the `ControlJobKindHandle` that `service.Jobs().RegisterKind(name, *this)` returns as a member. The model answers from its own truth while its panel is closed. A long row gets the kind's name as its `jobKind`.

A document command registers nothing itself: it points at its `IControlJobKind`, which the document owns, and `editor_command` registers it under the command's id at its first run, the handle kept by the command's entry (`AppDocuments`). So a job outlives the editor's widgets, and ends `cancelled` when the documents do (`ApplicationCleanUpEvent`).
