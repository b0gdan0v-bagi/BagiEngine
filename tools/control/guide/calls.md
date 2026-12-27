# How long a call takes

## Three kinds of call
<!-- keywords: call, answer, wait, started, job, job_status, long row, how long -->

- **Instant:** an edit or a read answers at once, with what it did: scene_*, doc_*, undo, redo, history. Reads answer at once too.
- **Bound to a frame or two:** play, stop, step, screenshot, state_dump and editor_command answer after those frames, with the state after them (step(frames=30) after its 30 frames). Wait for the answer before the next call that reads the state. ui_click, ui_type, click_at, drag_at and scene_click act at once, and the picture follows after a step().
- **Long work:** it never blocks. editor_command of an export or a generation answers `started: true` and `job` (scenario_run answers `job`), an id: the work goes on over many frames. Follow it with job_status(id, wait=30): it answers when the job ends or after the wait (30 seconds is the most), with `state`, `fraction`, `text`, new `lines` and the `result`. Never loop on job_status without `wait`; `since` is the `logNext` of the last answer. The topic `commands` lists the rows.

A call you cannot finish in one go is no failure: ask job_status again, and tell the person what you wait for. The person sees the same job in the Export or Generate window and can cancel it there.
