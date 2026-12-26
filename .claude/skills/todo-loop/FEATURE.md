# todo-loop: a feature child

A part of `SPEC.md` (next to this file): the terms, the steps and the sections named here without a file are there or in the file its table names.

## Feature: an umbrella worked as one branch by one worker

A **feature** is an umbrella `in progress` on `feature/<umbrella id>` (cut from `<base>`, note `feature on w<k>: ...`) whose open children are queued on that one worker. They are worked one after another, each on top of the one before, so they never conflict with each other; the owner merges the feature into `<base>` once.

- **Who starts it.** Never the loop: `/todo-dispatch` offers it and, after the owner's yes, runs `worker.py feature start <umbrella> <k>`.
- **Is it a child?** `worker.py feature show <id> --json`: `null` is no; else `branch` (`feature/<umbrella>`) and `worker`. A child is taken only in its feature's worker (`w<k>`: the folder's name); any other loop skips it as `in feature <umbrella> on w<k>`.
- **The branch.** Claim with `--base feature/<umbrella>` and cut from its tip. The stub and slice plans start with `Feature child of feature/<umbrella> (umbrella <umbrella>).` "Go to the base" for a child is `git -C <R> switch --detach feature/<umbrella>` (never check the feature branch out: it moves without a checkout).
- **Fresh base** is `fresh-base <id>` as usual; the area's base reaches the feature only by the owner's `worker.py feature update <umbrella>`.
- **The review** reads `feature/<umbrella>...HEAD`.
- **Finish (step 6) after `APPROVE`:** no `todo review`. After the commit guard run `worker.py feature merge <id>`: it merges into the feature without a checkout, closes the child, files its `[followup]` lines, detaches the folder at the new tip, deletes the branch and queues children linked since; after the last child the umbrella goes to `review` (the owner's `/todo-merge <umbrella>`). A refusal (conflict, dirty folder) is "Stopping a task". Report `merged into feature/<umbrella>`.
  - A slice that does not finish the child rewrites its body as step 6 says, then `worker.py feature merge <id> --reopen`: the slice goes into the feature and the child is `open` again, first in this queue. A through `size` slice ends as `THROUGH.md`, "Through" says (no review, the branch stays `in progress`).
  - A deferred child does not hold the umbrella out of review (the command names it; the owner takes it out or closes it before the merge).
- **Busy files.** `candidates` and `meets` count the feature's branch and its children's plans against other workers, never against its own children.
