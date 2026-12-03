# The todo skills follow BagiTodo up to 39a2eae17

- Version: 0.34.11
- Entry: bagitodo-release-engine
- Merge: 2
- Date: 2026-12-03
- Bump: patch

## Changed
- `todo-add`, `todo-db` and `qa` skills: an entry is looked for with `todo.py search <words>` (every area the token reads, closed entries and bodies too) instead of reading the whole list. Adapt: nothing, the games take the skills through `engine/`.
- `todo-dispatch` skill: a plan for the workers comes with the scheme and the graph link of `worker.py plan-link`. Adapt: nothing, the games take the skill through `engine/`.
