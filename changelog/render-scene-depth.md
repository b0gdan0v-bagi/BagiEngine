# 3D: a pass after the lit one reads the depth of the picture

- Version: 1.27.0
- Entry: render-scene-depth
- Date: 2026-12-24
- Bump: minor

## Added
- The post chain gets the depth the lit pass wrote, on every GPU backend. `SceneDepth.h` and, for shaders, `config/shaders/SceneDepth.slangh` turn it into a linear depth, a place and a normal in view space.
- `PostSettings::view` (`Depth`, `Normals`) draws the depth or the normals in place of the picture, `SceneSpatialSystem::SetPostView()` does so for a scene, and `BagiStress --stress-post=depth` or `normals` shows them. All are read only with a tonemap.
