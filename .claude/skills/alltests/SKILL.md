---
name: alltests
description: Runs the full test run of this repository (every test, the extended hygiene checks and fuzz mutations included, through the ctest preset <p>-all, on macOS and Windows the profile preset's too) on the tip of the local base branch or on a named commit, in a worktree and build folder of its own, in the background; records the result per commit for the deploy gate, files or updates a todo entry alltests-<test> for each failure, and reports in Russian with the entries named. Run ONLY on the owner's explicit command; never run by the loop and never offered by another skill (only the deploy scripts name it when they refuse). Use when the owner says "alltests", "run all tests", "the full test run", "прогони все тесты", "полный прогон".
---

# alltests

`/alltests [commit=<rev>] [suite=<name>] [dry-run]`. You run the full test run (with `suite=`, only the test preset `<p>-<name>`) and say what it found; you fix nothing. The script does the work (`<engine>/tools/alltests/CLAUDE.md`: the work folder, the results file, the entries); you pick its arguments, wait for it and read its result. The everyday `ctest --preset <p>` leaves the `extended` tests out; this run is where they run, before a deploy or a release, or when the owner wants to know.

Terms: `<engine>` is `.` in the engine and `engine` in an app. `<p>` is the preset the `build` skill would pick (`.claude/rules/build-project.md` of the repository you run in: `macos-debug` on macOS in the engine). `<area>` is the todo area of this repository (`.claude/rules/todo-project.md`, the row whose `<R>` is `.`). `<base>` is that row's base branch. Ask and report in Russian.

## Steps

1. **Preconditions.** Run from the root of the repository (the app root in an app). Unless `dry-run`: `python3 <engine>/tools/todo/todo.py ping` should list `<area>`. When it fails or does not list it, that is no reason for `dry-run`: say that the entries will not be filed, and run normally; the result still feeds the deploy gate and the entries become drafts to file later with `/todo-add`. The run tests a commit of the **local** `<base>` (or `commit=`) and fetches nothing. The first run in a work folder builds everything from scratch (minutes); later runs are incremental.
2. **Run in the background** (`run_in_background`), the output to a log in the scratchpad:
   `python3 <engine>/tools/alltests/alltests.py --repo . --base <base> --preset <p> --area <area> [--commit <rev>] [--suite <name>] [--dry-run] > <scratchpad>/alltests-<short sha or base>.log 2>&1`.
   `--suite` only when the owner named one (`suite=`): the default is the full run.
   Do not start a second run or a build of the same preset beside it (the script's lock refuses a second run of the same repository anyway). Wait for the notice that it ended; do not poll.
3. **Read the result**: only the lines that start with `alltests:` (`grep '^alltests:' <log>`) and, on an error, the last lines of the log. Exit code 0 green, 3 red, 1 an error (nothing recorded: show the message; a missing `<p>-all` or `<p>-<name>` test preset, or a submodule commit that is not on this machine is the owner's to fix). For a red build, the tail of `logs/build.log` in the work folder (`logs/<profile preset>/build.log` for the profile preset, `configure.log` beside each) gives the first error with `file:line`.
4. **Report** in Russian, short: the commit and the presets that ran (a full run has `<p>-all` and the profile preset's: `macos-profile-editor-all` on macOS, `windows-clang-profile-editor-all` on Windows), green or red, the number of tests, the failed names each with its preset, the flaky ones (failed once, passed once; they leave the run green and are filed too, so name them), every entry with what was done to it (`filed`, `updated`, `reopened`; with `dry-run`, what would have been done). For `not filed` ones give the reason and the drafts (`logs/entries/<id>.md` in the work folder, `logs/entries-<name>/` after a suite run, to be filed with `/todo-add`). Then the work folder and the logs. Green: the commit passes the deploy gate of `tools/web/build_and_deploy.py` and `tools/rooms/build_and_deploy.py`; a suite result passes neither (name the suite and say so; `apk` serves only the APK publish). Red: the entries wait for the loop or the owner.

## Rules

- No fix, no commit, no `fetch`, `pull` or `push`; the store is written only by the script (`--actor alltests`), never by hand (a draft is filed through `/todo-add` on the owner's word), and a green run closes no entry.
- Not run by `todo-loop`, `todo-merge` or any other skill, and never offered by them: the deploy scripts name it when their gate refuses, and `/sync merge-apps` (the owner's release of the engine) runs this skill once on the PC branch.
