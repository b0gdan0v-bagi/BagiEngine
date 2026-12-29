# The room server builds for Linux again, and a hidden window makes no sound

- Version: 1.93.0
- Entry: engine-linux-server-build
- Date: 2026-12-29
- Bump: minor

## Added
- `ApplicationOptions::IsUnseen()`: the run is headless or its window is hidden.

## Changed
- The room server builds with libstdc++ again (`SceneEditHistory`'s open group).
- A run with `--hidden-window` plays to SDL's dummy audio driver, as a headless run does.
