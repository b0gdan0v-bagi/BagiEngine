# Assets: compressed GPU textures (Basis Universal KTX2), slice 2 of 2

- Version: 0.50.11
- Entry: asset-streaming
- Merge: 2
- Date: 2026-12-15
- Bump: patch

## Added
- Compressed GPU textures: Basis Universal 2.50 is vendored (`src/Modules/basisu`), the module `TextureCook`
  and the program `BagiTextureCook <folder>` cook each picture into a `.ktx2` next to it, and the texture load
  job takes the cooked file when its source key matches, else the picture. Vulkan, SDL GPU and WebGL 2 upload
  ASTC 4x4, BC7 or ETC2 blocks, whichever the device samples (`BlockImage`, `PickBlockFormat`), and fall back
  to RGBA8. Adapt: nothing; a game that runs the cook gets smaller textures in GPU memory.
- `TextureLibrary` sprite entries take `compress="false"` (`CompressFor()`) for a picture that must stay RGBA8.
  Adapt: nothing; mark the pictures that must not be compressed.

## Changed
- `SpriteAtlasPacker` rounds an atlas side to whole 4x4 blocks where `maxSide` leaves room, and with a padding
  of 4 or more starts every sprite on a block boundary. Adapt: an atlas packed again may be a few pixels
  larger and its sprites slightly moved; nothing to do in code.
