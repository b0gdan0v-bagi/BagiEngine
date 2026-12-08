# BagiTodo was deployed with changes the engine has to take over (loader, todo skills, agents, rules)

- Version: 0.44.1
- Entry: bagitodo-release-engine
- Merge: 4
- Date: 2026-12-08
- Bump: patch

## Changed
- The todo loop run in a game cuts and merges the engine's entries on the engine's game branch `<area>/<user>/<pc>` (`todo-loop` skill as in BagiTodo d538f2952, `.claude/rules/todo-project.md` "Shared submodule"); the served `worker.py names` prints it. Adapt: a game's `engine/` stands on its game branch (`/sync adopt`), nothing else to do.
