# Shaders and materials as content, first used by 2D sprites

- Version: 0.49.16
- Entry: shaders-2d
- Date: 2026-12-14
- Bump: patch

## Added
- Materials as content: a `*.material.xml` file names a shader, the draw state, parameter values and textures; `ResourceManager::Load<MaterialResource>` loads it.
- `MeshRendererComponent`, `ModelRendererComponent`, `SpriteRendererComponent` and `UIImageComponent` take a material; glTF materials map onto the material resource.
- Sprite shaders through `config/shaders/Sprite2D.slangh`, with four stock materials (dissolve, outline, flash, grayscale), on Vulkan, SDL GPU and WebGL.
- `IRenderer::SetDrawMaterial` / `ScopedDrawMaterial` draw 2D with a material.
- Editor: a material window with a live preview, and a Shaders panel that lists the shaders that did not build.
- A running editor recompiles a changed `.slang` or `.shader`; materials follow and keep their values.

## Changed
- `.shaderbin` version is 2: a web or Android build needs a new desktop cook (`ENGINE_WEB_SHADER_DIR`, `ENGINE_ANDROID_SHADER_DIR`); recook after updating the engine.
- `AssetKind` has `Material` before `Other`, and `BatchBreak` has `Material` (`kBatchBreakCount` is 7).
