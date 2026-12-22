# Review follow-ups (engine): rendering and asset defects

- Version: 0.67.3
- Entry: engine-review-followups
- Merge: 3
- Date: 2026-12-22
- Bump: patch

## Added
- `ResourceCache::IsUnused()` and `HasUnused()` say whether only the cache holds a resource. Adapt: nothing.

## Changed
- A GPU resource is no longer freed under a frame in flight: `ResourceManager` waits for the renderer before `ClearCache()`, `TrimCache()`, `Evict()` and `Replace()` destroy one, and does not reload what a handle keeps. Adapt: nothing.
- A material override keeps the model's own normal, metallic-roughness, occlusion and emissive maps where the material names none; the UI draw list resolves an inherited accent. Adapt: nothing.
- Vulkan reuses the room of its descriptor pools instead of making new ones; a render target call inside a GPU pass is logged once on Vulkan and SDL GPU. Adapt: nothing.
- The WebGL backend captures a render target, as Vulkan and SDL GPU do (the editor's viewport picture in a browser). Adapt: nothing.
- The physics debug draw allocates nothing over colliders the world refuses. Adapt: nothing.
- `SkeletonComponent` takes a clip name while no skeleton is loaded; a clip file with a cut UTF-8 name is refused cleanly; the Ogg decoder reserves what it reads. Adapt: nothing.
