# Editor widgets: the Low review findings fixed or answered

- Version: 0.42.9
- Entry: review-low-editor
- Date: 2026-12-08
- Bump: patch

## Added
- `BECore::WalkUICanvases(node, skip, visit)` (`BECore/UI/UICanvasWalk.h`): every canvas of a subtree in scene order; the editor overlays and the control API share it.
- `UIRectEdit::RegionChoices(regions, current, out)` into an `ArenaVector`, for a picker that asks every frame; `kFrameBudgetMs` in `FrameStatsCollector.h`, the one 60 fps budget of the status bar and the profiler views.

## Changed
- Config editor text fields grow with their text and drop text left without Enter; the inspector keeps long strings and the low digits of 64-bit numbers; a Save with no folder is quiet; unsaved sessions are warned about once.
- Scene editor, console, viewport and profiler views do one walk per frame where they did several, keep their rows instead of rebuilding them, and the viewport stops asking for a render target it cannot make on every frame with an error each time.
- The profiler panel's Stop gives the replaced backend back; ImGui's platform backend is shut down by every renderer backend.
- ImGui keeps its dock layout in the editor's user folder, not in `config/imgui.ini`. Adapt: a game that wants its old layout copies `config/imgui.ini` into the editor's user folder once, or deletes it.
