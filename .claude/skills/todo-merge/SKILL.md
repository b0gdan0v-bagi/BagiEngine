---
name: todo-merge
model: sonnet
description: Merges a reviewed todo/<P><id> or feature/<id> branch of todo-loop into its base, after a short report and only on the owner's yes; a branch that conflicts goes back to its worker. Use when the user asks to merge a todo branch or accept the loop's result, says "смержи ветку" or "todo-merge", or wants a report before merging.
---

# todo-merge

You are the **conductor**: no agents. One branch `todo/<P><branch-id>` (or `feature/<umbrella id>`) whose entry is in `review`: report, **ask**, only then touch the base.

`/todo-merge [<id or branch>]`

## Terms

- The rules file is `todo-project.md` at the root, else `.claude/rules/todo-project.md`. **Read it by section:** `grep -n '^## '`, then only the ranges of `Areas`, `Shots`, `Changelog and version` and `Shared submodule`; never the whole file or what is in context. `Build and test` only when the base moved, only the rows of `<R>`. A missing section is `none`; without `Areas` stop. `todo-loop/SPEC.md` is not read.
- From `Areas`: `<area>`, `<R>` (repository), `<base>` (on a PC with a name its own branch: take the dry run's `base`), `<P>` (the PC part of a branch), `<engine>`. `todo` is `python3 <engine>/tools/todo/todo.py --actor todo-merge`, `worker.py` is `python3 <engine>/tools/todo/worker.py`.
- The rare paths, `.claude/skills/todo-merge/RARE.md`, are read by section the same way:

| Trigger | Section |
|---|---|
| no argument, or no entry for it | RARE.md, "Without an argument" |
| `conflicts` in the dry run | RARE.md, "Conflict round" |
| a `feature/` branch | RARE.md, "Feature" |
| `Shots` is not `none` | RARE.md, "Screenshots" |
| `Changelog and version` names the entry's area | RARE.md, "Changelog and version" and RARE.md, "Merge by hand" |
| `pointer` true, or `Merge only` | RARE.md, "Merge by hand" |
| `.claude/rules/perf-project.md`, after the merge | RARE.md, "Perf sentinel" |

## Before the answer

Run in the root `Areas` names, not a worker folder. No `git switch` and no write yet.

1. **The entry id** is the argument, or a branch's last segment; when `todo show` of it has not that branch, drop the `-<n>` slice suffix. Still none: RARE.md, "Without an argument".
2. **Dry run:** `worker.py merge <id> --dry-run --json`. Say a refusal or `problems` and stop (the owner stops a loop on the branch; name the worker). A `note` with `stacked on <branch>` whose branch exists outside `base`: stop, the parent is merged first. `conflicts`: go to RARE.md, "Conflict round".
3. **Report** in Russian, short, before the question:
   - title, area, branch, where to try it: `heldBy`, else `git -C <repo> switch <branch>`;
   - `reopen`: warn that the merge returns the entry to `open`, not closed;
   - what was done and checked (`note`), `commits`, `stat`, and 2-4 own lines from the commit subjects and the diff of the main non-test files, never the whole diff of a big branch;
   - `appends` (shared docs the merge stitches), `moved` (the base moved), `warnings`; no changelog for this area: one line;
   - from the slice plan (`todo plan get todo-loop-<branch-id>.md --stdout`; a through entry also its `-s<K>` plans, `todo plan list --entry <id> --kind slice`), only `| awk '/^## /{p=/^## (Review notes|Left for the owner)/} p'`: the "Review notes" (`[followup]` lines apart: they go to `<area>-review-followups`) and what the owner checks by hand; link `todo plan url todo-loop-<branch-id>.md`;
   - decisions: dated decision paragraphs of the body (`todo show <id>`; "Decided by the owner", "Owner decision", "Taken over"), one line each (date, what it decides), and where a replaced policy is still stated (`git -C <repo> grep` in the `*.md` at `<branch>`: `file:line`; titles of open entries: the id), or `none`. Never a stop.
4. **Ask** one AskUserQuestion: `Merge + close + delete branch` (`pointer`: `+ move the pointer of <submodule>/`) / `Merge only (no close, the branch stays)` / `No`. `No` changes nothing.

## After the yes

A trigger for RARE.md, "Merge by hand" replaces steps 1-3.

1. `worker.py merge <id> --json --trailer "<the Co-Authored-By line the conversation gives>"` merges `--no-ff`, stitches, closes or reopens, files follow-ups, detaches the worker, deletes the branch, starts idle workers. On failure report it and stop.
2. When `moved`, instead: `worker.py merge <id> --hold --json --trailer "..."`, then build and run the tests of the `<R>` row of `Build and test` in `<repo>` (in the background if longer than the Bash timeout). Green: `worker.py merge <id> --finish --json --trailer "..."`. Red: name the failing tests, leave the merge commit (no reset) and the entry in review (`--finish` after a fix), stop.
3. `worker.py stats record <branch-id> --entry <id>` prints the cost (weighted tokens, dollars). A failure is a note.
4. Follow-ups filed: when the rolling entry has lines of their kind in two other sections (the same checklist point or `CLAUDE.md` rule), propose a rule for a `CLAUDE.md`, a rules file or section `Checks of a change`; change nothing.
5. **Report** in Russian: first `unblocked` and the branches stacked on this one (`stacked on <branch>`: mergeable now); the merge commit; the entry `closed`, or `open` for the next slice; follow-ups (entry, lines, or `skipped`); the cost line; deleted or not; build and tests ran or not; the detached worker folder; the kick's `started` and `skipped`; `notes`; the checkout is on `<base>`. Name the others of `todo list --status review --area <area>`: a merged one waits for `/todo-loop close`, the rest get their own dry check (a conflict is a round). `git push` is the owner's.

## Forbidden

`git push`, `fetch`, `--force`, `reset --hard`, `branch -D`, `clean`, `stash`, `--no-verify`; resolving conflicts; editing code or any file beyond what `worker.py` and RARE.md write; a write to the store other than theirs; a merge of an entry not in `review`; any change before the answer, except the `worker.py remarks` of a conflict round after its own yes.
