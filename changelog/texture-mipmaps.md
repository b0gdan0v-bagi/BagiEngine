# Textures have no mipmaps: a sprite drawn much smaller than its texture shimmers and aliases

- Version: 0.36.0
- Entry: texture-mipmaps
- Date: 2026-12-04
- Bump: minor

## Added
- Textures have mip chains on Vulkan (trilinear) and SDL (a level per triangle, no trilinear): a sprite drawn under half its size no longer shimmers. A full chain costs about a third more texture memory. The chain is built on the CPU by `MipChain` (`BECore/Renderer/MipChain.h`), averaged in linear light and weighted by alpha.
- `TextureMips` (`Full()`, `None()`, `Limited(n)`) as the fourth argument of `IRenderer::CreateTexture`, and `ITexture::GetMipLevelCount()`. Glyph pages, UI box textures, RmlUi's generated textures and the remote viewport ask for none.
- `mipmaps="false"` of a sprite in `TextureLibrary.xml` opts the whole file of its `texturePath` out (`TextureLibrary::MipsFor`).

## Changed
- A texture file and a texture of the three-argument `CreateTexture` get the whole chain. Adapt: pass `TextureMips::None()` for a texture only drawn 1:1; set `mipmaps` to false on a sprite of a hand-made sheet whose sprites stand close together, or pack the sheet in the Atlas section.
- The atlas packer pads by 4 (it was 1) and repeats the edges of the sprites into the gaps; a packed atlas gets as many levels as its recorded padding keeps apart, none below 2. Adapt: repack an atlas once, so that it has levels (recorded padding below 2) or its sprite edges do not fade into empty gaps (2 or more).
- The layout of `SpriteEntry` changed, so a cooked `TextureLibrary.bin` of before is refused. Adapt: cook the content again.

## Breaking
- `IRenderer::CreateTexture` that a backend overrides takes a fourth argument, `TextureMips mips`; the three-argument call is no longer virtual and still works for callers. Adapt: a class that implements `IRenderer` (a test double too) overrides the four-argument form and adds `using IRenderer::CreateTexture;`.
