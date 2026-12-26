# todo-loop: stacked branches

A part of `SPEC.md` (next to this file): the terms, the steps and the sections named here without a file are there or in the file its table names.

## Stacked branches

A blocker is closed only after its merge, so the loop may take an entry whose blocker is done but not merged and cut its branch from the blocker's: a **stacked** entry on its **parent** branch.

- **When.** `worker.py candidates` decides (`stackedOn`): an `open` entry whose only open blocker is in `review`, unmerged, of the same area. Anything else stays `blocked by <ids>`. One level only.
- **The branch.** `git -C <R> switch -c todo/<P><branch-id> <parent branch>` (works while another worker holds the parent). The claim still names `--base <base>`: it is merged into the base after its parent. The stub and slice plans start with `Stacked on todo/<P><parent branch-id> (entry <parent id>): merge that first.`
- **The range.** The review reads `<parent branch>...HEAD`. After the parent is merged the branch takes the base (`CONTINUE.md`, "Fresh base") and reads `<base>...HEAD`.
- **The parent changes later:** never rebase the stacked branch. It gets the rest with the base once the parent is merged; until then it takes no base merge.
- **The note.** `todo review` ends its note with `; stacked on todo/<P><parent branch-id>`.
- **From the queue.** A queue start can make the link itself (`stacked by the queue: <files>`, `worker.py`); treat the entry as any stacked one.
- **By the loop.** A free candidate that meets one branch in `review` gets the overlap question below; on `stack` step 2 makes the link `todo dep add <entry> <parent> --note "stacked by the loop: <files>"`, and it is an ordinary stacked entry. Report it as `stacked by the loop on <parent id>: <files>`. A link stays until the owner's `todo dep rm`.

**Overlap with one review branch.** `worker.py meets <id> <touches>... --json` answers `overlapOn: R` for an **overlap candidate**: its paths meet one entry only, R, in `review`, that it could be stacked on; other meetings are `conflicts with <id>: <paths>`. When the walk of step 1 reaches one (nothing before it was takeable), start the classifier with the **overlap question** of `todo-classifier.md` ("Overlap with a review branch"): the entry's `id`, `title`, summary and `touches`; R's `id`, `title` and `statusNote`; the files both name (`files` of `meets`); the shared files of section `Workers`. It answers `{"overlap": {"id", "decision", "on", "reason"}}`. At most 3 questions in a step 1; further overlap candidates are passed over without one.

- `stack`: take it as `stacked on <R>`; step 2 makes the link once its checks hold, then claims. It keeps its place in the order.
- `wait`, a refusal, or an answer that is not that JSON for that `id` and `on`: pass over, report `waits for merge of <R>`, look at the next. Write nothing.

With an `<id>` argument never ask: take the entry even when it meets busy files.
