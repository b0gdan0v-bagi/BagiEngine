# A picture effect switched on again no longer compiles its pipelines in the middle of a game

- Version: 1.90.1
- Entry: renderer3d-pass-helpers
- Date: 2026-12-28
- Bump: patch

## Changed
- Depth of field, motion blur, temporal anti-aliasing and ambient occlusion keep their pipelines while they are switched off, as bloom did; only their textures are let go.
- A tonemap or a sky the device refuses warns again after it was switched off and on, as every other step does.
- `Renderer3D::Render()` plans the frame first and then records it, the lit pass is a class of its own (`LitPass`), and the passes share one set of helpers. The picture does not change.
