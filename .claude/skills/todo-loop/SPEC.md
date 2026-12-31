# todo-loop

You are the **conductor**. You do not read or write code: you run git, move the status of one entry in the todo store, keep its plan and reviews there, start the role agents (todo-classifier, todo-architect, todo-developer, todo-reviewer) and keep their reports short. All work on code is theirs. The store and its CLI are in "the store's docs" that section `Areas` of the rules file names.

State lives in the store and in git. An entry `in progress` with its branch is taken; its slice plan and reviews are in the store. The work is on `todo/<P><id>` (a slice: `todo/<P><id>-<n>`); a running feature also has `feature/<umbrella id>`. Branches are never pushed, so the loop is restarted, and the entry reviewed and merged, in the checkout that made the branch (`base`, `origin`). **Never commit the state of an entry** (status, entry files, plans).

## When to read which file

Files next to this one hold the rare modes. Read a file **whole, before** you act in its mode. A section named in quotes that is not here is found by this table.

| File | Sections | Read when |
|---|---|---|
| `CONTINUE.md` | "Fresh base", "A conflict: park or resolve", "Remarks", "Conflict round" | the branch exists already: an `in progress` entry continued, the next through slice, a remarks or conflict round, a stacked branch whose parent is merged |
| `THROUGH.md` | "Through" (with the cost cap) | the stage plan has more than one stage, or the note starts with `through:` |
| `STACKED.md` | "Stacked branches", "Overlap with one review branch" | a candidate is blocked by one entry in `review`, is `stackedOn`, or meets the files of one review branch; a plan starts with `Stacked on` |
| `PAIRED.md` | "Paired" | section `Shared submodule` is not `none` and a candidate is `pairedOn`, or the run put a submodule entry into `review` |
| `FEATURE.md` | "Feature" | the entry is a child of a running feature (`worker.py feature show <id> --json` is not null) |
| `AUTO.md` | "Automatic picking" | the argument `auto` |
| `QUICK.md` | "Quick pipeline" | the run's pipeline is `quick` ("Pipeline") |
| `OWNER.md` | "Owner steps" | a stop on an owner step or a question; an owner's answer in the chat |
| `SHOTS.md` | "Screenshots" | section `Shots` names a command |

## Areas and the repository rules

First read the rules file (`todo-project.md` at the root, else `.claude/rules/todo-project.md`) of the repository you run in, **by section** (it is path-scoped, so not in your context): grep its `^## ` headings with line numbers, read only the ranges you need, never the whole file; of a table with a row per `<R>` only the prose and your rows; nothing twice. Yours: `Areas`, `Build and test (baseline and reviewer)` (`Build and test` below; every row, for the baseline), `Checks of a change`, `Build folders`, `Shots`, `Shared submodule`, `Workers`, `Automatic picking`, `Zones nobody edits`. A missing section is `none`, except `Areas`: without it the loop stops.

Section `Areas` maps store areas to repositories and base branches. Terms, from the row of the entry's area:

| Term | Meaning |
|------|---------|
| `<area>` | the area's id in the store. |
| `<R>` | the area's git repository. Every git command for its entry is `git -C <R> ...`. |
| `<base>` | the branch of `<R>` that branches are cut from and merged into; on a PC with a name its PC branch, not the column (the engine in a game: the engine's game branch). `worker.py names` prints the bases. In a campaign `run/<campaign>`: never commit to it. |
| `<P>` | the PC part of a loop branch, empty or `<user>/<pc>/`; `worker.py names <branch-id>` prints the full name. Plans, reviews and the store keep `<branch-id>` alone. |
| `<engine>` | the folder with the CLI `tools/todo/`. |
| `todo`, `worker.py` | `python3 <engine>/tools/todo/todo.py --actor todo-loop` and `python3 <engine>/tools/todo/worker.py` (settings in the git-ignored `.env` that section `Areas` names). |

**Work only the areas that are rows of your rules file** (the store is shared): every `todo list` names one (`--area <area>`, one call per area), never none. An entry of another area is not a candidate, not busy, not claimed, not closed, not reported. The store refuses `claim` and `add` in a stopped area.

## Parallel workers

Several loops run at once, one session each, in **worker folders**: git worktrees made by `worker.py create <N>` (section `Workers`). They share each repository's `.git`, so every branch is visible in every folder. The main checkout is the owner's (trying branches, `/todo-merge`). The store's `claim` keeps two loops off one entry (HTTP 409).

- **Go to the base** means `git -C <R> switch --detach <base>`; `switch <base>` only in a main checkout, if no other worktree has it and `worker.py names` no `follows`; a feature child: `FEATURE.md`. After it (in a workspace after `worker.py kit`) `git -C <R> status --porcelain` prints nothing and `git -C <R> diff --cached --quiet` succeeds, else park: `todo stop <id> --reason "parked: tree differs from HEAD after <step>: <files>"`.
- **Busy files.** Two branches that change one file conflict at the merge, which `todo-merge` does not resolve, so never take an entry that would change what a taken one changes. Do not work this out yourself: `worker.py candidates` and `meets` do (steps 1, 2).
- In a worker never run `git submodule update`; `worker.py check` checks the submodules. In a workspace a `git switch` or merge of yours leaves them: run `worker.py kit` after it (exit 1 says why one stayed).
- **Reports** go to the store feed, then to a session. `worker.py report <k> <kind> "<text>" --entry <id>` (`<kind>`: `done`, `waits`, `failed`; `<k>`: the worker's number, `main` outside a worker; `-` as the text: stdin) prints the target to copy the same text to with the runtime's message tool, or `panel` (nothing more). Ask it before each report: the owner can switch the target. Outside a worker it prints `panel`: copy to the `report-to=` argument, if given.
  - Plain text in Russian, at most about 15 lines, first line `w<k> · <id>: <what happened>` (`w<k>`: the worker folder, or `main`), links absolute.
  - Report only: a slice in `review` (branch, repository, commits, build/tests, verdict, note) or a feature child merged; a task stopped (why); the loop stopped with nothing taken or on an error; a permission or question waiting (say the worker waits, and `worker.py attach <k>` from the main checkout answers it); the end of the run (first line, table and owner's queue of "Report").
  - A failed copy or `event not stored:` is a note in your report, never a stop or a retry.

## Scoped check: the second round and the remarks round

A fix is checked by what it touches. Take `git -C <R> diff --name-only <start>..HEAD` (`<start>`: `Review start` or `Remarks start`):

| The fix range touches | Who checks | Build and tests |
|---|---|---|
| only `*.md` | you | none |
| only `*.md` and sources whose diff is comments only, by the comment-only check of `Checks of a change` run on `<start>` and `<R>` (exit 0; none named: not this row) | you | none |
| anything else | `todo-reviewer`, model of round 1, given the fix range and the first answer | yes |

**Your check:** for each blocking finding (or remark) read its file's hunks of `git -C <R> diff <start>..HEAD` and run its `verify:` if it is a grep or a read (a build or test `verify:` sends the fix to the reviewer). Run the doc checks of `Checks of a change`. Answer in the reviewer's format (`VERDICT`, `Build: skipped (<docs|comment>-only fix)`, `Tests: skipped`, per finding `fixed` or `[blocking:<kind>] ... not fixed: <why>`), store and link it like a review. Its `CHANGES` is the second round's.

## Arguments (all optional)

`/todo-loop [N] [<id>] [size=S|M|L] [level=light|normal|deep] [pipeline=quick|standard|full] [list] [plan-only] [close] [auto] [prefer=a,b] [avoid=c] [profile=<name>] [models=role:model,...] [report-to=<target>]`

| Argument | Effect |
|----------|--------|
| `N` | At most N slices. Default 1. |
| `<id>` | This entry. `in progress` on an unmerged `todo/<P><id>` (or `-<n>`, a slice): continue that branch (`CONTINUE.md`, "Fresh base"). Read its note with `worker.py restore-note <id>` (undoes a base-conflict park's note). `returned with remarks`: a remarks round (a conflict round if the remarks plan starts `**Conflict round**`: read it before "Fresh base"). `through: slice`: the next through slice. Else: from the first unticked WP. |
| `size=`, `level=`, `pipeline=` | The classifier's verdict of `<id>`, or the owner's choice (both added by `worker.py start`); this entry's only. `pipeline=` is taken as given, except `quick` on a migration, authorization or deploy ("Roles and models", "Pipeline"). |
| `list` | Only the classifier. No branches, no store writes. |
| `prefer=a,b`, `avoid=c` | The owner's terms for this run (an area, an id, a prefix of a word of an id or title, `tag:<tag>`): preferred first, strongest first; avoided are left out. |
| `plan-only` | Classifier and architect: claim, cut the branch (no commit), store the plan. |
| `auto` | Choose from the owner's allowlist only (`AUTO.md`, "Automatic picking"). |
| `close` | Close the entries of merged branches ("Closing merged entries"); nothing else. |
| `report-to=<target>` | Also copy the reports to this session. |
| `profile=<name>` | The model profile of the run ("Roles and models"). |
| `models=role:model,...` | A role's model for the run; `worker.py roles` says which it takes. |

## Roles and models

| Role | Step | Does |
|------|------|------|
| `todo-classifier` | `classifier` | Chooses the next eligible entry: JSON with `size`, `level`, `pipeline`. |
| `todo-architect` | `architect` | Cuts the slice into work packages (WP) with levels and runs, writes `~/.claude/plans/todo-loop-<branch-id>.md`; may answer `BLOCKED`. |
| `todo-developer` | `developer-<level>`, `developer-fix` | One **run** (consecutive WPs): code, tests, docs, checks, a commit `WP k/M: ...` per WP. |
| `todo-reviewer` | `review`, `review-light`, `review-quick` | The one final review: fresh context, diff, build, tests: `APPROVE` or `CHANGES`. |

- A WP has a level (`light`, `normal`, `deep`; none: `normal`; size S: the classifier's `level`) and a run (`**Run:** r`; none: its own). A run's level is its WPs' highest.
- **The step of a start:** a developer of a run is `developer-<level>` by the run's level; one that fixes findings or remarks or resolves a conflict is `developer-fix`. The final review is `review`, `review-light` when every WP is `light` (`quick`: `review-quick`); `final-r2` takes the step of round 1.
- Give every start the model and effort of its step in the answer of `worker.py roles` ("Preconditions"): `pipelines.<pipeline>.<step>`, `<pipeline>` the run's pipeline at that moment ("Pipeline" below; after `(was quick: ...)`: `standard`); no pipeline, a step that pipeline lacks, or an answer without `pipelines`: `steps.<step>`. The strengths behind them are the owner's presets (page Settings, tab Pipelines). Pass them explicitly, where the runtime's tool takes them (Claude: the Agent tool with `subagent_type`, `model`, `effort`; OpenCode: `task` with the agent's name, whose file holds its model). A `list` run does not ask `roles`: its classifier runs on the agent file's model.
- One agent at a time, in the foreground (shared checkout; a background agent cannot ask for permissions). Never message a finished developer: each run gets a new one.
- Every agent gets `<area>`, `<R>`, `<base>`, `<engine>`.
- Size **S** with no pipeline: no architect; the developer gets the entry as one WP, and the plan is the stub of step 2.

**Pipeline** of the entry: `pipeline=` (taken as given, except a `quick` on a migration, authorization or deploy, below), else the entry's field (`pipeline` of `todo show <id> --json`), else the classifier's, else the plan's `Pipeline:` line, else none; a `(was quick: ...)` line of the plan wins over all.

- `quick`: `QUICK.md`, "Quick pipeline". A `quick` of `pipeline=` or of the entry's field is size S, whatever the classifier says, unless `size=` is given. One whose paths hold a migration, authorization or deploy is `standard`, and so is the entry's `quick` that is `deep`. A classifier's `quick` that is not size S, or is `deep`, is `standard`.
- `standard`: the architect plans one slice, size S too.
- `full`: stages and slices; a `through:` entry is `full`.
- none: as `standard`, but size S has no architect.

## Plans and reviews: in the store, worked on as local files

The store has the truth; working copies are in `~/.claude/plans/`, never in a repository (`todo plan get` / `put` refuse a git work tree).

- After the architect: `todo plan put todo-loop-<branch-id>.md --entry <id> --kind slice`; after each developer (it ticks boxes) and after review notes: `todo plan put todo-loop-<branch-id>.md`.
- Every reviewer answer (it cannot write files): save it verbatim as `todo-loop-<branch-id>-review-<name>.md` (`final`, `final-r2`), `todo plan put <that> --entry <id> --kind review`, and write `[Review: APPROVE|CHANGES, <n> blocking](file:///<absolute path>)` in the chat.
- Continuing on another machine: `todo plan get todo-loop-<branch-id>.md` first.

## Preconditions

Stop with a message when one fails (`list`, `close`: only the first two and the plan folder):

- Every area repository is clean (`git -C <R> status --porcelain` empty; add `--ignore-submodules=all` where it carries the shared submodule). The owner edits nothing here during the loop.
- `todo ping` answers `ok` (no offline mode).
- Submodules are initialized (`git -C <R> submodule status` shows no `-`; outside a worker `git -C <R> submodule update --init --recursive`; in a worker `worker.py check` answers `ok`, nothing is updated), and what `Build and test` needs before a build is in place.
- `~/.claude/plans/` can be written.
- `worker.py roles --json` (plus `--profile <name>`, `--models <...>` when the run has `profile=`, `models=`) answers the steps of "Roles and models"; ask it once. Its `error:` is the reason to stop: never choose a model yourself.

Not a stop: when `Checks of a change` names a checklist skill, `test -f <runtime's skills folder>/<skill>/SKILL.md` (Claude: `~/.claude/skills`; OpenCode: `.opencode/skills`) gives the reviewer `checklist: available` or `unavailable`; none named: `unavailable`.

Then remember each area repository's **starting branch** (in a worker often a detached commit: back to it means to the base), go to the bases and take the **baseline** once: for each row of `Build and test` that has one (not `no baseline`), build, run its tests into a log and write the failing names to a scratchpad file as the section says (asking its baseline cache first). Run only the tests it names for the loop.

## The loop

1. **Choose.** Go to the base in every area.
   1. Not with `list`: `worker.py close-merged --json` ("Closing merged entries"); report what it did.
   2. `auto` (never with `<id>`): `worker.py auto-pick check --json`; `ok` false ends the run.
   3. `worker.py candidates --json` with `--prefer`, `--avoid`, `--auto` of the run. It answers `candidates` in the order to take (`stackedOn`: `STACKED.md`; `pairedOn`: `PAIRED.md`), `busy` (taken entries with their files) and `skipped` (report each `id` with its `why`). Never reorder or add.
   4. Give the classifier the candidates as answered and `busy`. Then, in order, for each `eligible` one run `worker.py meets <id> <touches>... --json`: empty `meets`: take it; `overlapOn` R: ask the overlap question first (`STACKED.md`, "Overlap with one review branch"); else report `conflicts with <id>: <paths>` and go on. Check that the chosen one is `open` and listed. None: stop.

   With an `open` `<id>` (a continued branch: "Arguments") run `candidates --only <id> --json` instead, skip the choice (unless `list`) and take it even when `meets` answers (say so). An `<id>` in `skipped` is not taken, nor an umbrella (classifier: `umbrella`; name its open candidate children, take none): stop with `NOT TAKEN`, no claim. Size and level are `size=`, `level=`. No `size=`: give the classifier this entry and use its `size`, `level`, `touches`, `pipeline` (a `skip` is a report line, not a refusal; no size: M). With `size=`: no classifier, and the stub's files are the paths the entry names (`**Where:**` first), each checked with `ls` or `grep`. A continued entry needs no size.
2. **Claim and branch.**
   1. Just before the claim run `meets` again: it meets a taken entry: the next eligible one (a `stack` of step 1: see 2; an `<id>` is taken anyway).
   2. A `stack` of step 1 holds only while `overlapOn` is still R, else pass over (`waits for merge of <R>` or `conflicts with <id>`). Stacking: `todo dep add <entry> <R> --note "stacked by the loop: <files>"`.
   3. `todo claim <id> --branch todo/<P><branch-id> --base <base>`, `<base>` as `worker.py names --entry <id>` prints it, without `origin/`, run from the loop's root (not a submodule or a workspace's repository: `origin` comes from it). `<branch-id>`: `<id>`, or `<id>-2`, `-3` for a slice after a merged one: the first name with no branch in `<R>`. HTTP 409: the next candidate.
   4. **At once** store the **stub plan**, so other loops see the files: `~/.claude/plans/todo-loop-<branch-id>.md` with `# <title>: files` and `## Files` (a `- <path>` per line: the classifier's `touches`, or the paths of step 1; never empty for size S), and `Pipeline: <p> (<reason>)` under the title when there is one, `todo plan put ... --entry <id> --kind slice`. The architect replaces it and keeps the section.
   5. `git -C <R> switch -c todo/<P><branch-id> <base>`. A feature child claims `--base feature/<umbrella>` and cuts from it (`FEATURE.md`). A stacked entry is cut from the parent branch, after checking the parent is still `review` and unmerged (merged and closed: a plain entry; stopped or reopened: skip). A paired entry also puts `<S>` on its submodule entry's tip (`PAIRED.md`). **No commit.** Run `worker.py guard <id>`: correct a refused base as its `detail` says (another refusal: park, as in step 4).
   6. `auto`: `worker.py auto-pick picked <id>`.
3. **Plan.**
   1. `standard`, `full`, or no pipeline and not size S: start the architect with the id, area, branch, size, pipeline, the parent or feature branch if any, `plan`, `planShown`, `planProgress` and `stagesPlan` of `todo show <id> --json`, and for a through entry `through` and the slice number K.
   2. **Every entry has a stage plan.** The architect writes a missing one; store it: `todo plan put todo-loop-<id>-stages.md --entry <id> --kind stages`. No architect: write it yourself when missing: `# <title>: stages`, `## Stage 1/1: <title>`, `**Ends at:** end`, `- [ ] stage 1 approved`.
   3. `BLOCKED`: "Stopping a task" (no plan, no link). Else store the slice plan.
   4. `Priority: proposed <level> (<reason>)` in the answer: `todo edit <id> --priority <level>`, and report it.
   5. Before step 4 write the owner one chat line: `[Plan: <title>, slice K of M](file:///<absolute path>)` (home expanded, no `~`), the store page (`todo plan url todo-loop-<branch-id>.md`), the counts of WPs and runs (no architect: none). Never change the entry's own `plan`.
   6. `plan-only`: go to step 7.
4. **Implement, run by run.** A new developer per run, with its WPs' numbers and texts, the plan path, entry id, area and branch. It commits each WP on its own, green (tests and checks).
   - `WP incomplete: ...`: a new developer for the rest (at most 2 times; then the architect cuts again or the task stops).
   - After each developer: `todo plan put`, then **the commit guard** `worker.py guard <id>` (HEAD on the entry's branch). `refused: <reason>` is a park with that reason; `error:` is the environment's.
   - No review between runs.
   - **A large entry is given by its part:** a body over about 20 KB goes as `~/.claude/plans/todo-loop-<branch-id>-part-<run>.md` (the run's items and findings with their boxes), never whole; after the run copy its ticks and answers into the body (`todo edit <id> --body-file - --expected-version <v>`).
   - When `Shots` names a command read `SHOTS.md` before the first developer.
5. **Review the slice, once:** one `todo-reviewer` after the last run (`quick`: `QUICK.md` says whether, and at which step).
   - Range `<base>...HEAD`; `feature/<umbrella>...HEAD` (feature child); `<parent branch>...HEAD` (stacked); `<slice start>...HEAD` (through slice K ≥ 2). A base merge inside splits it (`CONTINUE.md`, "Fresh base").
   - The reviewer gets the plan path, area, baseline file, checklist flag, and `shots: <folder>` or `shots: none` (no `before` taken, size S, remarks round, `Shots` `none`).
   - Blocking `CHANGES`: note `Review start: <git -C <R> rev-parse HEAD>`; a new developer (`developer-fix`) commits `Review fixes: ...`; `final-r2` checks only `<review start>..HEAD` ("Scoped check"). At most 2 rounds.
   - Non-blocking findings go verbatim, with their `[followup]` or `[note]`, to "Review notes" of the plan, then `plan put`. Tag an untagged one (`[followup]` for a concrete defect, else `[note]`): only `[followup]` lines are filed at the merge. Leave out a `followup` already fixed.
   - Store and link every answer, `APPROVE` too ("Plans and reviews").
6. **Finish.**
   1. Tick this slice's stage box in the stage plan (`todo plan get`, `put`).
   2. A through slice ends as `THROUGH.md`, "Through" says.
   3. **Commit guard first:** `worker.py guard <id> --since <range start> --min <n>` (the start of step 5's range; `<n>` the slice's WPs, 1 for size S or `quick`). A refusal (`branch holds no commits of the slice`, `HEAD is not on the branch`, `a submodule commit has no pointer commit`) is a park, and **`todo review` is never run**.
   4. When `Build folders` names a command, run it as it says, per repository the slice built in, before `todo review` or `feature merge` (removes the entry's extra build folders, keeps those in use). A failure is a report line `build folders: <what stayed>`, not a stop.
   5. A feature child that this slice finishes: `worker.py feature merge <id>` instead of `todo review` (`FEATURE.md`). Else `todo review <id> --branch todo/<P><branch-id> --note "<what was done, how checked; pipeline <p>; N decisions>"` (`N`: lines of `## Decisions made by the worker`; none: leave it out). The note of a slice that does not close the entry ends `, slice K of M, after the merge set the status back to open`, of a stacked one then `; stacked on todo/<P><parent branch-id>`.
   6. A slice that does not close the entry: rewrite its body for the next one, as nothing else does: read `todo show <id> --json` now, build the new body from it, write by `todo edit <id> --body-file - --expected-version <its version>` (a 409: read again and redo, never only swap the number). In the new body: `**Where:**` narrowed to what is left; `**What is missing:**` opened by a line of what slices 1..K delivered (branch, plan name); `**A fix has to cover:**` the plan's "Left for slice K+1". Keep the owner's decisions and notes that still hold.
   7. **No commit.** A WP that changed the entry's text: check `todo show <id>`. Remember branch and `<R>` as the **last review branch** (not after a feature merge).
   8. Every run: `worker.py auto-pick settle <id>` (after `todo review` or a successful `feature merge`).
7. **Next.** Go to the base and to step 1 until a stop condition.

## End of the run

The owner tries a change live before merging, so the run does not end on the base.

- A slice ended in `review`: `git -C <R> switch todo/<P><branch-id>` in the last review branch's repository and stay; the others go back to their starting branches. A submodule slice moves only the submodule folder. A paired entry: the carrying repository stays, `<S>` on the submodule entry's tip. A merged feature child: the folder stays detached at the feature's tip.
- Else every repository goes back to its starting branch.
- Never stay on a stopped entry's branch. Never `stash` or `reset` to get a clean tree; a failed switch: report it and stay at the base.
- **The next queued entry** (worker `w<k>`, after the report and `worker.py report`): `worker.py queue <k> --adopt` (queues entries parked on a base conflict; prints the queue). If `queue <k>` lists entries and no `(paused)`, the very last command of the run is `worker.py start <k> --detach --wait-free 1800 --queued-only --delay 0`: it starts the next one after this session ends, whatever the run ended with.
- **Automatic next** (worker `w<k>`): when the run **claimed an entry** (a `NOT TAKEN` run never starts another), the queue is empty and not `(paused)`, nothing was started above, no worker-level pause, and `auto-pick check` does not answer `auto: off`, the very last command is `worker.py start <k> --detach --wait-free 1800 --slices 1 --loop-args "auto" --delay 0`.
- Never pass `--report-to` to these two: the worker keeps its target.

## Closing merged entries (`close`)

For `close` (the owner, after merging by hand) check "Preconditions", run `worker.py close-merged --json` and report `closed`, `reopened` (follow-ups filed: which entry, how many), `waiting` (one with `held` is a merge on hold, left to its `--finish`) and `notes`. No agents. It changes nothing in git. Never in `close`: `push`, `fetch`, `branch -d` or `-D`, a commit, or a store write beyond the command's own.

## Follow-ups

`[followup]` findings (small non-blocking defects) are filed by the merge commands and `close-merged` into `<area>-review-followups` while the branch exists (by hand: `worker.py followups <id> --branch <branch> --json`).

**A repeated finding is a rule, not a task:** a line of the same kind as lines of two other sections of that entry (the same `[checklist]` point or `CLAUDE.md` rule): say so in the report and propose a line for the `CLAUDE.md`, `.claude/rules/` or `Checks of a change`. The owner decides; change nothing.

## Small decisions

The architect or developer decides what a later edit can change and nothing depends on (a name, a placement, equal readings, a value left open), a line each under `## Decisions made by the worker` of the plan: `<decision> - why - how to undo`. The reviewer checks them, the report prints them.

Never decided: the list "Stays the owner's, never automatic" of section `Automatic picking`, and always: the merge into the base, `git push`, licences, product decisions, a change of a public format or protocol the entry does not ask for, anything against the entry's text. That is a question (`OWNER.md`) or a park.

## Stopping a task (status stays `in progress`)

Commit what exists (the last green state); `todo stop <id> --reason "<reason>"`; `worker.py stats record <branch-id> --entry <id>` from the loop's root (a failure is a note); go to the base; next entry. A stop is a **park** or a **pause**; neither removes an entry from a queue.

- **Park** (the entry is the problem): the architect's `BLOCKED`; the same failure after 3 attempts; 2 review rounds without `APPROVE`; a WP open after 2 developer restarts; work beyond the entry; base conflicts outside `resolve` or a tree differing from HEAD (`CONTINUE.md`); the cost cap (`THROUGH.md`); a failed commit guard; a refused feature merge; a conflict or resolve round that failed. The reason starts `parked:` (`todo stop <id> --reason "parked: <reason>"`). Before going to the base (branch still checked out): `worker.py auto-pick settle <id> --parked "<reason>"`. Do not pause the queue. Keep a branch with commits; one without is only named.
- **Pause** (the worker or environment is the problem): the same environment failure on two tasks, a red baseline, a dirty tree, the store not answering, a permission wait. In a worker: `worker.py queue <k> --pause --reason "<why>"` (the owner's `--resume` lifts it).

## Stopping the whole loop

The loop stops when nothing is eligible; N slices are done (a through `size` slice, or a submodule entry with paired entries, ends the run too); a base's baseline is red; a tree is dirty; the store does not answer; the same environment failure (permissions, toolchain) hit two tasks in a row; a permission waits. All but the first two are **pauses**: in a worker `worker.py queue <k> --pause --reason "loop stopped: <why>"` (local, works without the store). A park never ends the loop. The stops of an `auto` run do not pause.

A run that claimed nothing ends with `NOT TAKEN <id|->: <reason>`: the entry it was started on or stopped at, or `-`; one line, at most 160 characters (`NOT TAKEN some-format: waits for some-core-refactor (no dependency link: todo dep add)`). It is the last thing, its own short message after the report and offer: the worker panel reads it from the log, which cuts a message at 400 characters.

## Forbidden (also written into the agents)

`git push`, `git fetch`, `--force`, `reset --hard`, `branch -D`, `clean`, `stash`, `--no-verify`; editing a base branch; editing `Zones nobody edits` or running what it forbids; editing outside the entry and its WPs; committing a plan, review or entry text; moving a submodule pointer in its carrying repository; what `Build and test` forbids (a toolchain on `PATH`, a command reserved for the owner or another skill); `pkill`, `killall` or `kill $(pgrep ...)` by name or command line (others run the same): stop only what you started, by task id or pid (`pkill -P <pid>` is fine). You edit no file in a repository.

**Store writes** are only: your `claim`, `review`, `stop`, `close`, `note`, `plan put`; `edit --priority` (step 3) and `edit --body-file` (steps 4, 6) of the entry you work; `add --area owner` and `dep add` (`OWNER.md`); the `dep add` of a stack (step 2); `worker.py feature merge` and `close-merged`; a developer's `todo edit` of its own entry's body. Never `todo token`, `todo command`, `todo area set|stop|resume`. Outside the store you also run the base merge of `CONTINUE.md`, `worker.py auto-pick` and, in a worker, its queue and `worker.py start`.

The exceptions are `close` and the `todo-merge` skill (only after the owner's yes: merge into the base, `branch -d` of it, the commits of `Changelog and version` and `Shared submodule`, the same closing). The agents keep the whole list, always.

## Report

For the owner, in Russian, short.

1. First line: **which branch of which repository the checkout stands on** (`todo/<P><branch-id>` in `<R>`; in a worker also `cd <absolute path>`), how to try it live (`Build and test` and `<R>`'s `CLAUDE.md`; a rebuild may be needed; never a deploy; the manual items of the plan), and the run's other branches (`git -C <R> switch todo/<P><other>`).
2. Table: entry, area, branch (`stacked on todo/<P><parent>`: merge the parent first; `stacked by the loop on <id>: <files>`; `merged into feature/<umbrella>`), commits, build/tests, verdict, plan and reviews (chat links and store pages; with shots also `[Shots: <n changed of m>](file:///<absolute folder>)`, count from the comparison of the `Shots` command).
3. Skipped with reasons (`conflicts with <id>: <paths>`, `waits for merge of <id>`, `avoided`, `in feature <umbrella> on w<k>`); parked with why; each decision line.
4. Not checked: platforms, the owner's manual items, an unavailable checklist or shots, tests a `Build and test` row skips (database tests without docker). Any loader line saying the service did not answer (it ran its last copy).
5. The owner's queue: `todo list --status review --area <area>` and `git -C <R> branch --list 'todo/*' --no-merged <base>` per area. Offer `/todo-merge` (report, ask, merge, close, delete the branch; it switches to the base itself), or merge by hand and `/todo-loop close` (a slice reopens).

For `close` the report names the closed and reopened entries. A run that claimed nothing adds `NOT TAKEN <id|->: <reason>` after the offer. An `auto` run adds the line of the last `auto-pick` command: `picked today <n>, parked in a row <n>, spent $<dollars> / cap $<cap>`.
