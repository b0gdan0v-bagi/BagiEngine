# tools/sync

`pc_sync.py` is the git side of the skill `/sync` (`.claude/skills/sync/SKILL.md`; the branch model: `NEW_GAME.md`, section 1): `main` and the PC branch `<user>/<pc>` in the engine and the games beside it. It reads the state and makes only the moves that cannot lose work (fast-forwards, a ref, a new branch), so the skill's decisions are tested code and its merges and test runs are the skill's. Standard library only, Python 3.10+, macOS and Windows; tests in `tests/` (pytest over real repositories in a temp folder: bare origins of an engine and of a game that carries it as `engine`; no network).

```bash
python3 tools/sync/pc_sync.py status [--json] [--only engine|<game folder>]   # from the engine's main checkout
python3 engine/tools/sync/pc_sync.py status                                   # from a game's root: that game only
.venv/bin/python -m pytest tools/sync/tests
```

Commands: `status`, `fetch` (`git fetch origin` in each repository, the one network read), `collect`, `deliver`, `advance`, `adopt`, `pushes`; the module docstring says what each moves. Exit code 0 done, 2 a repository was refused (its row's `problem`; the others are done), 1 an error (no PC name, a worker folder, a submodule, a dirty engine for `collect`/`deliver`). Never pushes, pulls, resets or forces.

## What it works on

- **The PC branch** is `<user>/<pc>` by the rule of the BagiTodo CLI (`tools/todo/CLAUDE.md`), so the loop's bases and this helper agree: `BAGI_USER` / `BAGI_PC` of the environment, else `git config --global bagi.user` / `bagi.pc`, else the `.env` of the checkout. Both or neither, lower-case words; a git config and a `.env` that disagree are refused.
- **The mode** follows `--repo` (default the current folder): a repository whose `.gitmodules` has a submodule at the path `engine` is a game and the run is that game alone, never its `engine/` (`collect` and `deliver` refuse); any other is the engine, with the game folders beside it (the parent folder's repositories that carry `engine`). Which of them take part is the engine's local git config, per PC: `pc-sync.game <folder>` (multi-valued) and `pc-sync.exclude <folder>`; one in neither is `undecided`, listed and left out, so the skill asks once per machine. A linked worktree (a worker folder) and a submodule are refused.
- **A game's `engine/`** is the engine's consumer: `collect` fetches its `<P>` into the engine (a fast-forward of the engine's `<P>`, else `refs/sync/<game>` for the skill's merge), `deliver` fast-forwards it to the engine's `<P>` and leaves the pointer for the game's commit. A moved `engine` pointer is not an uncommitted change in `status`: it is the sync's own work in progress.
- **`advance`** moves local `main` to `<P>` only as a fast-forward and only when `<P>` holds `origin/main`, so the owner's push of `main` is never refused. **`adopt`** cuts `<P>` from `main` (checked out, clean); a `<P>` that exists already is taken when one of the two holds the other, and each game's `engine/` gets `<P>` at the commit it stands on, so no pointer moves. **`pushes`** prints `git -C <repo> push origin <branch>` for each `main` or `<P>` ahead of origin (or without one); one behind or diverged is left to `status`.
- `status` of the engine row reports `changelog_driver`: whether the merge driver of `EngineVersion.h` and `CHANGELOG.md` is in the local config (`tools/changelog/CLAUDE.md`, "Merging"); without it the skill runs `changelog.py install-driver`.
