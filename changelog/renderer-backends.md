# The 2D draws are written once above the renderer backends, and Vulkan draws 2D over its own GPU device

- Version: 0.38.0
- Entry: renderer-backends
- Date: 2026-12-07
- Bump: minor

## Changed
- `IRenderer` turns every 2D draw (rects, textures, transformed quads, geometry) into batches itself; `DrawGeometry` joins the open batch, bounded in vertices, instead of being drawn at once. Adapt: nothing; a game that only draws through `IRenderer` sees the same pixels with fewer draw calls where geometry meets sprites.
- Vulkan draws 2D through the shared path over its own `IGpuDevice` (`GpuPainter2D`), blend modes included; its own rect, texture and geometry pipelines and shaders are gone. Adapt: nothing.
- `IGpuDevice` takes geometry that lives for one frame, on Vulkan and SDL GPU. Adapt: nothing.

## Breaking
- A renderer derived from `IRenderer` implements one batch: `SubmitBatch()` is pure virtual, `DrawFilledRect`, `DrawTexture`, `DrawGeometry` and the transformed draws are no longer virtual, and the `Batch*` helpers are gone; `PrepareDraw()`, `MayGather()`, `MayGatherGeometry()`, `DrawQuadNow()` and `DrawGeometryNow()` are the hooks a backend may override. Adapt: a game's own renderer (a test double, for example) overrides `SubmitBatch()` in place of the draw methods.
