# BagiDemo: the stress scenes are only in BagiStress, so the engine's one web page cannot show them

- Version: 0.45.8
- Entry: demo-stress-scenes
- Date: 2026-12-09
- Bump: patch

## Added
- BagiDemo shows the stress scenes of BagiStress (2D, the 3D cube scenes and the crowd, and RmlUi where the host exists) with a count panel and `set_count` in its control API, so the engine's one web page shows them; `DemoStressDriftTest` holds the demo's copies to BagiStress's. Adapt: nothing; it is the engine's own tools.

## Changed
- The stress components read their state through `StressContext` / `FindStressContext` instead of `StressGame`, so another game can host them. Adapt: nothing for a game that does not link the stress module.
