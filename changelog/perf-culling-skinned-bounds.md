# Culling takes one box of every pose for a skinned model instead of a box per joint each frame

- Version: 0.50.6
- Entry: perf-culling-skinned-bounds
- Date: 2026-12-14
- Bump: patch

## Added
- `ComputeAnimatedSkinBounds(model, bounds)` (`BECore/Model/ModelPickBounds.h`): a box in model space around the skinned primitives in the rest pose and the poses of every clip (sampled at keys and halfway, at most `kMaxAnimatedSkinBoundsMoments` per clip, root motion held as `FindRootJoint()` holds it), grown by `kAnimatedSkinBoundsMargin`.
- `ModelRendererComponent` field `exactBounds` (off by default): cull the animated parts by where they are in this frame, as before. Adapt: a model whose layers, fades or pose set by code take it past the sampled box, and that disappears at the edge of the view, turns it on.

## Changed
- A skinned model is culled by the one box of all its poses, made at its first draw (on the main thread), instead of a box per joint every frame. Its local lights are also ranked by that box. Adapt: nothing for most games; see `exactBounds` above.
