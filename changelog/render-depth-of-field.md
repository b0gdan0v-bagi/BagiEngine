# 3D: depth of field: a camera keeps one depth sharp and blurs what is nearer and farther

- Version: 1.47.0
- Entry: render-depth-of-field
- Date: 2026-12-25
- Bump: minor

## Added
- `Camera3DComponent`: `dofAperture` (the diameter of the lens in world units; 0 is off, the default), `dofFocusDistance`, `dofFocusNode` (a node to keep in focus as it and the camera move) and `dofMaxBlur` (the largest radius, as a share of the picture's height). It needs a tonemap, as the bloom does, and costs nothing while off. An app with a `Scene3D` of its own sets `Scene3D::post.depthOfField`.
- `config/RenderQualityConfig.xml`: `depthOfField` of a quality level; the engine's `low` draws none.
- BagiStress: the step `dof` of `--stress-post`, a part of `all`.
