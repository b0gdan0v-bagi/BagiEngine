# The 2D draw pass takes the material, blend mode and texture of a sprite through inline fast paths

- Version: 0.50.8
- Entry: perf-sprite-draw-material-scope
- Date: 2026-12-14
- Bump: patch

## Changed
- `IRenderer::SetDrawMaterial`, `GetDrawBlendMode` and `SpriteRendererComponent::GetTexture` take an inline path when nothing changed or nothing is pending, and `AddMaterialData` is skipped for a material without data; `AsyncHandle::HasRequest()` tells whether a load is pending. `GetMaterialBlendMode` and `KeepDrawMaterial` require a non-null resource (asserted). Adapt: a caller that passed a null material to those two passes the engine's default instead.
