# todo-loop: a branch that exists already

A part of `SPEC.md` (next to this file): the terms, the steps and the sections named here without a file are there or in the file its table names.

## Fresh base: a continued branch takes in the base

Before any work on a branch that exists already (the next through slice, a remarks round, a continued `in progress` branch, a stacked branch whose parent is merged since), switch to it, run `worker.py guard <id>` (a refused base: as `SPEC.md` step 2.5) and then `worker.py fresh-base <id> --trailer "Co-Authored-By: <the line the conversation gives>"`. It merges the entry's base into the branch when the base moved (never a rebase; a feature child's base is `feature/<umbrella>`):

| Answer | What you do |
|---|---|
| `current`, `merged` | go on |
| `stacked` | go on without the base: the parent is not merged yet (`STACKED.md`) |
| `conflicts (park)` | no merge is made: `todo stop <id> --reason "parked: base <base> conflicts: <files>"` |
| `conflicts (resolve)` | a resolve round, below |
| `mismatch` | index or tree differs from HEAD: `todo stop <id> --reason "parked: tree differs from HEAD after <step>: <files>"`. Never `reset`, `stash`, `clean` or `restore` out of it |

A `kit` list in an answer: a submodule could not follow its pointer; name it in the report. An `error:` line is the environment's, not the entry's. A paired branch takes the carrying repository's base; its `<S>` stays on E's tip. A conflict that `todo-merge` found is its own round ("Conflict round"): read the remarks plan's first line before running this section.

Write `Slice start` and `Remarks start` after the base merge, so no review range holds the base's commits. If a base merge `M` comes after a recorded start (a stopped slice continued later), the review reads `<start>...M^1` and `M...HEAD`; the reviewer's build and tests check `M` itself.

### A conflict: park or resolve

`fresh-base` answers `resolve` in a worker set so at that moment (`worker.py queue --on-conflict`), else `park`. With `resolve`:

1. Note `<start>`: `git -C <R> rev-parse HEAD`, before the merge.
2. Do steps 2 and 3 of "Conflict round" without a remarks plan: tell the developer and reviewer it is a conflict round and give the conflicting files, `<base>`, `<start>` (it stands for `<remarks start>`) and the newest slice plan. Reviews: `todo-loop-<branch-id>-review-conflict-<n>.md`, at most 2 rounds. A developer that gives up after 2 restarts, or no `APPROVE` after 2 rounds: `todo stop <id> --reason "parked: conflict round: <files> not resolved"`. No resolving worker takes that one over.
3. Run `fresh-base <id>` again (`current`, or the `mismatch` park), then go on.

At most 2 resolve rounds from claiming or continuing an entry to its review or stop; a third conflict is the "not resolved" park. The report and the `todo review` note (before any slice or `stacked on` suffix) name `base conflicts resolved: <files>`.

## Remarks: a review branch sent back

The owner sends a `review` entry back (`worker.py remarks <id> --file <F>`, or the panel): the remarks are the plan `todo-loop-<branch-id>-remarks-<n>.md` (kind `remarks`), the entry is `in progress` with the note `returned with remarks, round <n> (<plan>); was: <the review note>`, first in the queue of the worker that holds its branch. A loop with its `<id>`:

1. No classifier, claim or architect. Read the remarks first (`todo plan get <plan> --stdout`, `<plan>` from `statusNote`): the first line says whether this is a conflict round, which runs no "Fresh base" of its own. Else switch to `todo/<P><branch-id>`, take the fresh base and note `Remarks start: <git -C <R> rev-parse HEAD>`.
2. One developer (`developer-fix`) gets the remarks as its findings, the newest slice plan and the remarks file; it commits `Remarks fixes: <what>`.
3. Check `<remarks start>..HEAD` as "Scoped check" says (is each remark done, nothing else broken): docs or comments only, you check; else step 5's reviewer on `<remarks start>...HEAD`. Reviews: `todo-loop-<branch-id>-review-remarks-<n>.md`.
4. Step 6, `todo review` with the note `remarks round <n> fixed: <one line>`, then the suffix of the `was:` note (`, slice K of M, after the merge ...`, `; stacked on ...`).

### Conflict round

A remarks plan whose first line is `**Conflict round**` comes from `todo-merge` (its `RARE.md`, "Conflict round") when its dry check of the merge found conflicts; `/todo-loop <id>` of such an entry is the same round. It is not new work (`AUTO.md`, "Not new work"). It differs from other remarks rounds:

1. Switch to `todo/<P><branch-id>`, note `Remarks start: <git -C <R> rev-parse HEAD>` (the remarks name the files). Run `worker.py fresh-base <id> --check` (it writes nothing):
   - `current`: no merge and no developer; the round is the reviewer's build and tests of HEAD (step 4 waives the commit count);
   - `clean`: run `fresh-base <id>` as "Fresh base" says; the round is that one commit (no developer; the reviewer only builds and tests);
   - `conflicts`, `park` and `resolve` alike: they go to the developer;
   - `mismatch`: the park of "Fresh base".
2. One developer (`developer-fix`) gets the conflicting files, `<base>`, `<remarks start>`, the remarks plan and the newest slice plan, and merges the base as its role file says (never `reset`, `branch -f`, or `checkout --theirs`/`--ours` of an unread file). A conflict it cannot resolve: `git merge --abort` and `WP incomplete`; after 2 restarts `todo stop <id> --reason "parked: conflict round: <files> not resolved"`. Then `worker.py guard <id>`.
3. The reviewer (`review`; at most 2 rounds; reviews `...-review-remarks-<n>.md`) reads the resolution, not `<remarks start>...HEAD` (that holds the base's own commits), as its role file says. A resolution that drops a side's change blocks.
4. Step 6, after `fresh-base <id>` again (`current` or `merged`: go on; new conflicts: "A conflict: park or resolve") and `worker.py guard <id> --since <remarks start> --min 1`. Then `todo review` with the note `conflict round: <files> resolved` (`conflict round: <base> merged cleanly`, `conflict round: <base> already in the branch` for the first two cases of step 1), then the suffix of the `was:` note.
