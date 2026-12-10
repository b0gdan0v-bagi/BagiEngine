# tools/todo

The command line of the **todo store**: the source of truth for the todo entries of every area (the engine, each game), their status, the roadmap stages, the plans and the reviews. The store, its service and its pages live in the owner's private BagiTodo repository and its instance; **nothing of it is in git here** (no entry files, status commits or plans). This folder holds only the **loader** of the command line, which the service hands out:

```
bagitodo_cli.py   the loader (stdlib, Python 3.10+): asks the service for the current version, downloads and checks it, runs it
todo.py           three lines: bagitodo_cli.run("todo.py")    -- the entries, plans, dependencies, areas
worker.py         three lines: bagitodo_cli.run("worker.py")  -- the worker folders of parallel todo-loop runs
buildslots.py     three lines: bagitodo_cli.run("buildslots.py")  -- the allocator of C++ build jobs (the pools reach only the sessions and CMake builds of a checkout hooked up by `install`)
tests/            the engine's own pytest of these scripts without a store (.venv/bin/python -m pytest tools/todo/tests)
```

The files are copied as they are from the loader of BagiTodo (`loader/` there) and are public code: no address, no token, no private name. Skills, rules, agents and the Todo Workers panel call `tools/todo/todo.py` and `tools/todo/worker.py` as scripts only; never import or read anything else of this folder.

## The loader

Each run asks the service `GET /api/v1/cli?layout=tree` for the version it hands out (the relative paths and sha256 of its files, subfolders included; a path that leaves the version's folder is refused before any download; an answer without the tree layout is taken as a flat list of names), downloads a version it has not seen (`GET /api/v1/cli/<path>?layout=tree`, gzip asked, since the service's egress is paid) into the cache, checks every hash, runs a smoke check of the new version (`python -I`, every file imported, a file of a package by its dotted name, 15 s; a failure keeps `current` on the old version with one warning and retries later) and runs the script with the same arguments. `BAGITODO_CLI_PIN=<version>` runs that version from the cache without asking the service. The answer is trusted for a minute. When the service does not answer, the last version that ran is used, with a line on stderr; with none yet, it is an error. A download goes into `.<version>-partial` and is resumed when a caller's timeout cut it short (the files whose hash matches stay); before it the time of the check is renewed, so the calls of the next minute run the last copy instead of starting the download again. Versions unused for two weeks are removed, a staging folder untouched for an hour too. Updating the loader itself is a copy of BagiTodo's `loader/` again.

## Settings

- `TODO_API_URL` (the service, no `/api/v1`) and `TODO_API_TOKEN`: from the environment, then `--env-file`, then the first `.env` from the current folder upwards that has `TODO_API_URL` (git-ignored; `.env.example`), then, when neither is set, the sign-in `todo.py login` saved (`TODO_LOGIN_FILE`, default `~/.config/bagitodo/login.json`, readable by its owner only). The token of a `.env` is the checkout's own, limited to its areas, and issued by the owner; it is never printed or committed. A `.env` with `TODO_API_URL` always wins over the sign-in, so the owner's checkouts change nothing.

## A new contributor

A person the owner approved in BagiTodo (page Settings, People) needs no `.env` for the todo store:

```bash
git clone --recurse-submodules <the repository>
python3 tools/todo/todo.py login https://<todo address>   # the address from the owner; in a game: engine/tools/todo/todo.py
python3 tools/todo/todo.py ping
```

`CI/setup_venv.*` offers this `login` at the end of its run (it never handles the token). `login` prints a page and a code (and opens the browser; `--no-browser` does not): sign in with Google there and allow the code. The address and the token are saved in `~/.config/bagitodo/login.json` for every checkout of this machine; `todo.py logout` revokes the token and forgets it. `login` is run by the loader itself, before any download.
- `BAGITODO_CACHE`: the cache of the downloaded versions (default `~/.cache/bagitodo`, readable by its owner only: it holds code that runs).
- `TODO_ACTOR` (or `--actor`) names the writer in the history (`todo-loop`, `owner`, ...; default `cli`).
- Every accepted write also rewrites the signal file `TODO_CHANGED_FILE` (default `~/.claude/todo/changed.json`), so a viewer (the Todo Workers panel) reads the store again at once.

## Without the store

A clone with no settings, token or answering service stays usable. Configure, build and `ctest` never call the store; a tool that needs it falls back, or ends with one line that names its local alternative where it has one. The loader never starts `login` by itself: only the typed `todo.py login` does.

| What | With no store | With a token without the area |
|------|---------------|-------------------------------|
| configure, build, `ctest` | no call | no call |
| `tools/runlog/runlog.py build\|test` (`tools/runlog/CLAUDE.md`) | the run is queued in a detached process, nothing waits; with no settings nothing is recorded | the same |
| `tools/changelog/changelog.py` | no call: `add` without `--version` takes the number from the version header | the same |
| the job pool (`buildslots.py install`) | optional; without it the parallelism is the default | the same |
| `todo.py`, `worker.py` (`stats` too), `buildslots.py` | the cached copy runs after a warning line, and what needs the service fails; with no copy, one `error:` line, exit 1 | `add` goes to the area's inbox ("The data"); what the token may not see is refused or answers as missing |
| `perf` (`tools/perf/CLAUDE.md`) | a run measures with no baseline; an update needs `--baseline-file` | a run finds no baseline; an update stops before measuring, naming `--env-file` and `--baseline-file` |
| `alltests` (`tools/alltests/CLAUDE.md`) | the result is recorded, the entries become drafts | a first failure goes to the area's inbox; a write the store refuses becomes a draft |
| skills `qa`, `qa-loop` | as `dry`: nothing filed; `qa-loop` keeps its seed log in a local file | a bug goes to the area's inbox, where this token cannot read it back |

## The data

- **Area** (`todo.py area list|set`): one todo list with its roadmap stages. `engine` and one per game. An area is a setting of the shared store: changing it is the owner's step.
- **Entry**: `id` (letters, digits, `_`, `-`; unique over every area), `area`, `title`, `body` (markdown, no title line), `status` (`open`, `in progress`, `review`, `deferred`, `closed`), `statusNote`, `branch` (`todo/<P><branch-id>` while taken, `<P>` of `todo-loop/SKILL.md`), `base` and `origin` (set by `claim --base`: the base branch and the checkout that made the branch; they go with the branch), `stage`, `plan` (the owner's plan), `version` (`edit --expected-version` refuses a stale write), `slicing` (`through`, the default of `add`: one branch, one merge, `todo-loop/SKILL.md` "Through"; none: each slice waits for its merge), `costCap`, `priority` (`now`, `high`, `normal`, `low` or unset, which orders as `normal`; the owner's, an agent may propose one). A finished entry is `closed`, not deleted. The summary is the `**What is missing**` / `**What is wrong**` paragraph of the body.
- **Inbox**: every area has one. Any token files into an area it does not hold with a plain `add <id> --area <area>` (no `--stage`, no `--priority`: that area's owner or loop sets them); the entry waits in that area's inbox (`inbox: true`, `[inbox]` in `list`) and the filing token cannot read it back. `add --inbox` puts it there even when the token holds the area. Only the owner and the area's own tokens read it (`list --inbox`); a `claim` takes it out, by hand `edit <id> --inbox no`. The loop and the dispatcher take an area's inbox entries first (`todo-loop/SKILL.md`, step 1). There is no area `inbox`: never file with `--area inbox --for-area`.
- **Dependency**: "`A` is blocked by `B`" with an optional note, between any two entries of any areas. The store refuses a link to itself, an unknown id and a cycle (409). An entry is `blocked` while one of its blockers is not `closed`; a closed blocker keeps its link as history. Every entry's JSON carries `blockedBy`, `blocks` and `blocked`. The loop takes only unblocked entries (`todo-loop/SKILL.md`, step 1), except one whose only open blocker waits in `review` on a branch of this checkout: it is stacked on, or paired with, that branch ("Stacked branches", "Paired"). So a link is a wait for the blocker's work, not for its merge; a part that can be done before the blocker is a note in the body, not a link.
- **Tag**: a theme of an entry (`editor`, `artgen`), several per entry, one vocabulary over the whole store; `a-z`, `0-9`, `-`. `tag list` shows them with their counts; `add` / `edit --tag a,b` takes only tags the store holds (an unknown one is refused with the nearest), `--new-tag <name>` makes one; `edit --untag`. Rename, merge and delete are the owner's (`tag rename|delete`). `todo-dispatch` and the loop take `prefer=tag:<tag>` / `avoid=tag:<tag>`.
- **Plan**: a markdown text with a bare file name (`todo-loop-<branch-id>.md`), a kind (`owner`, `slice`, `review`, `stages`: the stage plan of a through entry, `remarks`: the owner's remarks a review branch goes back with) and usually an entry. Its progress is its `- [ ]` / `- [x]` lines outside code fences.
- **Events**: every write with its actor; `todo.py history <id>`.

## Plans never go into git

Agents read and write plans as files, so a plan has a local working copy in `~/.claude/plans/` (outside every repository) and its truth in the store. `plan get` writes and `plan put` reads a file **only outside a git work tree** (else it refuses); `plan put` takes the bare name of a file in `~/.claude/plans/`. The repositories ignore `.claude/plans/`, `*.plan.md` and `todo-export/` as a second guard, and the reviewer of the loop blocks a commit that holds a plan, a review or an entry file.

## Commands

`todo.py --help`, `worker.py --help` and `<command> --help` give the details.

```bash
python3 tools/todo/todo.py ping                                   # the service and the token
python3 tools/todo/todo.py list [--area A] [--status S,..] [--priority P,..] [--inbox] [--all] [--ready|--blocked] [--json]
python3 tools/todo/todo.py show <id> [--json]                     # the entry as markdown
python3 tools/todo/todo.py add <id> --area A --title T [--stage N] [--priority P] [--inbox] [--slicing through|none] [--body-file F|-]
python3 tools/todo/todo.py edit <id> [--title] [--body-file F|-] [--stage N|none] [--priority P|none] [--plan NAME|none] [--status S] [--slicing through|none] [--cost-cap D|none] [--expected-version V]
python3 tools/todo/todo.py note <id> --note "..."                 # the status note alone (a through slice approved)
python3 tools/todo/todo.py claim <id> --branch todo/<P><branch-id> [--base B]  # open -> in progress (409 when taken: one winner)
python3 tools/todo/todo.py review <id> --branch todo/<P><branch-id> --note "what was done, how it was checked"
python3 tools/todo/todo.py stop <id> --reason "..."               # stays in progress, "stopped: ..."
python3 tools/todo/todo.py close <id> [--reopen]                  # after the merge; --reopen: the next slice
python3 tools/todo/todo.py plan get|put|list|url|delete ...       # files in ~/.claude/plans/ by default
python3 tools/todo/todo.py history <id>
python3 tools/todo/todo.py dep add|rm|list|graph ...              # <id> waits until each blocker is closed
python3 tools/todo/todo.py dashboard [--area A]                   # the address of the pages
python3 tools/todo/todo.py export --out DIR                       # a backup outside git, old file format
python3 tools/todo/todo.py stats list [--area A] [--since YYYY-MM] [--entry ID]  # the entry cost records, newest first
python3 tools/todo/todo.py stats report [--area A] [--since YYYY-MM]  # per area and month: cost, role shares, reviews
python3 tools/todo/todo.py version get [--counter C]              # the counter and the numbers it gave
python3 tools/todo/todo.py version next --bump minor|patch --entry <id> [--counter C]  # prints the number alone
python3 tools/todo/todo.py version set <v> --expected <old|none>  # the owner's token only
```

Exit codes: 0, 1 (settings, network, a guard), 2 (the store refused: 404, 409, 422). `--json` works before or after the command.

**The version counter** (`engine-version` by default) numbers the engine over every PC branch and worker, so no two entries share a number. `next` is atomic and keyed by the entry: a repeat with the same bump returns the same number, another bump for that entry is a 409. A number given is never taken back, so `next` is never run to try it out; a forecast reads `get`. `minor` resets PATCH to 0; MAJOR moves only by the owner's `set`. On any non-zero exit there is no number and none is made up locally. `tools/changelog/CLAUDE.md` says how a number reaches the changelog.

## Workers (worker.py)

Several loops at once, each in a **worker folder** (the loop's own rules: `.claude/skills/todo-loop/SKILL.md`, "Parallel workers"). From the main checkout:

```bash
python3 tools/todo/worker.py create 3      # <parent>/<name>.workers/w1..w3; --base, --preset, --no-configure
python3 tools/todo/worker.py list          # branch, cleanliness, session of each; --json [--store] [--activity] [--usage]: the panel
python3 tools/todo/worker.py check [--fix] # the shared config and the Windows links (below) of every worker
python3 tools/todo/worker.py start         # /todo-loop in every worker, background, --delay apart; --slices, --report-to, --print
python3 tools/todo/worker.py start 2 --detach --wait-free 1800 --queued-only --delay 0  # the end of a run in a worker (below)
python3 tools/todo/worker.py stop [k ...]  # stop background sessions (the conversation is kept)
python3 tools/todo/worker.py relaunch [k]  # resume sessions stopped by the usage limit
python3 tools/todo/worker.py attach <k>    # open the session of a worker (answer what it waits for)
python3 tools/todo/worker.py merge <id> [--dry-run] [--no-kick]  # quick merge of an entry in review, then `kick`
python3 tools/todo/worker.py kick [--merged id]      # idle workers take the head of their queues, detached
python3 tools/todo/worker.py update [k ...]          # detach an idle, clean worker at the tips of its bases (no build, no submodule update)
python3 tools/todo/worker.py remove 3      # a clean folder (its branches stay)
python3 tools/todo/worker.py queue [k] [--add id [--first] [--by-loop] | --remove id | --pop | --clear | --pause [--reason R] | --resume]
python3 tools/todo/worker.py overlap <id>  # busy entries whose plans name its files
python3 tools/todo/worker.py prefs | dispatch --json [k ...]   # the owner's preferences and the one read of /todo-dispatch
python3 tools/todo/worker.py names [branch-id]   # this PC's bases and loop branch
python3 tools/todo/worker.py build-info | cost <id> | remarks <id> --file F|- [--start]
python3 tools/todo/worker.py stats entry|record <branch-id> [--entry ID]  # a branch's token cost: look | into the store; run where the loops ran
python3 tools/todo/worker.py stats backfill [--since YYYY-MM-DD]  # record each branch of the transcripts the store lacks
python3 tools/todo/worker.py stats import [--dir DIR]  # once per machine: old ~/.claude/todo/tokstats records into the store
python3 tools/todo/worker.py doctor [k] [--fix K] | merge-train [--dry-run] | busy | day | timeline | review-stats | machine  # the panel's
```

- **Worktrees, not clones:** one shared `.git`, so a worker's branch is at once in the main checkout (tried and merged there) and in the other workers. A worker stands detached at the base: the main checkout holds the base branch.
- **In a game:** the worker's `engine/` is a worktree of the main checkout's engine module. **Never run `git submodule update` in a worker**: it would write the worker's path into the shared `core.worktree` and break the main `engine/`; `create` sets `submodule.engine.update=none` per worker, `check --fix` repairs `core.worktree`.
- **Shared by symlink:** `.env`, `.claude/settings.local.json`, `.venv` / `engine/.venv`.
- **Windows symlinks:** a tracked link whose target was missing at checkout (the game's `.claude/skills/*` into an older `engine/`) becomes a *file* symlink (the skill does not load); `create`, `update` and `start` remake it as a directory symlink, `check --fix` by hand.
- **Builds:** each worker has its own `build/`. `create` and every session set `ENGINE_CCACHE_BASE_DIR=<the parent of the main checkout>` (the owner's value wins), so every checkout and preset shares hits (`cmake/BagiCompilerCache.cmake`).
- **Sessions:** `start` runs `/todo-loop N` as a `claude --bg` session only in workers whose session has finished, `--delay` apart, after detaching the worker at its bases' tips (as `update`). `list` shows a session waiting for a permission, one stopped by the usage limit (`relaunch` after the reset) and one stopped by `stop`. A folder Claude Code does not trust yet needs one `run <k>` first.
- **Queues.** `start --queued-only` takes the first *takeable* entry of the worker's queue (the loop's stacked/paired rule; blocked ones stay). A paused queue (`queue --pause`, `--resume`) starts nothing. `--wait-free S` waits for the session to end and `--detach` runs apart, as at the end of every run in a worker; the machine agent (`worker.py agent`) also starts the head of a free worker's queue, so a queue runs without the VS Code panel. `list --json --store` gives a run that claimed nothing as `noClaim: {entry, reason}`. `remarks` stores a `remarks` plan, sets the entry `in progress` and queues it first on the worker holding its branch. The rules of a run (pauses, `NOT TAKEN`, overlap and stacking): `.claude/skills/todo-loop/SKILL.md`.
- **Quick merge** (`merge`) = `/todo-merge` after the owner's yes, with its refusals (`.claude/skills/todo-merge/SKILL.md`); a conflict it only refuses. It never builds and never pushes.
- **Branches of another checkout:** branches are never pushed, so an entry is reviewed and merged only where it was taken. `claim --base` stores `base` and `origin`; `list --store` marks entries whose branch is not here or was cut from another base, and the panel and `merge` refuse them.
- **The workers' state files** (outside every repository, in `~/.claude/todo/`; the agent, the CLI and the panel read them): `worker-queues.json`, `dispatch-prefs.json`, `dispatch-verdicts.json`, `dispatch-plan.json` (the last plan of `worker.py plan-link`: the panel shows it, `plan-start` starts it), `usage-ledger.json`, `stopped-sessions.json`, `auto-pick.json` (the ledger of automatic picking, written by the loop's conductor: today's picks and their dollars, the parked entries; deleting it clears the stop after two parks).
- **`/todo-loop 1 auto`** is the run that a worker with an empty queue starts at the end of a run: it chooses the next entry by the classifier only from the allowlist of the rules file (`## Automatic picking`, off by default) and ends with `NOT TAKEN` when a limit (review count, daily cap, two parks in a row) holds.

## The Todo Workers panel (VS Code)

The panel of the workers, the queues and the store is the extension `bagiengine.todo-workers`. Its source is in BagiTodo, not here: the service builds the `.vsix` and hands it out as it hands out the CLI, so no private code enters this repository and nothing is packed from it.

```bash
python3 tools/todo/worker.py ext status    # installed and offered versions
python3 tools/todo/worker.py ext install   # downloads the offered .vsix and installs it; then Developer: Reload Window
```

In a game the same commands go through `engine/tools/todo/worker.py`. Once installed, the extension looks for a newer version itself and offers to install it. A change of the panel is an entry of the area `bagitodo`, never a file here. The panel reads this folder's scripts (`worker.py list --json`, `buildslots.py status --json`): renaming or removing one empties the rows it feeds.
