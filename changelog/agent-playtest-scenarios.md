# Playtest scenarios of a project, and characters that walk to a point by themselves

- Version: 1.83.0
- Entry: agent-playtest-scenarios
- Date: 2026-12-27
- Bump: minor

## Added
- **Scenarios** of a project: files `scenarios/*.jsonl` that play the app and check it, without Python. The panel **Scenarios** runs one or all of them and records a new one from a person's own play; an agent has `scenario_list`, `scenario_write` and `scenario_run`. A scenario can compare a reference picture and limit the time of a frame. They are not exported with the app. Guide: `docs/guide/playtest-scenarios.md`.
- `CharacterControllerComponent` finds a way round walls and walks it: `WalkTo` and `StopWalk`, and `FindPath` for the path alone, also from scripts. Walls and ground are static or kinematic bodies and terrain. The character is not turned to where it goes.
- `walk_to` walks a character to a node or a point in the running app, for an agent and in a scenario.
