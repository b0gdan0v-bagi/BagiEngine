# Environment

The cooked environment: an equirectangular half-float sky with its specular levels and nine irradiance coefficients, as a `.env` file, plus what reads it. The CPU reference of the light it gives and of the fog is `Render3D/EnvironmentShading.h`; the shaders mirror that by name (`config/shaders/Environment.slangh`), so the numbers below are one contract between the cook, the file, the reference and the shaders.

## The contract

- **Equirectangular, not a cube.** The image is twice as wide as high, **row 0 up**, `u = 0.5 + atan2(d.x, -d.z) / (2 pi)`, `v = 0.5 - asin(d.y) / pi` (`EquirectUv()`; `EquirectDirection()` is the inverse). The centre is -Z (where a `Camera3DComponent` looks), +X is at u 0.75. The sampler clamps at the edges, so the seam at u 0 / 1 is not blended, and a shader reads with `SampleLevel` only: an automatic level would pick the smallest one on the single pixel column where `atan2` jumps. The yaw turns the lookup about +Y (`RotateAboutY()`: right-handed, +X goes toward -Z).
- **Levels.** Level `k` of `L` holds the radiance seen by a GGX lobe of roughness `k / (L - 1)` (alpha = roughness squared, as `PbrShading.h`); level 0 is the sky itself. The sides halve per level as a mip chain does (`HdrImageLevelSide()`), so the texture's own level count is `L` and the shader reads `lod = EnvironmentLod(roughness, L - 1)` with the sampler's trilinear filter. Level 0 is at most `kEnvironmentMaxWidth` wide; the cook makes `kEnvironmentLevels`.
- **Irradiance** is nine spherical-harmonic coefficients (`ShBasis()` order: the constant, y, z, x, xy, yz, 3z^2-1, xz, x^2-y^2): the radiance's projection with each band times its cosine-lobe factor (pi, 2 pi / 3, pi / 4) and the whole divided by pi. `EnvironmentIrradiance()` is then their plain dot with the basis at the normal, clamped at 0 per channel (a bright sun makes the fit ring negative). The unit is the engine's light unit with no division by pi: a sky of constant radiance `c` gives `c` in every direction.

## The file

`<source>.env` beside the source (`CookedEnvironmentPath()`: the whole name stays). Little-endian, written byte by byte: the magic `BENV`, the file version, width, height, level count, the length of the source key, the key, the nine coefficients as float bits, the texels as half floats (`HdrImage`'s layout: RGBA, level 0 first, row 0 up), and last the SHA-256 of everything before it.

`ReadEnvironmentFile()` checks the whole file before anything is allocated: each field against its limit (`kEnvironmentMaxWidth`, `kEnvironmentMaxLevels`, `kEnvironmentMaxKeyLength`), the sum of the parts against the file's own length, the digest, then `EnvironmentData::Validate()`. So a loader may trust what it gets. The digest is no signature: a cooked file is the game's content, not input of a peer, and so it has no fuzz target. The key (`EnvironmentSourceKey()`) is the cook version, the bake's limits and the size and SHA-256 of every source file in order; a file is current only while its key is what the sources give now. **Raise `kEnvironmentCookVersion` when the cook or the bake starts to write something else**, and `kEnvironmentFileVersion` when the layout changes. `HasEnvironmentSourceKey()` says a file is the cook's own, damaged or not: what the cook may write over or remove.

## Half floats and the Radiance reader

`FloatToHalf()` rounds to nearest even, clamps beyond the finite range to the largest half (a bright sun must not turn infinite in a texture) and turns NaN into 0. `ReadRadianceImage()` reads a `.hdr` (`-Y h +X w`, flat and run-length rows) into linear floats; it is written here because the engine's stb is PNG-only and holds its implementation in one translation unit. It refuses a size the rest of the file cannot hold before it allocates.
