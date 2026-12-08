# Artgen CI: the generate job fails when ComfyUI is not running, so the GPU machine has to keep it up all the time

- Version: 0.42.1
- Entry: artgen-ci-start-comfyui
- Date: 2026-12-07
- Bump: patch

## Changed
- `tools/artgen/ci_generate.py` starts a local installed ComfyUI when it is down and stops what it started at the end (success, failure or Ctrl+C); a ComfyUI started by hand is used and left running, and a leftover of a killed job (found by its pid file) is used and stopped. `--keep-comfyui` leaves a started ComfyUI running. ComfyUI not installed, a remote URL or a missing model ends the step with exit 1 and the reason. The CI runner's cancel or timeout kills the step's process tree on Windows, ComfyUI included (`tools/artgen/ci/CLAUDE.md`).
