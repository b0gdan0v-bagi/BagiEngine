# Terrain: a rewritten height map does not reach streamed tiles

- Version: 1.85.8
- Entry: save-over-outside-change-mac
- Date: 2026-12-27
- Bump: patch

## Changed
- `ReloadTerrainHeightMaps()` drops the cached height map and the tiles read the file again, so a rewritten `.r16` reaches streamed tiles and later attaches; before, a tile whose map was cached kept the old ground and an edit in the inspector could write over the newer file. A writer of a `.r16` evicts nothing itself.
