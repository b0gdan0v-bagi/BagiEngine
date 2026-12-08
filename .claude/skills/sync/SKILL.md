---
name: sync
description: Synchronises this PC with the others through main, one repository per run (per-PC branches bogdanov/<pc>, umbrella engine-pc-branches); no test run (alltests is the owner's own command and the deploy gate). From the engine's checkout - fetches origin (read only), brings the engine commits of the games' engine/ into the engine, merges origin's main into the PC branch, fast-forwards local main and ends with what to push; it moves no game. From a game's root - the game's own branches, its engine/ put on the pointer the game records, and its main, which only takes a pointer on the engine's origin/main (the showcase); `/sync engine` from a game takes a newer engine (the migration, the pointer commit). Also moves a repository onto its branches (adopt). Run ONLY on the owner's explicit command; never offered by another skill or by the loop. Use when the owner says "/sync", "синхронизируй", "сведи компьютеры", "подтяни с других компов", "/sync engine", "обнови движок в игре", "переведи этот компьютер на ветки компьютера".
---

# sync

You are the **conductor** and do everything yourself, no agents. The model (`NEW_GAME.md`, section 1): the engine and every game have `main` (the point where the PCs meet, the only branch deploys and pipelines take) and one branch per PC, `<user>/<pc>` (`bogdanov/macpro`), named by the machine's `git config --global bagi.user` and `bagi.pc` (else `BAGI_USER` and `BAGI_PC` in the environment or the checkout's `.env`; `python3 tools/todo/worker.py names` says which). Work on a PC goes into its branch (by hand, and the loop's `todo/<user>/<pc>/<id>` merged into it); this skill brings it to `main` and `main` back. It is run **only when the owner asks**: no other skill, `todo-loop` or `todo-merge` offers it.

`/sync`, `/sync engine` (from a game) or `/sync adopt`

**Each repository syncs itself**, and the folder it runs in decides which (the helper's `mode`): from the engine's checkout the engine (section "From the engine"), from a game's root that game (section "From a game"). The engine's run moves no game. **A game's `main` is a showcase**: the engine commit it records is always on the engine's `origin/main`, so any PC that takes it finds its engine; a game may stay on an old engine as long as the owner likes and takes a newer one only with `/sync engine`. **No test run** here: `alltests` is the owner's (and the deploy gate's). Never from a worker folder or from a game's `engine/` (the helper refuses).

Terms: `<E>` the engine's main checkout; `<G>` a game's folder (`../BagiEngine-<x>`), carrying the engine as `<G>/engine`; `<P>` the PC branch. The helper is `python3 <E>/tools/sync/pc_sync.py <status|fetch|collect|follow|take|advance|adopt|pushes> [--json] [--repo <G>]` (`tools/sync/CLAUDE.md`): the engine checkout's copy, also from a game (its `engine/` may be older than the helper); a game's run reads the engine only through `engine/` and its origin. It never merges a diverged branch, never pushes and never resets. `<changelog>` is `python3 <E>/tools/changelog/changelog.py`. `<co-author>` is the Co-Authored-By line the conversation gives. Ask the owner in Russian (AskUserQuestion) and report in Russian.

## The fetch that is allowed

`git fetch origin` (the helper's `fetch`) only reads the remote. `git pull`, `git push`, `--force` stay forbidden: pushes are the owner's. From a game it also fetches in `engine/` (the engine's origin). The engine's `collect` fetches **between two folders of this disk** (from each game's `engine/`).

## Adopt: moving a repository onto its branches (`/sync adopt`)

From the engine it makes the engine's `<P>`; from a game, the game's and its `engine/`'s. `pc_sync.py status` first: the PC must have its name (else say the owner sets `git config --global bagi.user` / `bagi.pc` and stop). The repository must stand on `main` or `<P>`, clean: a branch in work is finished or committed first (ask the owner). Then `pc_sync.py fetch` and, when this PC has commits on `main` that origin has not, say so: they stay, the first `/sync` takes them to `main`. `pc_sync.py adopt --json`: `<P>` from `main`, and in a game's `engine/` at the commit it stands on (no pointer moves; the engine work of a game's old `games/<x>` branch then reaches the engine at the engine's next `collect`). A `<P>` that exists already is taken when `main` holds it (fast-forward) or it holds `main` (switched to). A refusal names the repository and why; nothing is forced. Report and offer `/sync`.

## From the engine

1. **Preconditions.** `pc_sync.py status --json` in `<E>`. Its `undecided` lists the game folders beside the engine this PC has not decided on (whether `collect` reads their `engine/`): one AskUserQuestion (per folder `Take part` / `Leave out`), each answer `git -C <E> config --local --add pc-sync.game <folder>` or `pc-sync.exclude`, then `status` again. `changelog_driver` false: `<changelog> install-driver --root <E>`. The engine on `<P>` and clean; a refused engine stops the run. A refused row of `kits` (a game's `engine/` not on `<P>` or not clean) is named and its work is not collected. `origin/<P> has commits <P> lacks` means another clone pushed this PC's branch: stop and ask. No worker session runs (`python3 tools/todo/worker.py list`; a running one: ask the owner whether to go on).
2. **Fetch.** `pc_sync.py fetch --json`. In Russian: `to_take` (what origin's `main` brings), `to_give` (what `main` gets from `<P>`), and per game whether its `engine/` has work the engine lacks (`in_kit` false). Nothing anywhere: say so and end.
3. **Collect.** `pc_sync.py collect --json`. `fast-forward` moved the engine's `<P>`; `diverged` left the game's branch at `refs/sync/<game>`: for each, `git -C <E> merge-tree --write-tree --name-only HEAD refs/sync/<game>` (a non-zero exit is a conflict, except one in exactly `src/Modules/BECore/Utils/EngineVersion.h` and `CHANGELOG.md`, which `settle` takes: report the files, stop, step 6), then `git -C <E> merge --no-ff --no-commit -m "Merge the engine of <game>" -m "<co-author>" refs/sync/<game>`, `<changelog> settle --root <E>`, `git -C <E> commit --no-edit --cleanup=strip` and `git -C <E> update-ref -d refs/sync/<game>`. A failing merge or `settle`: `git -C <E> merge --abort`, stop.
4. **Origin's main**, when `to_take` > 0: the same dry check against `origin/main`, then `git -C <E> merge --no-commit -m "Merge origin/main into <P>" -m "<co-author>" origin/main`, `settle`, commit (a fast-forward leaves no `MERGE_HEAD`: nothing to settle or commit). A conflict stops the run.
5. **Main.** `pc_sync.py advance` (local `main` to `<P>`).
6. **Stopping** (a conflict): nothing is reset; the merges made stay on `<P>` for the owner to look at and `main` stays where it was. Say what stopped and where.
7. **Report** in Russian, short: what came from origin and from the games, what went to `main` (`<old>..<new>`). The games whose `engine/` was collected need the engine's `main` pushed before their own `/sync` can move their `main` (the showcase): say so. The feature branches behind their base (`git -C <E> for-each-ref refs/heads/feature/` with `rev-list --count feature/<id>..<P>` > 0): named with `worker.py feature update <id>`, the owner's. Then `pc_sync.py pushes`: the lines as they are; pushing is the owner's, and the other PCs get it with their next `/sync`.

## From a game

Every helper call is `python3 <E>/tools/sync/pc_sync.py <command> --repo <G>`.

1. **Preconditions.** `status --json`: the game on `<P>` and clean, its `kit` (`engine/`) on `<P>` and clean, and `engine/` on the commit the game records (`commit the pointer` in the problem: an engine change made in the game whose pointer nobody committed: ask the owner whether to commit it, `git -C <G> add engine` and a commit `Update engine pointer` with `<co-author>`, or to stop). Any other refusal stops the run. The pushed-`<P>` case and the worker sessions as from the engine.
2. **Fetch.** `fetch --json` (the game's origin and `engine/`'s). In Russian: `to_take`, `to_give`, `pointer_on_origin`, and of `kit` `behind_origin` (how far the engine's `origin/main` is ahead: only named, `/sync engine` takes it). Nothing anywhere: say so and end.
3. **Origin's main**, when `to_take` > 0: `git -C <G> merge-tree --write-tree --name-only HEAD origin/main`; a conflict in anything but `engine`: report the files, stop. Then `git -C <G> merge --no-edit -m "Merge origin/main into <P>" -m "<co-author>" origin/main`; when it stops on `engine` alone, `follow --json` (it stages the newer side when one holds the other) and `git -C <G> commit --no-edit`; a refusal: `git -C <G> merge --abort`, stop and say `/sync engine` (after the engine's `/sync` and push when the refusal names it).
4. **Follow**: `follow --json`, so `engine/` stands on the commit the merge recorded (git moves the gitlink, not the checkout). A refusal (`engine/` has work that commit lacks, or the commit is not fetched): stop with its text.
5. **Main.** `advance`. `the engine commit ... is not on the engine's origin/main`: `main` stays; say the engine's `main` must be pushed (after the engine's `/sync` when the work is only in `engine/`), then this `/sync` again.
6. **Stopping**: nothing is reset; what was merged or committed stays on `<P>`, `main` stays. Say what stopped and where.
7. **Report** in Russian, short: what came from origin, the pointer if it moved, what went to `main`, how far the engine's `origin/main` is ahead (`/sync engine`), the feature branches behind their base (as from the engine, in `<G>`), then `pushes`.

## Taking a newer engine into a game (`/sync engine`)

From a game's root, after its `/sync` (or with nothing to take from origin). The owner's command only, like `/sync`.

1. `status --json` and `fetch --json` as in "From a game", steps 1 and 2. `kit.on_origin` false (`engine/` has engine work the engine's `origin/main` lacks): stop and say the engine's `/sync`, its push, then here again. `behind_origin` 0: nothing to take, end.
2. Remember `<old>` = `git -C <G> rev-parse HEAD:engine`, then `take --json`: `engine/` fast-forwarded to the engine's `origin/main`.
3. `<changelog> breaking --since <old> --repo <G>/engine` (what the move breaks, each with its `Adapt:` line) into the report; when it lists a `Migration`, `python3 <G>/engine/tools/migrate/migrate.py <G>` (`tools/migrate/CLAUDE.md`: a game's content is never edited by hand). Then `git -C <G> add engine` (and the files the migration rewrote) and one commit `Update engine: <version>` (`<changelog> current --root <G>/engine`) with `<co-author>`. A `Breaking` item the game's code must follow is not fixed here: say so, it is the owner's (or an entry).
4. `advance` and the report as in "From a game": `<old>..<new>` of the pointer with the versions, what `breaking` listed, the migration, then `pushes`. A stop after step 2 leaves `engine/` moved with the pointer uncommitted: say so.

## Rules

- **Never:** `git push`, `git pull`, `--force`, `reset`, `branch -D`, `clean`, `stash`, `--no-verify`, `git submodule update`, a tag, a deploy (deploys are the owner's, from `main` only), resolving a conflict other than the generated files `settle` takes and the pointer case `follow` takes.
- No test run: `alltests` is the owner's own command and the deploy gate; the report never offers one.
- The only writes: the local config of the engine's step 1 and the merge driver, the merges into `<P>`, the helper's fast-forwards, refs and staged pointer, a game's migration and pointer commit. No `todo/*` or `feature/*` branch is merged, cut, moved or deleted here.
- Before the move (no PC name, or no `<P>`) the helper refuses: `/sync adopt` first, in that repository.
