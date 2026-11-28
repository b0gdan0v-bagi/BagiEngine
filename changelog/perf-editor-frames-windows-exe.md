# perf: editor_frames.py skips editor-frame on Windows ({bin}/Name has no .exe)

- Version: 0.31.5
- Entry: perf-editor-frames-windows-exe
- Date: 2026-11-28
- Bump: patch

## Changed
- `tools/perf/editor_frames.py` on Windows takes `Name.exe` when `--exe` names `Name` without a suffix and that is not a file, so `editor-frame` (`{bin}/BagiStress`, a game's `{bin}/<Game>`) is measured there instead of reported skipped. Adapt: nothing.
