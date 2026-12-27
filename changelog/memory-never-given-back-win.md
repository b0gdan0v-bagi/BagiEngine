# Memory and textures that are never given back (win part)

- Version: 1.85.12
- Entry: memory-never-given-back-win
- Date: 2026-12-27
- Bump: patch

## Added
- `SpriteTextureCache::Trim()`: releases the pictures not asked for lately while together they are over 32 MiB. The owner calls it once per draw.
- `ProfilerPanelModel::SetTraceRecorder()`: the trace commands drive a recorder of a test instead of the process's.

## Changed
- The Files panel and the sprite list no longer hold the full-size texture of every picture that was ever in view, so the asset budget (`budgetMB`) can drop them.
- The Profiler panel says `Incomplete trace ...` with the number of lost events when a thread's buffer was full, instead of `Written`.
