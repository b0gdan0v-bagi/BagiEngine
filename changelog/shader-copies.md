# Shader helpers are written once

- Version: 1.89.21
- Entry: shader-copies
- Date: 2026-12-28
- Bump: patch

## Changed
- `config/shaders/`: the full-screen triangle (`FullScreen.slangh`), the billboard corner (`Billboard.slangh`), the dual filter's downsample (`DualFilter.slangh`), the skinning sums (`Skinning.slangh`), the maths constants (`MathConstants.slangh`) and the sRGB curve (`Srgb.slangh`) are each in one file that a surface shader of an app may include too. The picture does not change.
