# Tools: a shared runner for a game's bot arena: task files, portions, pause and progress of runs of hours

- Version: 0.36.7
- Entry: arena-runner
- Date: 2026-12-04
- Bump: patch

## Added
- `tools/arena/arena.py`: long runs of a game's bot arena from a JSON task file (`check`, `schema`, `start`, `pause`, `resume`, `stop`, `threads`, `list`, `report`). A run is a detached process of low priority that plays in portions kept in a journal, so it goes on after a stop or a reboot with the same result; one run plays on a PC at a time, the rest wait in a queue.
- A game plugs in with an adapter (`arena_api.Arena`) and a block `## Arena` in its `.claude/rules/arena-project.md` (`tools/arena/CLAUDE.md`, "Plugging a game in"). The kind `compare` (players on the same seeds, paired differences, a verdict) is the engine's; a game adds kinds of its own.
- `arena.py list --json`: the tasks and runs by contract 1, for a page that shows them.
