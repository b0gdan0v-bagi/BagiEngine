# todo-loop: screenshots

A part of `SPEC.md` (next to this file): the terms, the steps and the sections named here without a file are there or in the file its table names.

## Screenshots: before and after pictures of a visible change

Only when section `Shots` names a command (else no slice takes pictures and reviews get `shots: none`). The architect writes `**Shots:**` and `**Shots expect:**` in the plan of a visible change; you take `before`; the reviewer takes `after` and reads the command's comparison; developers take none. The folder is `~/.claude/plans/todo-loop-<plan id>-shots/` (a through slice K ≥ 2 has its own). The review page links each changed pair. It informs and never gates. A remarks round and size S take none.

**Before the first developer** of a slice whose plan has a `**Shots:**` line: from the root the loop runs in, run the command of section `Shots` with the label `before`, that folder and the line's scenes, while the checkout is still at the slice start (`<base>`, the parent or feature branch, or the through `Slice start`). Success: remember the folder. A failure or "unavailable": one report line (`shots unavailable: <reason>`) and `shots: none` at step 5, never a stop.
