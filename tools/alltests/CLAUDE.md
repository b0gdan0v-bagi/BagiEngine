# tools/alltests

The **full test run**: every test of a repository, the `extended` ones the everyday `ctest --preset <p>` leaves out included (`.claude/rules/build-project.md` says which preset runs what), on one commit of the local base branch. It runs only on demand: the owner's skill `alltests`, before a deploy (the gate below) and in `sync-engine`. A failure files a todo entry and never turns a WP red; nothing schedules it. Standard library only, Python 3.10+.

```bash
python3 tools/alltests/alltests.py                                # the tip of the local main of this repository
python3 tools/alltests/alltests.py --commit HEAD                  # another commit (the deploy gate's hint)
python3 tools/alltests/alltests.py --main-checkout --commit <sha> --wait --show-output   # in a worktree of a pipeline: the .venv and .env are the main checkout's, the output is the page's log
python3 engine/tools/alltests/alltests.py --repo . --area <area>  # a game, for itself, from its root
python3 tools/alltests/alltests.py --dry-run                      # the same run; neither the store nor the results file is written
python3 tools/alltests/alltests.py --suite apk                    # a smaller set the repository declares, recorded apart
.venv/bin/python -m pytest tools/alltests/tests                   # fake cmake, ctest and todo CLI over a repository in a temp folder
```

Exit code 0 green, 3 red, 1 an error (nothing recorded), 2 a wrong argument. `--preset` is the configure preset (`macos-debug` by default on macOS); the tests run with `<preset>-all`.

**A suite** (`--suite <name>`, lower-case letters, digits and `-`; `all` is refused, as that is the full run) is the same run, with the test preset `<preset>-<name>`: a smaller set for a gate that does not need every test. A suite whose preset ran no test is an error, so a filter that matches nothing never passes a gate.

## The work folder

`~/.cache/bagi-alltests/<repository>` (`BAGI_ALLTESTS_HOME` moves the parent, `--work-dir` names another): `worktree/` with its `build/<preset>/`, `logs/` (each step's output and ctest's JUnit file, replaced by the next run), `results.json`, and `alltests.lock` (one run at a time, full or suite; it holds the pid, the commit and, for a suite run, the suite; a lock whose process is gone is taken over). A second run fails at once, unless it has `--wait`: then it waits for the run ahead to end and, when the commit has a record that answers for its suite by then (the results file, below), reports that record and its exit code without running again (the background run of an APK build and BagiTodo's Publish meet this way, `tools/mobile/CLAUDE.md`, "Build targets"). `<repository>` is the folder of the main checkout, so every worktree of a repository shares one results file.

- **The worktree is detached** at the commit: it holds no branch, so the owner's checkout, `todo-merge` and `sync-engine` can still switch to `main`. It is updated with `checkout --force`; nothing else in it is anyone's work.
- **Nothing reads a remote.** The base is the local branch (pushes and pulls are the owner's). Each submodule that is initialised in the repository is cloned from that local copy (hard links) and checked out at the commit the tested commit records; one that is not initialised there is left out, and a recorded commit missing from the local copy is an error that says to update it there.
- **The venv is linked** from the repository (`.venv`, and `engine/.venv` of a game), as the loop's workers share theirs: without it the configure takes a system Python that may lack the reflection generator's packages.
- The build is `cmake --preset <p>` and `cmake --build --preset <p>` (every target, so the smoke tests that need the product run), then `ctest --preset <p>-all --output-junit`. The failed names are run once more with `--rerun-failed`: one that passes alone is reported as flaky and is not a failure, as a name that fails under load is not a finding until it fails alone.
- Skipped tests (exit 77, disabled) are counted and named in the summary line and the result. A skipped test labelled `smoke` makes the run red and is filed: it skips when its product or Python is missing, so a green run would have proved nothing of the product.
- The JUnit file is read with patterns, not `xml.etree`: a Homebrew Python can lack a working `pyexpat`.

## What a run does to the machine

`alltests_host.py`, macOS only; every starter of a full run starts the script, so the run does it for itself. The arena runner uses it too, from a copy of this one file in a run's folder, so it imports no neighbour (`tools/arena/CLAUDE.md`).

- **It leaves the background band** before anything else. A launchd job of `ProcessType` `Background`, as BagiTodo's agent is, hands the band to every process under it: the build and the tests then stay on the efficiency cores and test shards hit their timeouts. One `alltests:` line says the priority (`ps -o pri`) it had and has. Each origin of the band yields to its own call only: `setpriority` clears a state inherited from the parent (`taskpolicy -b`), `taskpolicy -B -p` one set from outside, and launchd's only a restart of the script through `taskpolicy -a`. The restart keeps the pid (the lock holds it) and happens once. It reads the script from disk again, so it comes before any work. A call that fails is named in the line and the run goes on, slow but not wrong.
- **It keeps the Mac awake** from before it takes the lock until it ends, a `--wait` for the run ahead and a dry run included: `caffeinate -i -w <pid of the run>`, which ends with the run even when the run is killed. Idle sleep only: a closed lid still sleeps.
- What BagiTodo's own build command does before it starts a run stays in the band.

## The results file and the deploy gate

`alltests_results.py` owns `results.json`: per commit `status` (`green` / `red`), `preset`, `finished`, `failed`, `flaky`, `skipped`, the entries filed; and `failing`, each failing test with the commit it was first seen failing at. It is written through a rename, so a deploy never reads half of it. `--dry-run` does not write it.

**A suite's records live apart**, under `suites.<name>` with their own `results` and `failing`, the format number unchanged: a deploy or build checkout of an older engine reads the same file and must never take a suite's green for a full one, and a raised number would make it refuse the file. One rule says which record answers for a commit and a suite (`answering`): a green full record, else the suite's own; a red full record answers for no suite (it may be red only in tests the suite leaves out), and a suite's record never for the full run. A suite run writes only its own ledger; a green full run also empties the `failing` of every suite. The web and rooms deploys below ask for the full run; `check(suite=...)` is for a gate that takes a suite.

`tools/web/build_and_deploy.py` and `tools/rooms/build_and_deploy.py` import it: `--deploy` stops (exit 2, before any build) unless HEAD of `--source-dir` has a green result, and the message says how to get one; `--skip-alltests` deploys anyway and prints that it did; `--dry-run` only reports the gate; `--alltests-results` names another file. The exception is the web deploy in checkout mode (`--fetch`, `--target`): a commit without a green result there makes it start `alltests.py` for that commit itself and deploy only on green (`tools/web/DEPLOY.md`). The scripts build the working tree, so a tree that `git status` shows changed is refused too, except the untracked files inside the folders the script writes itself (its stage, the web's `dist/`).

`publish_gate.py` is the gate of the build targets of BagiTodo's page Builds, one rule for every command that publishes a ready file (`tools/mobile/apk_target.py`, its rules in `tools/mobile/CLAUDE.md`, "Build targets"; `tools/web/web_target.py`, whose build starts the run and whose Publish passes the same gate): no `todo/` branch, the worktree at `TODO_BUILD_SHA`, a green result, and a run of a commit that has none, waited for at Publish or started in the background after a build. One exception: a `web_target.py` Publish to a site page with `access` `owner` (the owner's preview, tried before the tests end) takes only `require_build_commit` and the refusals of its own (`tools/web/DEPLOY.md`, "An owner's preview page"). The run is the full one unless the caller names a suite, which only the APK command does; `declared_suite` gives it the name only when the repository declares the suite's test preset, and anything unreadable leaves the full run.

## The todo entries

Through the todo CLI (`tools/todo/todo.py --actor alltests`, run in the repository, so its `.env` holds the token; `--area` is the area, `engine` by default):

- One entry `alltests-<test>` per test that failed twice (characters outside `[A-Za-z0-9_-]` become `-`; a long name keeps a hash). A failing configure or build is `alltests-build`; more failing tests than `--max-entries` are one entry `alltests-many-failures` that lists them.
- One entry serves the full run and every suite: its body names the preset of the last failing run.
- The body: the commit, the first commit seen failing, the commits since the newest green ancestor (`git log`; for a suite the newest of its own greens and the full ones), the command that reproduces it and the tail of the second run's output.
- A failure of a test that has an entry updates its body (`edit --expected-version`); a closed one is reopened. A green run never closes an entry: the fix's merge does, and it calls no store.

**Without the store** the run is the same: its result is saved and the exit code follows the tests, so the deploy gate does not depend on filing. When the CLI cannot be used (no settings and no cached copy, no sign-in, a service that does not answer or a token it rejects, no answer within `STORE_TIMEOUT_S`) it is asked once; a write the store refuses (exit 2: a stale version, a refusal of that entry) costs only that entry. Each entry not filed is `<id> (not filed)` in the result and a draft `logs/entries/<id>.md` (the title as the heading, then the body; a suite run drafts into `logs/entries-<suite>/`), and one `alltests:` line gives the reason and the folder; `/todo-add` files a draft. The next filing run of the same suite empties the folder; a test still failing then is filed with the first failing commit the results file kept. `--dry-run` drafts the same way.

## The state on the page Builds

A run tells the store the state of its commit's tests, which BagiTodo's page Builds shows beside each build of that commit (the owner's decision of 2026-11-28): `todo.py tests report <sha> --state running` once it holds the lock, then `--state green --detail "<N> tests"` or `--state red --detail "failed: <names>"` after the result is saved. A run that stops on an error after `running` reports `red` with the error, as nothing else would end the badge; a `--wait` run that takes a recorded result reports that result; `--dry-run` reports nothing. The store keeps one state per commit, so every report of a suite run names the suite in its detail, and after the run (or `--wait`) the state is that of the record that answers: a commit with a green full record stays green, also when the suite run is red or stops on an error. The page is a view, so a report never changes the run: a CLI that cannot be used costs the badge and the entries are drafted without asking it again; a refusal (exit 2: a CLI without `tests`, a store not deployed with it yet) costs the badge only and the entries are filed. `publish_gate.py` reports the recorded result that answers its caller the same way, for the build targets.
