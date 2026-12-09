# Worker folders keep only macos-debug: a loop removes the build folders of other presets it made for an entry

- Version: 0.45.14
- Entry: worker-build-presets-cleanup
- Date: 2026-12-09
- Bump: patch

## Added
- `CI/scripts/prune_build_presets.py` removes the `build/<preset>` folders of a worker folder except the default preset of the OS (busy, symlinked and non-CMake folders are left); the rules (`build-project.md`, "Build folders of a worker"; `todo-project.md`) make it the last step of a todo-loop entry that configured another preset. Adapt: nothing; a game's worker folders are pruned the same way.
