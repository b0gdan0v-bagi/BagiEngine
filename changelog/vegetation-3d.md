# Vegetation: fields of grass and trees with wind, levels of detail and flat far plants

- Version: 1.37.0
- Entry: vegetation-3d
- Date: 2026-12-24
- Bump: minor

## Added
- `ModelScatterComponent` draws thousands of copies of models over an area, by a density map or from a list of places, on Vulkan, SDL GPU, WebGPU and WebGL. `density`, `shadowDistance`, `drawDistance` and `flatSize` set its cost and can change while the app runs.
- `WindComponent`, the wind of a scene: a field bends by its `bend`, with its shadows, and `translucency` lets the sun through its leaves.
- Levels of detail change over a fine pattern of pixels, and far copies of a field become a flat picture that the engine takes from the model.
- Instances in a buffer of the caller for the 3D renderer: `InstanceSet`, `Scene3D::instanceSets` and `IGpuDevice::SetInstanceBuffer()`.
- The scene `BagiDemo --meadow`, the load `BagiStress --stress-scene=vegetation` and the guide page `docs/guide/vegetation.md`.

## Changed
- Experimental: a model on a node of its own changes its level of detail over a fine pattern of pixels and no longer at once, unless its material has a shader of its own.
- Experimental: the shadow of a cut-out material (alpha mode Mask) has the outline of the picture; it used to be that of the whole card. A skinned mesh and a material with a shader of its own keep the solid shadow.
