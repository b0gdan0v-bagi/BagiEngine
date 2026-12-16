# How long a call takes

## Three kinds of call
<!-- keywords: call, answer, wait, started, watch, frames, long row, how long -->

- **Instant:** an edit or a read answers at once, with what it did: scene_*, doc_*, undo, redo, history. Reads answer at once too.
- **Bound to a frame or two:** play, stop, step, screenshot and editor_command answer after those frames, with the state after them (step(frames=30) after its 30 frames). Wait for the answer before the next call that reads the state.
- **Long work:** it never blocks. editor_command answers `started: true` with `watch`, the values of the panel's progress fields after the frame, and the work goes on over many frames (an export, a generation). Follow it with editor_panels(id, bind), or with `since` to wait a few frames; the topic `commands` lists the rows.

A call you cannot finish in one go is no failure: ask `editor_panels` again, and tell the person what you wait for.
