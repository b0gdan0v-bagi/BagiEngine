# TextureCook: cooked textures

A tool of the machine that makes the content: it needs the Basis Universal encoder, so it is a desktop module and no game executable links it (`EXCLUDE_FROM_ALL`: built for what links it). The reader is part of the game: `CoreSDL/CookedTexture.h`.

## The file

`<picture>.ktx2` beside the picture (`CookedTexturePath()`: the whole name stays, so `a.png` and `a.jpg` do not share one). KTX2 with UASTC LDR 4x4, Zstandard supercompression, the sRGB transfer function, straight alpha and the mip chain. The levels are `MipChain`'s, given to the encoder, not the encoder's own filter: a cooked picture and the picture itself are filtered alike.

Two keys of the engine are in its key-value data:

- `BagiSource`: the source key, `CookedSourceKey()`: the cook version, the mip limit, and the size and SHA-256 of the picture's file. A file is current only while its key is what the picture and its settings give now, so a changed picture never shows an old cooked one. **Raise `kTextureCookVersion` when the cook starts to write something else.**
- `BagiDigest`: the SHA-256 of the whole file with these characters taken as zeros, written last by `SealCookedTexture()`.

The reader refuses a file without these keys and one whose digest differs, before the transcoder sees it: a damaged or foreign file is an error text. Without the check a damaged block can reach an `assert` of the transcoder, which is compiled in wherever the engine's own are.

A level smaller than a block, or with a side that is no multiple of 4, is padded by the encoder with its edge texels.

## Using it

`EncodeCookedTexture()` (`TextureCook/TextureEncoder.h`) takes the pixels, their `MipChain` and the source key. `CookedTexture::Open()` then `ReadBlocks()` (`BlockImage`, a `TextureBlockFormat`) or `ReadRgba()`; neither gives more levels than the file has.
