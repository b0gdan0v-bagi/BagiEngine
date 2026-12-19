# BagiTodo was deployed with changes the engine has to take over (loader, todo skills, agents, rules)

- Version: 0.58.2
- Entry: bagitodo-release-engine
- Merge: 6
- Date: 2026-12-19
- Bump: patch

## Changed
- The todo skills and agents follow the deployed BagiTodo: `todo-loop` keeps its details in `SPEC.md`, `todo-merge` keeps rare cases in `RARE.md`. Adapt: a game gets the files through its links; a rules file that cites a section of `todo-loop/SKILL.md` points it at `SPEC.md`.
- The Todo Workers panel is installed from BagiApp, no longer updated through `worker.py ext`. Adapt: install the `.vsix` of its builds page on each machine.
