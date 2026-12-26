# Terrain: a height map and its painting are made in the editor, by a person or an agent

- Version: 1.52.0
- Entry: agent-terrain-content
- Date: 2026-12-26
- Bump: minor

## Added
- `asset_make` makes a flat height map, and `asset_import` takes a `.r16` or, with `heightMap`, a square 16-bit grayscale PNG.
- `terrain_edit` shapes a height map with noise, hills, flat places and roads, and `terrain_paint` paints the weights of the material's layers. Loaded tiles and their colliders follow at once.
- A `.r16` file opens in a window with its picture, the same operations and undo; a picture's window has "Make height map".
- The guide has the way from nothing to a terrain one walks on.
- `AssetKind::HeightMap`, `SceneSpatialSystem::ReloadHeightMaps` and `DecodeGray16Png`.
