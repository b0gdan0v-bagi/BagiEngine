# The todo skills and the build-pool docs follow BagiTodo up to a8f79d629

- Version: 0.31.11
- Entry: bagitodo-release-engine
- Date: 2026-11-28
- Bump: patch

## Changed
- `todo-db` and `todo-loop` skills: never export `.env` into the shell before `todo.py` / `worker.py`; the token that filed an owner step closes it only after the owner's explicit answer in the session, written into its body first. Adapt: nothing, the games take the skills through `engine/`.
- `buildslots.py install` pools reach only the hooked-up checkouts (their Claude Code sessions and VS Code CMake builds), no longer every program of the machine; `build-project.md` says so. Adapt: run `python3 engine/tools/todo/buildslots.py install --project .` in a game checkout that should share the pool.
