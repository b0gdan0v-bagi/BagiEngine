# 3D: one sky turns into another: a day that goes to dusk

- Version: 1.79.0
- Entry: environment-sky-blend
- Date: 2026-12-26
- Bump: minor

## Added
- `blendEnvironment` and `blendWeight` of `EnvironmentComponent`: a second sky and its share, from 0 to 1. The background, the light on the surfaces and the reflections follow it, and a clip can write it at every frame. Both skies need one size with power-of-two sides; a second one that is missing or does not fit is left out with one line in the log. A material's shader of its own that reads `environmentMap` gets both skies in one texture when a scene names a second. Guide: `docs/guide/environment-lighting.md`.
- The animation track kind `Rotation` (`value`, `valueY`, `valueZ` in degrees, each interpolated on its own), so a clip can lower the sun.
- An example of a sunset by data alone: `docs/guide/examples/dusk`; BagiDemo has the sky `demo_dusk_sky.hdr`.
