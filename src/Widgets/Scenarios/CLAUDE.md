# Scenarios panel

The panel a person runs the playtest scenarios with: `config/panels/ScenariosPanel.xml` over `ScenariosPanelModel`. The scenarios, the runner and the job are `BECore/Scenario` (its `CLAUDE.md`).

- **A view, never a second runner.** It reads `ScenarioControl`, so a run that `scenario_run` started shows as one of its own buttons. Every start goes through `ScenarioControl::Run()`, or the job `scenario` does not follow it.
- **The files are read on events**, not per frame: the panel opening or taking the focus, a run starting, `scenario_write`. A file written by other means shows when the focus returns.
- **Last results** are the model's own, gathered from the report while the panel is open: a run that both started and was replaced by another one while it was closed leaves none.
- `editor_command` answers `job` for `scenario.run` and `scenario.runAll`; a refused start (`playing`, `busy`) makes no job and its reason is the panel's `error`, which the row watches.
