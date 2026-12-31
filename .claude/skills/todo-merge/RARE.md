# todo-merge: the rare paths

Read by section, only the one a trigger of `SKILL.md` names. The terms and the rules of `SKILL.md` hold here too.

## Without an argument

Also when the argument names no entry. `todo list --status review --area <area> --json` for each area of section `Areas`, only those (the store holds other repositories' entries too). Candidates: entries whose `branch` is in `git -C <R> branch --list 'todo/*' 'feature/*' --no-merged <base>` of their area. An unmerged branch that is no candidate (its entry stopped `in progress`, or open) is only named, with its `statusLine`; an entry in review whose branch is merged already is named as waiting for `/todo-loop close`.

- **Stacked** (`statusNote` ends `stacked on <parent branch>`): a candidate only when the parent is merged (gone, or in `--merged <base>`), else `waits for <parent branch>`: merging it first brings the parent's commits in unreviewed and under the wrong entry.
- **Open blocker** (a `blockedBy` not `closed`): `waits for <id>`. A **paired** entry waits for the entry of the shared submodule it was built on; that one is merged first, its pointer commit is what the paired entry was built on.

One candidate is taken as is; several go to the owner in one AskUserQuestion (area, title, branch, the note of the status); none: say "nothing to merge" and stop. An argument that is no candidate stops with the reason (no such branch, already merged, not in `review`, a parent or blocker not merged: name it).

## Conflict round

First: conflicts in exactly the generated files section `Changelog and version` names (the base moved and both sides carry a fragment) are none. Do what that section says (for example install its merge driver, idempotent) and the dry run again, so the driver takes them (`worker.py conflict-round` refuses a round for such files alone while their driver is not set up).

Otherwise nothing is merged. Print, in Russian, the report of `SKILL.md` cut to what the owner decides on: the entry, the branch, the conflicting files, where to try it, that the base moved. One AskUserQuestion: `Send back to the worker (conflict round)` / `No`.

- `No`: stop, after switching back any repository you switched.
- Yes: `worker.py conflict-round <id> --json`. It writes the text of the round (for a stacked branch whose parent is merged since, with the line on the parent's commits), stores it as a remarks plan, sets the entry back to `in progress`, queues it and starts its worker. Report the answer as it is (`plan`, `worker`, `started`), a refusal or an error too. A failed start is no error of the command: `started` is false and the answer carries its `startError`. With `worker` null or `started` false (the entry is `in progress` then) the plan is stored all the same and the owner starts the round (the panel of `worker.py`, or `/todo-loop <id>`). Then switch back and stop: no merge, close, delete or changelog. The entry returns to `review` with the note `conflict round: <files> resolved`; the next `/todo-merge` takes it.

## Another PC

`from` in the dry run: the branch was made on that machine, which follows this PC. `worker.py merge` fetches it and merges the reviewed `commit`; the other PC leaves and deletes its branch by itself.

- `fetched` true: there is no local branch yet. Every `git` command on `<branch>` before the merge (the report's diff, `grep`) takes `commit` instead, and to try it: `git -C <repo> switch --detach <commit>`.
- Refused because the branch moved after its review, or the PC does not answer: say it and stop. The refusal names `--commit <sha>` for a review that names no commit: show the owner that commit and pass it only after their yes to it.
- "Conflict round": the answer has `machine` and `command` instead of `plan` and `worker`: that PC runs the round. Report both.
- "Merge by hand": with `fetched`, first `git -C <R> branch <branch> <commit>` (a merge given up leaves it, the next try takes it), and no step 10: the sessions of the branch are on the other PC, which writes the record.

## Feature

`feature/<umbrella id>`: the entry is the umbrella, a candidate like any in review. Its children are closed already, each merged into the feature by its loop after `APPROVE`. Add them to the report: `git -C <R> log --first-parent --oneline <base>..<branch>`. The close closes the umbrella, the branch is deleted as any other.

## Screenshots

For the report: if `~/.claude/plans/todo-loop-<branch-id>-shots/` exists (a through entry: also `todo-loop-<branch-id>-s*-shots/`), give the folder as a `file://` link, the summary section `Shots` says its tool writes there and the changed pairs. The pictures are for the owner's eyes: do not open them. A folder that is not on this machine (the plans folder is local) is one line, not an error.

## Changelog and version

The section says per area what a merge writes besides the merge commit (for example a changelog fragment and a version number from the store's counter) and how: the generated files of a conflict, the draft and the forecast, the question, the merge step, the commit, the name and the listing of the pointer commit. It is **on** when it names the entry's area and its conditions hold on `<base>` (look once); otherwise one line in the report and no changelog step.

On: remember the branch each repository stands on, then `git -C <R> switch <base>` for its looks and dry runs (the one change before the answer); `No` and a conflict round end by switching back.

- **Report:** the draft, the dry run and the forecast the section describes; the draft is written to the scratchpad and printed. A forecast is called a forecast, a number is given only after the owner's yes; a refusal of the dry run is shown as it is and the draft fixed first.
- **Question:** after the full answer, the further question the section names (for example the bump: the proposed one first, the other as the alternative). `Merge only` writes no fragment, and none is written before the merge or without that answer.
- **Commit** (RARE.md, "Merge by hand", step 7): the draft with the owner's corrections, as the section says, typically a number from the store's counter, the tool's files and one commit on `<base>` with the Co-Authored-By line the conversation gives, nothing else staged. A failure stops this step only, with its message (the merge and the close stay; say what to rerun or fix by hand); a number is never made up locally.

## Merge by hand

For changelog on, a shared submodule (`pointer`) and `Merge only`: `worker.py merge` writes no changelog and would commit the pointer before the version commit. First every area repository you touch is clean (`git -C <R> status --porcelain`; one that carries a shared submodule with `--ignore-submodules=all`) and `todo ping` answers, else stop; remember the branch each stands on.

1. **Merge** on `<base>` (`git -C <R> switch <base>`): `git -C <R> merge --no-ff -m "Merge branch '<branch>'" -m "<the Co-Authored-By line the conversation gives>" <branch>`. When the base moved and `Changelog and version` names a merge step for that: merge with `--no-commit`, run the step, then `git -C <R> commit --no-edit --cleanup=strip`.
2. Conflicts, and the dry run had `appends`: `worker.py stitch --repo <R>` (writes and stages only those docs; it refuses any other conflict and writes nothing), then `git -C <R> commit` with the same two `-m`; name the stitched files.
3. Any other failure, or `stitch` or the merge step refuses: `git -C <R> merge --abort`, switch back to the remembered branches, report, stop.
4. In a workspace first `worker.py kit` (`git merge` moves a submodule's pointer, not the submodule). Base moved: build and run the tests of the `<R>` row of section `Build and test` on the result. Red: name the failing tests and stop before the close; leave the merge commit (no reset, the owner decides).

`Merge only` ends here: report it, the entry stays in review and the branch stays.

5. **Close:** `todo close <id>`; with `reopen`, `todo close <id> --reopen`. This entry only: others that wait to be closed are named and left.
6. **Follow-ups**, while the branch exists: `worker.py followups <id> --branch <branch> --json` (`null`: none).
7. **Changelog commit**, when on (RARE.md, "Changelog and version"): after the close and before the delete, so it sits on the merged `<base>` and before the pointer commit.
8. **Delete the branch.** One checked out in a worker folder (`git -C <R> worktree list --porcelain`; for a submodule's area the worker's submodule folder): when `git status --porcelain` there is empty, `git -C <worktree> switch --detach <base>`, else leave the branch and say which folder holds it. Then `git -C <R> branch -d <branch>`; on a failure report it and leave the branch.
9. **Pointer** (an area section `Shared submodule` names): the submodule stands on the merged `<base>` (and the version commit). In the carrying repository, as the section says: `<old>` = `git rev-parse HEAD:<submodule>` before `git add <submodule>`; one commit named as the section says (with the version when there is one) and the Co-Authored-By line, on the branch that repository stands on (say so when it is not its base, and still commit only the pointer); then the listing the section names since `<old>` (what the move breaks), into the report. Nothing else is staged. The pointer never moves before the merge, nor to a commit outside `<base>`.
10. `worker.py stats record <branch-id> --entry <id>`, **after** the delete (the changed lines are read from the merge commit). Not for a `feature/` branch. A failure is a note.
11. When the root has workers (`worker.py list` names some): `worker.py kick --merged <id>`; name what started and what was skipped; a failure is a note.

Then steps 3 and 4 of `SKILL.md`, "After the yes", the report also with the version commit and the version (or why there is none) and the pointer commit with its listing.

## Perf sentinel

Only after the full answer. The line "The sentinel (`todo-merge`)" of `.claude/rules/perf-project.md`: `off` skips, `always` runs, `ask` (the default) is one AskUserQuestion `Run the fast perf set` / `Skip`. It runs the fast subset on the merge (after the pointer commit, so the carrying repository is measured with the merged submodule) with the runner and the perf skill that file names (for example `python3 <engine>/tools/perf/perf.py --fast --json <scratchpad>/sentinel-<branch-id>.json`; the perf skill's step 1 first: a busy machine is reported, not measured).

Exit 0: one line with the verdicts. Exit 1: report the error. Exit 3: repeat the regressed benchmarks once (`--only <names> --repetitions 10 --no-build`); if they still regress, file an entry through the `todo-add` steps: id `perf-<branch-id>` (`-2` if taken), the area of the merged entry, title `Perf regression after merging <branch>`, a body with the merge commit, the baseline commit, the machine and per regressed metric the mean ± half-width, the baseline mean and the change, ending with the investigate command that file names (for example "investigate: `/perf-investigate <benchmark>`"). The sentinel never reverts, never updates the baseline and never blocks: the merge stays.
