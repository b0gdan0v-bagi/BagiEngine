# BagiTodo was deployed with changes the engine has to take over (loader, todo skills, agents, rules)

- Version: 1.70.3
- Entry: bagitodo-release-engine
- Merge: 8
- Date: 2026-12-26
- Bump: patch

## Changed
- The todo skills, agents and loader follow BagiTodo `2d3e0187684d`: an entry has a pipeline (`quick`, `standard`, `full`) that says how much process it gets, and the rare modes of `todo-loop` moved from `SPEC.md` into files beside it (`OWNER.md`, `PAIRED.md`, `STACKED.md`, `THROUGH.md` and others). Adapt: an app gets the files through its links; a rules file that cites a moved section of `SPEC.md` points it at the new file, and may add a "Targeted tests" paragraph for `quick` runs.
