# Physics 3D: a rope / soft body component over Jolt whose ends follow bones of an animated model

- Version: 0.59.6
- Entry: physics3d-rope
- Date: 2026-12-20
- Bump: patch

## Added
- `RopeComponent`: a particle-chain rope that collides with static and kinematic 3D colliders, is pinned to nodes or to
  joints of a model (switchable at runtime) and can drive the joints of a skinned mesh.
- `BoneAttachmentComponent`: a node follows a joint of a model.
- Debug draw of ropes and editor handles of their pins.
