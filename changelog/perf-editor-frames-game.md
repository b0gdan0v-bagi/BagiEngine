# perf: editor_frames.py measures a game's scene; a benchmark's own preset may be per-platform

- Version: 0.31.4
- Entry: perf-editor-frames-game
- Date: 2026-11-28
- Bump: patch

## Added
- `tools/perf/editor_frames.py` measures a game's editor frame: `--reset JSON` (the game's `reset` parameters; no `--stress-*` flag, `--count` refused with it), `--select` and `--component` (the node and component to open; empty: none) and `--game-flag=--flag` (repeatable). The BagiStress values stay the defaults and the JSON line names what was opened (`selected`, `component`, and `reset` or `scene` / `count`). Adapt: a game that wants an `editor-frame` row runs it on its own editor build with these options.

## Changed
- `tools/perf/perf.py`: a benchmark's own `preset` / `profilePreset` takes a per-platform object (`{"macos": ..., "windows": ...}`) like the set's; a benchmark that names no preset for the running OS stops the run. Adapt: nothing for a set that names strings.
