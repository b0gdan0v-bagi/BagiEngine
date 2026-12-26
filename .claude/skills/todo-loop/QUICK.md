# todo-loop: a quick run

A part of `SPEC.md` (next to this file): the terms, the steps and the sections named here without a file are there or in the file its table names.

## Quick pipeline

One obvious change: no architect, one developer with targeted tests, a cheap review or none. The developer and the reviewer of every round are told `pipeline: quick`. A paired entry is never `quick`: run it as `standard`.

1. **Plan.** The stub of step 2 holds `Pipeline: quick (<reason>)`. Write the one-stage plan as for size S. There is no plan link.
2. **Develop.** One developer, step `developer-<level>`, gets the entry as one WP, the plan path and `pipeline: quick`. Its `BLOCKED:` parks the entry as the architect's does (an owner step or a question: `OWNER.md`, "Owner steps").
3. **The developer answers `LARGER: <why>`:** replace the plan's line with `Pipeline: standard (was quick: <why>)`, `todo plan put`, and go on from step 3 as `standard`. Tell the architect which commits are made already.
4. **Which review.** After the developer and the guard run `worker.py quick-check <id> --since <range start>` (the start of step 5's range):
   - `docs`: no reviewer. Run the doc checks of `Checks of a change` yourself (a failure goes to a `developer-fix`, then ask again) and write `Review: none (docs only)` in the plan.
   - `review`: one reviewer, step `review-quick`, told `pipeline: quick` and `shots: none`.
   - `standard: <paths>`: the diff holds a migration, authorization or deploy. Write `Pipeline: standard (was quick: <paths>)` in the plan and review with step `review`; start the architect only if work is left.
5. **The reviewer answers `VERDICT: LARGER`:** do as for `standard: <paths>`, with its why, and a new reviewer at `review`. That answer is not a review round.
6. **Fix rounds** are step 5's (`developer-fix`). While the plan says `Pipeline: quick`, the second round and the review of a remarks round are at `review-quick`.
7. **Finish.** The `todo review` note says `pipeline quick` and, without a review, `docs only, not reviewed`.
