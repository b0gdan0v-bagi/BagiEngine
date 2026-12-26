# 3D: motion blur: what moves on the screen leaves a streak along its way

- Version: 1.60.0
- Entry: render-motion-blur
- Date: 2026-12-26
- Bump: minor

## Added
- `Camera3DComponent`: `motionBlurStrength` (the share of 1/60 s the shutter is open; 0 is off, the default) and `motionBlurMaxLength` (the longest streak, as a share of the picture's height). It needs a tonemap, costs nothing while off, and does not depend on the frame rate. An app that teleports its camera calls `CutHistory()`. An app with a `Scene3D` of its own sets `Scene3D::post.motionBlur` and `Scene3D::temporal.seconds`.
- `config/RenderQualityConfig.xml`: `motionBlur` of a quality level; the engine's `low` draws none.
- BagiStress: the step `motionblur` of `--stress-post`, a part of `all`.
