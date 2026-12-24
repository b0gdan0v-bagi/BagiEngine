# State dump: save a moment of a running app and return to it

- Version: 1.25.0
- Entry: state-dump
- Date: 2026-12-24
- Bump: minor

## Added
- `state_dump` and `state_load`, and App > Save State and Load State in the editor: scenes with the nodes made at run time, the clock, UI variables, windows, animations, physics velocities and scripts. The answer lists what could not be saved.
- A script keeps its own state through `save` and `restore`; its random sequence goes on after a load.
- `IComponent::SaveRunState`, `ReadRunState`, `StartRunState` and `ApplyRunState`: a component keeps what it holds outside its reflected fields.
- `IApp::SaveRunState` and `LoadRunState`: an app keeps what it holds outside its nodes.
