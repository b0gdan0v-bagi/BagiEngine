# Headless: a 3D scene without a GPU device is no error in the log

- Version: 1.62.0
- Entry: headless-3d-log-level
- Date: 2026-12-26
- Bump: minor

## Added
- `LogNoGpuDevice` beside `RequireGpuDevice` logs that a subject cannot draw in 3D, at the level the run calls for.

## Changed
- A headless run logs `cannot draw in 3D` as Info, since it has no GPU device by design; a run with a window logs an Error as before. A check of an app that expects or filters this Error in a headless run can drop it.
