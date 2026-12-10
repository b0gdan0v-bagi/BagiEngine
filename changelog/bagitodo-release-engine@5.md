# BagiTodo was deployed with changes the engine has to take over (loader, todo skills, agents, rules)

- Version: 0.45.20
- Entry: bagitodo-release-engine
- Merge: 5
- Date: 2026-12-10
- Bump: patch

## Changed
- `todo-loop` removes the build folders an entry configured besides the default preset at the end of the entry, with the command of the new section `Build folders` of `.claude/rules/todo-project.md` (`prune_build_presets.py`); the developer and the reviewer no longer remove a preset themselves. Adapt: a game adds the section `## Build folders` to its `.claude/rules/todo-project.md` (once with `--root <game>`, once with `--root <game>/engine`); its inbox has an entry for it.
