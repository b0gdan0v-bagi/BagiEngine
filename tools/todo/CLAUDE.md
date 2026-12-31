# tools/todo

The command line of the **todo store**: the source of truth for the todo entries of every area (the engine, each game), their status, the roadmap stages, the plans and the reviews. The store, its service and its pages live in the owner's private BagiTodo repository and its instance; **nothing of it is in git here** (no entry files, status commits or plans). This folder holds only the **loader** of the command line, which the service hands out:

```
bagitodo_cli.py   the loader (stdlib, Python 3.10+): asks the service for the current version, downloads and checks it, runs it
todo.py           three lines: bagitodo_cli.run("todo.py")    -- the entries, plans, dependencies, areas
worker.py         three lines: bagitodo_cli.run("worker.py")  -- the worker folders of parallel todo-loop runs
buildslots.py     three lines: bagitodo_cli.run("buildslots.py")  -- the allocator of C++ build jobs (the pools reach only the sessions and CMake builds of a checkout hooked up by `install`)
tests/            the engine's own pytest of these scripts without a store (.venv/bin/python -m pytest tools/todo/tests)
```

The files are copied as they are from the loader of BagiTodo (`loader/` there) and are public code: no address, no token, no private name. Skills, rules, agents and the Todo Workers panel call `tools/todo/todo.py` and `tools/todo/worker.py` as scripts only; never import or read anything else of this folder. The full reference is BagiTodo's `docs/reference/`.

## The loader

Each run asks the service for its version, downloads an unseen one into the cache (sha256 and a smoke run checked) and runs the script with the same arguments. The answer is trusted for a minute; when the service does not answer, the last version that ran is used after a line on stderr (with none yet, it is an error). `BAGITODO_CLI_PIN=<version>` runs that cached version without asking. Updating the loader is a copy of BagiTodo's `loader/` again, never an edit here. Downloads, resume, staging and cache cleanup: BagiTodo `docs/reference/origin.md`, "Where this repository comes from and where it goes".

## Settings

- `TODO_API_URL` (the service, no `/api/v1`) and `TODO_API_TOKEN`: from the environment, then `--env-file`, then the first `.env` from the current folder upwards that has `TODO_API_URL` (git-ignored; `.env.example`), then the sign-in `todo.py login` saved (`TODO_LOGIN_FILE`, default `~/.config/bagitodo/login.json`). A `.env` with `TODO_API_URL` always wins over the sign-in. The token is the checkout's own, limited to its areas; it is never printed or committed.
- `BAGITODO_CACHE`: the cache of the downloaded versions (default `~/.cache/bagitodo`, owner-only: it holds code that runs).
- `TODO_ACTOR` (or `--actor`) names the writer in the history (default `cli`).
- Every accepted write rewrites the signal file `TODO_CHANGED_FILE` (default `~/.claude/todo/changed.json`), so a viewer (the Todo Workers panel) reads the store again at once.

## A new contributor

A person the owner approved in BagiTodo (page Settings, People) needs no `.env`: `python3 tools/todo/todo.py login https://<todo address>` (in a game `engine/tools/todo/todo.py`), then `todo.py ping`. `login` (a Google sign-in) saves the sign-in for every checkout of the machine; `logout` revokes it. The loader runs `login` itself, before any download. `CI/setup_venv.*` offers `login` at the end of its run and never handles the token.

The engine's editor does the same sign-in from its Todo tab (`src/Widgets/Todo/CLAUDE.md`, "The sign-in in the editor"), so a person with a downloaded editor needs no Python: the token goes into the editor's own `todo-login.json`, never into the CLI's `login.json` (which stays the command line's; the tab can import it).

## Without the store

A clone with no settings, token or answering service stays usable. Configure, build and `ctest` never call the store; a tool that needs it falls back, or ends with one line that names its local alternative where it has one. The loader never starts `login` by itself.

| What | With no store | With a token without the area |
|------|---------------|-------------------------------|
| configure, build, `ctest` | no call | no call |
| `tools/runlog/runlog.py build\|test` (`tools/runlog/CLAUDE.md`) | queued in a detached process, nothing waits; with no settings nothing is recorded | the same |
| `tools/changelog/changelog.py` | no call: `add` without `--version` takes the number from the version header | the same |
| the job pool (`buildslots.py install`) | optional; without it the parallelism is the default | the same |
| `todo.py`, `worker.py`, `buildslots.py` | the cached copy runs after a warning, and what needs the service fails; with no copy, one `error:` line, exit 1 | `add` goes to the area's inbox; what the token may not see is refused or answers as missing |
| `perf` (`tools/perf/CLAUDE.md`) | measures with no baseline; an update needs `--baseline-file` | finds no baseline; an update stops before measuring, naming `--env-file` and `--baseline-file` |
| `alltests` (`tools/alltests/CLAUDE.md`) | the result is recorded, the entries become drafts | a first failure goes to the area's inbox; a refused write becomes a draft |
| skills `qa`, `qa-loop` | as `dry`: nothing filed; `qa-loop` keeps its seed log in a local file | a bug goes to the area's inbox, unreadable to this token |

## The data

Every field and its rules: BagiTodo `docs/reference/data.md`, "The data". What an engine agent must know:

- **Area**: one todo list with its roadmap stages, `engine` and one per game; changing one is the owner's step.
- **Entry**: `id` is letters, digits, `_`, `-`, unique over every area. `branch` is `todo/<P><branch-id>` while taken (`<P>`: `todo-loop/SPEC.md`); `base` and `origin` are set by `claim --base` and go with the branch. `version` makes `edit --expected-version` refuse a stale write. `edit --body-file` replaces the whole body and needs `--expected-version`, the old body and the version from one `show <id> --json` (a 409: read again and redo); `history <id> --bodies` shows the earlier texts. `slicing` is `through` by default (one branch, one merge, `todo-loop/THROUGH.md` "Through") or `none`. `pipeline` is `quick`, `standard` or `full`; unset, the classifier picks (`todo-loop/SPEC.md`, "Roles and models"). An open entry that stands in a queue is shown as `queued`, while its `status` stays `open`. `priority` (`now`, `high`, `normal`, `low`, unset orders as `normal`) is the owner's; an agent may only propose one. A finished entry is `closed`, never deleted. The summary is the `**What is missing**` / `**What is wrong**` paragraph of the body.
- **Inbox**: every area has one. A token files into an area it does not hold with a plain `add <id> --area <area>` (no `--stage`, no `--priority`); the entry waits in that inbox and the filing token cannot read it back, so look for a duplicate first. `add --inbox` files there even into a held area. Only the owner and the area's own tokens read it (`list --inbox`); `claim` or `edit <id> --inbox no` takes it out. The loop and the dispatcher take an area's inbox first (`todo-loop/SPEC.md`, step 1). There is no area `inbox`: never `--area inbox --for-area`.
- **Dependency**: "`A` is blocked by `B`", between entries of any areas; the store refuses a self link, an unknown id and a cycle (409). `A` is `blocked` while a blocker is not `closed`. The loop takes only unblocked entries, except one whose only open blocker waits in `review` on a branch of this checkout: it is stacked on or paired with it (`todo-loop/STACKED.md`, "Stacked branches"; `todo-loop/PAIRED.md`, "Paired"). So a link waits for the blocker's work, not its merge; a part doable before the blocker is a note in the body, not a link.
- **Tag**: a theme (`editor`, `artgen`), one vocabulary over the store. `add` / `edit --tag` take only existing tags (`tag list`), `--new-tag` makes one; rename, merge and delete are the owner's. `todo-dispatch` and the loop take `prefer=tag:<tag>` / `avoid=tag:<tag>`.
- **Plan**: markdown under a bare file name (`todo-loop-<branch-id>.md`); its progress is its `- [ ]` / `- [x]` lines outside code fences.

## Plans never go into git

A plan's working copy is in `~/.claude/plans/` (outside every repository), its truth in the store. `plan get` / `plan put` refuse a file inside a git work tree; `plan put` takes a bare name in `~/.claude/plans/`. The repositories also ignore `.claude/plans/`, `*.plan.md` and `todo-export/`, and the loop's reviewer blocks a commit that holds a plan, a review or an entry file.

## Commands

`todo.py --help`, `worker.py --help` and `<command> --help` give the details; the full list is BagiTodo `docs/reference/commands.md`, "Commands". `claim` is the one winner of a race (409 when taken); `export --out DIR` is a backup outside git. Exit codes: 0, 1 (settings, network, a guard), 2 (the store refused: 404, 409, 422). `--json` works before or after the command.

**The version counter** (`engine-version` by default) numbers the engine over every PC branch and worker. `version next --bump minor|patch --entry <id>` is atomic and keyed by the entry: a repeat returns the same number, another bump for that entry is a 409. A number given is never taken back, so `next` is never run to try it out (a forecast reads `version get`). MAJOR moves only by the owner's `version set`. On any non-zero exit there is no number and none is made up locally. How a number reaches the changelog: `tools/changelog/CLAUDE.md`.

## Workers (worker.py)

Several loops at once, each in a **worker folder**, made from the main checkout (the loop's rules: `.claude/skills/todo-loop/SPEC.md`, "Parallel workers"; every subcommand and the state files: BagiTodo `docs/reference/workers.md`, "Workers (worker.py)"):

```bash
python3 tools/todo/worker.py create 3      # <parent>/<name>.workers/w1..w3; --base, --preset, --no-configure
python3 tools/todo/worker.py list          # branch, cleanliness, session of each; --json [--store] [--activity] [--usage]: the panel
```


- **Worktrees, not clones:** one shared `.git`, so a worker's branch is at once in the main checkout (tried and merged there). A worker stands detached at its base; the main checkout holds the base branch.
- **In a game:** the worker's `engine/` is a worktree of the main checkout's engine module. **Never run `git submodule update` in a worker**: it writes the worker's path into the shared `core.worktree` and breaks the main `engine/` (`create` sets `submodule.engine.update=none`, `check --fix` repairs it).
- **A worker's `.env` is its own,** not a link: `create` takes the store's address, the PC name and `WORKER_TODO_API_TOKEN` (the worker's `TODO_API_TOKEN`; a token the owner issues for the checkout's areas only) from the main checkout's `.env`, and `check` refuses anything else in it. The engine's keys (`ENGINE_SITE_UPLOAD_TOKEN`, `RAILWAY_TOKEN`, `BAGI_APK_*`) are never copied into it, though the publishing scripts run from a worker still read them from the main checkout's (`tools/web/DEPLOY.md`). The rest: BagiTodo `docs/reference/workers.md`.
- **Shared by symlink:** `.claude/settings.local.json` (git-ignored and personal: the shared permissions are in `.claude/settings.json`), `.venv` / `engine/.venv`. On Windows a tracked link whose target was missing at checkout becomes a *file* symlink and the skill does not load; `create`, `update`, `start` and `check --fix` remake it.
- **Builds:** each worker has its own `build/`; `create` and every session set `ENGINE_CCACHE_BASE_DIR=<the parent of the main checkout>` (the owner's value wins), so every checkout and preset shares hits (`cmake/BagiCompilerCache.cmake`).
- **Sessions:** `start` runs `/todo-loop N` as a background session only in workers whose session has finished; a folder Claude Code does not trust yet needs one `run <k>` first.
- **Keep-awake:** a `SessionStart` hook of `.claude/settings.json` runs `worker.py awake-hold` only in a worker folder; it must be its own hook entry, since the CLI takes the session as the parent past exactly one shell. The owner allows or forbids it (`worker.py agent keep-awake`).
- **Queues.** `start --queued-only` takes the first *takeable* entry of the worker's queue (the loop's stacked/paired rule; blocked ones stay), a paused queue starts nothing. The machine agent (`worker.py agent`) also starts the head of a free worker's queue, so a queue runs without the panel; the start mark lets only one of the two start. After 4 entries in a row without the owner the queue pauses. `remarks <id>` stores a `remarks` plan and queues the entry first on the worker holding its branch. The rules of a run (pauses, `NOT TAKEN`, overlap, stacking): `.claude/skills/todo-loop/SPEC.md` and `STACKED.md` beside it.
- **Quick merge** (`merge <id>`) is `/todo-merge` after the owner's yes (`.claude/skills/todo-merge/SKILL.md`); it refuses a conflict, never builds, never pushes.
- **A base conflict:** `queue [k] --on-conflict park|resolve` sets whether a worker's loop parks on it (default) or resolves it (`todo-loop/CONTINUE.md`, "A conflict: park or resolve"); a resolving worker also takes over entries parked on one. `conflict-round <id>` sends a branch in review that conflicts with its base back to its worker (what `todo-merge` runs after its yes).
- **Branches of another checkout:** branches are never pushed to a remote and are merged where they were taken, except between PCs set up as peers (`worker.py peers`): a follower (`peers attach`, run on the conductor) starts new work from the conductor's branch, and the conductor's `merge` fetches the follower's branch and takes only the reviewed commit (`reviewSha`). BagiTodo `docs/reference/peers.md`.
- **Campaigns** (runs over several PCs led by the service, `todo.py campaign`): an entry of one works from `run/<campaign>` (`worker.py names --entry <id>`), only the run merges it and the loop takes it only by name. BagiTodo `docs/reference/campaigns.md`.
- **State files** live outside every repository (`~/.claude/todo/`).
- **`/todo-loop 1 auto`** is what a worker with an empty queue starts at the end of a run: it picks only from the allowlist of the rules file (`## Automatic picking`, off by default) and stops at a limit; deleting `auto-pick.json` of the state folder `worker.py state` prints clears the stop after two parks.

## The Todo Workers panel (VS Code)

The extension `bagiengine.todo-workers` lives in BagiApp (`vscode/todo-workers/`): a change of it is an entry of the area `app`, never a file here. The service does not hand out its `.vsix`: the owner takes it from the builds page or packs it, and installs it by hand (that folder's `README.md`, "Install"). The panel reads this folder's scripts (`worker.py list --json`, `buildslots.py status --json`): renaming or removing one empties the rows it feeds. The editor's Todo panel (`src/Widgets/Todo/CLAUDE.md`, "The Workers tab") reads the same `worker.py list --json --store --usage`, so renaming a key or a flag empties its Workers tab too. Its sign-in asks the service's `login/start` and `login/poll` (the keys `url`, `code`, `secret`, `expiresIn`, `interval`, `token`, `name`): renaming one of them or an endpoint breaks that sign-in the same way.
