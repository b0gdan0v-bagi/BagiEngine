# 3D: a streamed piece loads the height map and material of its terrain ahead, on a web page too

- Version: 1.46.0
- Entry: terrain-streamed-assets
- Date: 2026-12-25
- Bump: minor

## Added
- `HeightMapResource` and its loader for `.r16` files.

## Changed
- `TerrainComponent` names its texture, its material file and its `.r16` height map as assets: a streamed piece waits for them, so the frame it goes in reads no file, and a web page downloads a height map of `assets/streamed/`. The file counts in the memory budget of the pieces.
- A height map whose name does not end in `.r16` still works, read as the tile goes in; `content_validate` warns about it.
- The heights, meshes and collider shape of a tile are still made on the main thread as it goes in: keep a streamed tile at 257 samples a side or below and cut larger land into more tiles.
