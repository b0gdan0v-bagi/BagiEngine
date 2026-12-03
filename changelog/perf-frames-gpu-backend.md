# Perf: a game's frames on a GPU backend

- Version: 0.34.4
- Entry: perf-frames-gpu-backend
- Date: 2026-12-03
- Bump: patch

## Added
- `tools/perf/headless_frames.py --backend sdl-gpu|vulkan`: a game's benchmark in a hidden window on that backend; a machine without it is skipped (exit code 77). Its line has `batchBreak<Reason>`, `geometryUploadBytes` and `textureUploadBytes`.
- `batchBreaks`, `geometryUploadBytes` and `textureUploadBytes` in each frame of the control method `frame_stats`.
