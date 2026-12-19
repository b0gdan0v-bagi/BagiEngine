# 3D: one shadow box set by the caller; no cascades following the camera and no soft edges

- Version: 0.56.0
- Entry: shadows-cascades
- Date: 2026-12-19
- Bump: minor

## Added
- Cascaded shadows fitted to the camera for a directional light, off by default: `shadowCascades` and `shadowDistance`.

## Changed
- The directional shadow has soft edges. A scene with a very small `shadowBias` may show faint bands on lit surfaces; raise the bias.
- `Shadows.slangh` has a second `ShadowShare()` overload for cascades; the four-argument one stays.
