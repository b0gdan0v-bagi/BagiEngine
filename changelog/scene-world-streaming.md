# Scene: a large world loads in pieces ahead of the camera and drops them behind

- Version: 1.43.0
- Entry: scene-world-streaming
- Date: 2026-12-25
- Bump: minor

## Added
- `WorldStreamingComponent`: a world as a list of pieces (a node file, a place in `Vec3d`, a radius), loaded around a focus (a node, or the first shown 3D camera) or along a path and dropped behind it, over several frames (`nodesPerFrame`) and under a memory budget (`budgetMB`). A piece shows when its assets are there. `LoadNow()` leaves no hole; `scene_get` answers what is loaded, failed and pending.
- Scene Editor: the world's card opens a piece as an ordinary instance for editing and closes it again.
- Web: files in `config/streamed/` and `assets/streamed/` of an app stay out of the `.data` file; the page downloads those of a piece when it is wanted. Upload the folder `streamed/` of the build with the page (`docs/guide/web-build.md`, section 9). An editor page still carries everything.
- `IComponent::CollectAssets()` and `IResource::CollectAssets()` name what a component or a resource loads. An app's component that loads an asset as it attaches overrides it, or a streamed piece loads that asset on the main thread.
- `IRenderer::GetPoolImageDecoder()`: a model's images can be decoded off the main thread before it is first drawn.

## Changed
- A release of assets frees in one go what the released resources hold of each other, such as the textures of a material.
