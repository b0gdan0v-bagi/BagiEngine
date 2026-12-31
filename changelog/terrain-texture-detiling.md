# Terrain layers can hide the repeat of their textures

- Version: 1.123.0
- Entry: terrain-texture-detiling
- Date: 2026-12-31
- Bump: minor

## Added
- `detile` and `variation` of a terrain material, one number per layer. `detile` is the size in metres of the pieces a layer is mirrored and shifted by; `variation` (0 to 1) varies its brightness over the ground. Both are 0 by default, which draws a terrain as before.
- `fullTerrainDetiling` of a level in `config/RenderQualityConfig.xml`: `false` draws the form with two texture reads instead of three. The engine's `low` and `medium` have it off.
- `BagiStress --stress-terrain-layers=plain|detiled`: the load of a layered terrain.
