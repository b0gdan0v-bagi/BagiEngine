# 3D: ambient occlusion: soft shade in creases and where things stand on the ground

- Version: 1.45.0
- Entry: render-ambient-occlusion
- Date: 2026-12-25
- Bump: minor

## Added
- `Camera3DComponent`: `ambientOcclusionStrength` (0 is off, the default), `ambientOcclusionRadius` in world units and `ambientOcclusionQuality` (`Low`, `Medium`, `High`). It dims the ambient and the environment's light only, never the sun, the local lights or the emission, and costs nothing while off. An app with a `Scene3D` of its own sets `Scene3D::ambientOcclusion`.
- `config/RenderQualityConfig.xml`: each quality level says whether ambient occlusion is allowed and its highest quality.
- The stock lit shaders and the `Terrain` family take the occlusion; a material's own shader takes it by declaring a texture `ambientOcclusionMap`.
- Shaders: `BAGI_SCREEN_TEXTURE`, one last texture slot of a shader for a picture of the screen; a shader may have eight texture slots with it.
- BagiDemo's 3D scene uses it; BagiStress has a flag for it.

## Changed
- Experimental: the instanced lit pipelines of the engine read one more texture, the ambient occlusion, behind the environment's. Adapt: an app that draws with these pipelines by hand binds that slot too (the white texture for no occlusion), else the draw is dropped; an app that draws through `Renderer3D` changes nothing.
