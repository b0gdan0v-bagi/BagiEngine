# Arena: a task runs only from a file in the game's tasks folder, so a task written in a todo entry needs a commit and a push

- Version: 0.45.5
- Entry: arena-task-from-entry
- Date: 2026-12-09
- Bump: patch

## Added
- `tools/arena/arena.py check|start --task-file <path> [--name <id>]`: a task from a file outside the game's tasks folder (a todo entry's block) runs with the same checks and seed register; its name is `--name` or the file's stem, and a folder task's name is refused. Adapt: nothing; a game's arena doc may say how to start a task from an entry.
- A run's `run.json` (so its pack) and its row of `list --json` carry `source` (`folder`, `file` or `entry`, the path, the entry id) and `commit` (the shas of the game and engine checkouts, whether either had tracked changes); Contract 1 only gains keys. Adapt: nothing.
