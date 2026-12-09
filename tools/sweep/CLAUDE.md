# tools/sweep

`build_sweep.py` frees the disk that old `build/<preset>` folders hold: it finds them in every checkout of this machine (the engine's main checkout, its worker folders and linked worktrees, the games and their `engine/`, the alltests worktree), says size, last use and a verdict per folder, and with `--apply` removes the stale and the unused ones. Standard library only, Python 3.10+, macOS and Windows; tests in `tests/` (pytest over temporary trees, fake process tables and real temporary git repositories; never the real disk).

```bash
python3 tools/sweep/build_sweep.py [--scan DIR ...] [--days N] [--json]   # dry run: the default, changes nothing
python3 tools/sweep/build_sweep.py --apply                                # the same judgement, then the removal
.venv/bin/python -m pytest tools/sweep/tests
```

**Who runs it.** The owner, on their word, after a dry run they have read. `/sync` does not call it, and never run it in the middle of a loop: a worker's folders are kept while a process works in it, but the safe moment is when no session runs. `--apply` and `--dry-run` together are refused.

## Candidates

- **Checkouts** are folders with a `CMakePresets.json`: the children of each `--scan` parent (default: the parent of this engine's main checkout, found through `git rev-parse --git-common-dir`, so a worker folder scans the same machine), the children of the `*.workers` folders there, the `engine/` of each of these, the linked worktrees `git worktree list` names, and `$BAGI_ALLTESTS_HOME` (default `~/.cache/bagi-alltests`)`/*/worktree`. A worker's `engine/` belongs to the worker's session.
- **A build folder** is a direct child of `<checkout>/build/` with a `CMakeCache.txt`. A child without one (`web-venv`, `perf`) is listed as `other` and never removed. A cache directly in `build/` (a configure without a preset) is the pseudo-entry `.`: only the fixed CMake names of `PSEUDO_NAMES` go, never the other children of `build/`.
- **Last use** is the newest mtime of the folder and its use markers (`USE_MARKERS`, the entries of `bin`), stat only, so a rebuild or a test run counts. **Size** is disk usage with a hard-linked inode counted once and symlinks not followed.

## The verdict, in this order

1. **Stale, removed whatever the age**: the folder can never build again as it is. The cache's `CMAKE_HOME_DIRECTORY` is missing or is another folder than the checkout (a copied or moved folder); or an absolute `CMAKE_TOOLCHAIN_FILE`, compiler, `CMAKE_MAKE_PROGRAM`, `CMAKE_COMMAND`, an absolute `include()` of `CMakeSystem.cmake` or compiler of `CMake*Compiler.cmake` does not exist (the removed `external/emsdk`, `build-project.md` "Failure hints"). A relative value is not judged. The reason names the path.
2. **Kept** in this order: the default desktop preset of the checkout (`dev.default_preset`), `in use` (a process other than the sweeper and its ancestors has its command line or working folder under the build folder), `session` (such a process works in a worker folder: every folder of that worker stays), `recent` (younger than `--days`, default 14).
3. Anything else is `remove: unused <n> days`.

The process table is `ps` for command lines and `lsof` for working folders, best effort and read through one function (`read_processes`) that tests replace. There is neither on Windows: `in use` and `session` cannot be judged, and a folder in use may be left half deleted (`rmtree` removes the unlocked files first) and reported as `not removed`.

## What `--apply` does

- The process table and the last use are read again right before the first removal and every folder is judged again: what started after the scan stays.
- Every target passes `guard`: a direct child of `<checkout>/build/` after resolving the parent, no `..`, and a `build/` that is neither the checkout nor above it nor a symlink out of the checkout (such a checkout is listed as `keep`, its `build/` is not scanned). A symlink named like a build folder is unlinked, never followed. Nothing outside `build/` is deleted.
- `shutil.rmtree`, after one retry that clears read-only bits. A folder that still fails is named (`=> not removed: <error>`), the others go on, and the exit code is 2. `freed <X>` sums the sizes measured before the removal.
- **Worktrees:** the tool never removes a worktree folder (that is `tools/todo/worker.py`'s) and never deletes a `.git` file. For each main checkout (its `.git` is a folder) it runs `git worktree prune -v` (with `--dry-run` in a dry run), which drops only registrations whose folder is gone, and shows the output as is.

## Only reported

`~/.bagi-ci/*` (the CI daemon), `~/.cache/bagi-alltests/*` and `~/.cache/bagi-web-deploy`: their size is printed under `not touched`, nothing is deleted; their layout belongs to the CI and to `alltests`.

Exit code: 0 done, 1 an error (a failed `git worktree prune`), 2 refused (bad flags) or a folder `--apply` could not remove.
