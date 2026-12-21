# The compatibility promise: what is stable, experimental and internal from 1.0.0

- Version: 0.65.0
- Entry: engine-compatibility-promise
- Date: 2026-12-21
- Bump: minor

## Added
- `docs/guide/compatibility.md`: the level of every surface an app uses (C++ folders and modules, CMake, the control API, MCP and Python, content, saves, replays and rooms, exported packages), what counts as breaking, how long a deprecated name lives and the platforms of 1.0. The promise holds from 1.0.0 on.
- A change of something experimental goes under `Changed`, starts `Experimental:`, and forces no major release.
