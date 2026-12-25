# 3D: large ground from height maps, with beds for roads and a collider

- Version: 1.44.0
- Entry: terrain-3d
- Date: 2026-12-25
- Bump: minor

## Added
- `TerrainComponent`: a tile of ground from a `.r16` height map (raw 16-bit samples, 2^m + 1 a side) or from `SetHeights()`, drawn in chunks that are culled and take a level of detail each, with no cracks between chunks or tiles. Larger land is several tiles side by side. Only the position of the node is read. `FindTerrainHeight()` and `FindTerrainNormal()` answer the ground at a point.
- `strips` of a terrain: lines that roads lie along; the ground under them is cut and filled below the road at every level of detail.
- Material family `Terrain`: four tiled layers mixed by a weight map, each with a tint, a repeat and a roughness.
- `TerrainColliderComponent`: a Jolt height field of the ground as it is drawn, on a static body.
- An app's own 3D shader may declare `environmentMap` to read the sky's light.
- BagiDemo has a terrain scene (`--terrain`), BagiStress the scene `terrain`.
