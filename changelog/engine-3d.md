# 3D in the engine: scene components, picking, glTF models with skinning, instancing and a WebGL backend

- Version: 0.44.0
- Entry: engine-3d
- Date: 2026-12-08
- Bump: minor

## Added
- 3D scene components (`BECore/Scene/Spatial/`): `Camera3DComponent`, `DirectionalLightComponent`, `MeshRendererComponent` with textured materials, drawn under the 2D scene; a 2D game with no 3D node pays no 3D pass and no depth texture. The inspector edits 3D nodes.
- Picking: a ray through the camera picks the nearest mesh box (`Math/Ray3.h`); `Clickable3DComponent` and `PointerTarget3DComponent` take pointer events with one pick per event; the control API's `scene_click` clicks a 3D node by name.
- glTF models (`BECore/Model/`): `.glb` import (meshes, materials, images, nodes, skins, animations), `ModelResource` as an asset kind (`AssetKind::Model`, `asset(Model)` on reflected fields), `ModelRendererComponent`, skinned drawing, and `AnimatorComponent` (playback, cross-fade, layers, clip events in `Events/AnimationEvents.h`, root motion). The asset window previews a model. Fuzz targets for `.glb` and the JPEG walk.
- Surface materials in `Renderer3D`: normal maps, cutout, double-sided; linear (data) textures through `IRenderer::CreateDataTexture`; `IRenderer::DecodeImage` decodes a model's PNG or JPEG.
- Instanced draws: `Renderer3D` batches instances of the same mesh and material into one draw on every backend.
- A WebGL2 backend (`src/Modules/WebGl`): the browser pages draw 2D, 3D and ImGui with it; shaders are built as GLSL ES 3.00.
- BagiStress: the cube scene written with the 3D components and a crowd scene of skinned models with their numbers.

## Changed
- `AssetKind` has `Model` before `Other`. Adapt: code that stored the number of `AssetKind::Other` reads it by name.

## Breaking
- `IGpuDevice` has new pure virtual methods (`AddFrameInstances`, `AddFrameStorage`, `SetFrameInstances`, `SetFrameStorage`, `DrawIndexedInstanced`); `DrawIndexed` is no longer virtual and draws one instance. Adapt: a game's own `IGpuDevice` (none is expected) implements the new methods and overrides `DrawIndexedInstanced` instead of `DrawIndexed`.
