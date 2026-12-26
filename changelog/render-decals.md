# 3D: decals: marks, cracks and dirt laid over a surface

- Version: 1.67.0
- Entry: render-decals
- Date: 2026-12-26
- Bump: minor

## Added
- `DecalComponent`: a box that lays a picture or a material file over the meshes, models and terrain inside it, along its own -Y, with `size`, `order`, a fade by angle and a fade by distance (`drawDistance`, `fadeRange`). An `Alpha` material is lit as the surface is; `Multiply` and `Add` take no light. An app with a `Scene3D` of its own fills `Scene3D::decals`. Guide: `docs/guide/decals.md`.
- `receiveDecals` of `MeshRendererComponent`, `ModelRendererComponent` and `TerrainComponent` (on by default) and of `ModelScatterComponent` (off by default), `MeshInstance::receiveDecals` and `InstanceSet::receiveDecals`. See-through surfaces and particles take no decal.
- BagiDemo: road markings, cracks and stains in `--terrain`. BagiStress: `--stress-decals` of the scene `cubes`, `--decals` of `tools/perf/stress_frames.py`.
