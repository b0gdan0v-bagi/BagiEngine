# todo-loop: a through entry

A part of `SPEC.md` (next to this file): the terms, the steps and the sections named here without a file are there or in the file its table names.

## Through: slices that do not wait for the merge

An entry with `slicing: through` (the default; `todo edit <id> --slicing none` or the panel makes each slice wait for its merge; read it at every slice) keeps the slice as the unit of review, not of merge: all slices go on one branch, each reviewed on its own range, and the owner merges once.

- **Stage plan.** Each stage is one slice and ends at `size` (more follow, none needs the owner), `gate` (the next needs the owner) or `end`.
- **Names.** The **plan id** of slice 1 is `<branch-id>`, of slice K ≥ 2 `<branch-id>-s<K>`: its plan is `todo-loop-<plan id>.md`, its reviews `todo-loop-<plan id>-review-<name>.md`, wherever `SPEC.md` says `<branch-id>` for a slice's plan or reviews.
- **Slice start.** Before the first developer of slice K ≥ 2, after the base merge (`CONTINUE.md`, "Fresh base"), write `Slice start: <git -C <R> rev-parse HEAD>` under the plan's title; its review reads `<slice start>...HEAD`. A slice with a `**Shots:**` line takes its `before` here too (`SHOTS.md`, "Screenshots").
- **After `APPROVE`**, by the stage's end:
  - `end`: step 6, the note saying `through, slices 1-M, each reviewed`; the owner merges once.
  - `gate`: step 6 with the usual `, slice K of M, after the merge set the status back to open`.
  - `size`: **no `todo review`**. After the commit guard of step 6 (a park when it fails): tick the stage box, `todo note <id> --note "through: slice K of M approved at <short sha>; next: slice K+1"` (the status stays `in progress`), and with the branch still checked out `worker.py auto-pick settle <id>`.
- **Cost cap.** Before a `size` slice hands over, if the entry has a `costCap`: with the branch checked out run `worker.py cost <id> --json`. `over` true: park, `todo stop <id> --reason "parked: cost cap $<cap> reached after slice K of M ($<dollars>)"`, no next slice. The cap is checked only between slices.
- **A fresh conductor per slice.** A `size` slice ends this run and counts as the last of `N`. In a worker `w<k>`: `worker.py queue <k> --add <id> --first --by-loop`, then "End of the run" (it starts `/todo-loop 1 <id>` there). Outside a worker the next slice goes on in this session and counts toward `N`.
- **Continuing** `<id>` with the note `through: slice K of M approved`: no classifier, no claim; switch to `todo/<P><branch-id>`, take the fresh base, start the architect for slice K+1 with the stage plan, then steps 4 to 6.
