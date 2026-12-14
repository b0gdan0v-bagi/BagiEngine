# 2D skeletal animation: the format, the runtime and a SkeletonComponent (slices 1-3 of 6)

- Version: 0.48.0
- Entry: skeletal-2d
- Date: 2026-12-11
- Bump: minor

## Added
- `BECore/Skeleton2D`: the engine's own 2D skeleton format (`*.skeleton.xml` and `*.skeleton.bin`: bones, slots, skins with region and weighted-mesh attachments, clips with bezier, stepped and linear curves, draw order and event keys), its validator for untrusted files, bone poses, skinning, clip sampling and `SkeletonAnimator` (tracks, masks, cross-fades, events at a frame of a clip), a `Skeleton` fuzz target.
- `SkeletonSpriteSet` and `SkeletonBatchBuilder`: a skeleton drawn as one `IRenderer::DrawGeometry` call per run of equal texture and blend mode, with no allocation in a steady frame.
- `SkeletonComponent`: plays a `.skeleton.xml` at the node's box (resource, skins, clip, loop, speed; `Play` / `Stop`), fires the clip events as `SkeletonClipEventFired`, reads through the control API; a skeleton preview in the asset inspector. `TextureLibrary::GetRevision()`, `SkeletonAnimator::IsMoving()`.

## Changed
- Importers (Spine JSON, Blender / glTF) and a sample skeleton are not here yet: stages 4 to 6 of the entry.
