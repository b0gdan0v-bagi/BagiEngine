# BagiTodo was deployed with changes the engine has to take over (loader, todo skills, agents, rules)

- Version: 0.66.1
- Entry: bagitodo-release-engine
- Merge: 7
- Date: 2026-12-21
- Bump: patch

## Changed
- The todo skills and agents follow BagiTodo `3e542fc7b873`: a worker queue chooses whether a base conflict parks the entry or the loop resolves it (`worker.py queue --on-conflict park|resolve`, park by default), and `todo-merge` hands a conflict back with `worker.py conflict-round`. Adapt: a game gets the files through its links.
- `tools/perf` reads the areas of `todo.py ping` past its new note line. Adapt: nothing.
