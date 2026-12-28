# The 2D and 3D animators share one clip player; a dump keeps a 3D animator's clip times

- Version: 1.89.4
- Entry: animators-one-player
- Date: 2026-12-28
- Bump: patch

## Changed
- 3D: `content_validate` reports the mistakes of an `AnimatorComponent` it was silent about, as it does for a skeleton: a layer without a name or named twice, a joint without a name, and a speed, fade or weight that is negative or not a number. Files that hold such a mistake now give an error.
- 3D: a state dump keeps the clip time of each layer of an `AnimatorComponent`, and names a running cross-fade as not saved.
- Engine code: the clip time, the cross-fade and the layer helpers of `ModelAnimator` and `SkeletonAnimator` are one, in `BECore/Clips/`.
