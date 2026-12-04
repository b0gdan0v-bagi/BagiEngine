# BagiTodo was deployed with changes the engine has to take over (loader, todo skills, agents, rules)

- Version: 0.36.1
- Entry: bagitodo-release-engine
- Merge: 3
- Date: 2026-12-04
- Bump: patch

## Changed
- `tools/todo/CLAUDE.md` names `dispatch-plan.json` (the last plan of `worker.py plan-link`) among the workers' state files. Nothing else of BagiTodo up to 7f20dbb69 had to be taken over. Adapt: nothing to do in a game.
