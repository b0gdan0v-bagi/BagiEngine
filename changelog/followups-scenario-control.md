# A recorded scenario keeps the app's own calls, and a reference picture's name ends in .png

- Version: 1.113.0
- Entry: followups-scenario-control
- Date: 2026-12-30
- Bump: minor

## Added
- `BECore/File/TempName.h`: `SystemTempFolder()` and `UniqueName()`, a name no other process, thread or call uses. `ShaderCache::UniqueName` is deprecated. Adapt: call `BECore::UniqueName`.
- `ControlService::ReportFileTouch(client, path, change)` reports a file changed after its call has ended, for the client the call kept.
- The editor's MCP tool `artgen_generate` takes `maxCost` (USD), which lowers the service's limit of a paid run.

## Changed
- `expect.reference.png` of a scenario has to end in `.png`, in the engine and in the Python player, so an update overwrites no file of another kind. Adapt: rename a reference picture that has another ending.
- A recording writes down `perform_action`, `set_state`, `reset` and `set_window` of a client too, writes the time around a `walk_to` or `input_play` once, and leaves the mouse movement out when no axis reads the mouse. Adapt: nothing to do.
- The Scenarios panel says how a recording ended whatever ended it: the file it wrote, or why it wrote none.
- `scenario_write` and `scenario_run` with `update` show in the list of agent changes as changes past undo, at their paths in the project.
- The picture cap of a scenario run counts a file that is written again once.
- The `no_path` refusal of `walk_to` says that the target has to be about the height of the ground.
