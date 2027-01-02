# A material file's normal, roughness and occlusion maps load as data

- Version: 1.133.0
- Entry: material-data-maps-srgb
- Date: 2027-01-02
- Bump: minor

## Added
- `BECore/Resource/DataTexturePath.h`: `DataTexturePath(file)` is the key that loads a picture as data through `ResourceManager`. `Evict()`, `ReloadTexture()` and `IsTexturePending()` with the file cover both of its textures.

## Changed
- Experimental: the pictures of `normalMap`, `metallicRoughnessMap` and `occlusionMap` of a material file are read as numbers on every renderer, no longer decoded as sRGB colour, as the same maps of a `.glb` always were. Every material with such a map looks different: normals no longer lean, and surfaces are as rough and as metallic as the map says. The slot's name decides, in any shader; base colour, emission and `weightMap` stay as they were. Adapt: take out what made up for the decode, in a shader or in a generator that wrote these maps sRGB-encoded, and make the maps again.
- Such a map is read from the picture, never from its cooked `.ktx2`, so it is not block-compressed in memory. A file used both as colour and as data gets a texture of each kind.
