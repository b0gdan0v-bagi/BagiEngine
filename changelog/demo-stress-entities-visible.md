# BagiDemo: the StressEntities scene draws nothing, so the demo shows an empty field

- Version: 0.45.11
- Entry: demo-stress-entities-visible
- Date: 2026-12-09
- Bump: patch

## Added
- `StressEntitiesComponent` has a field `markers` (off by default): a small square per entity node and a bar of another colour on every rotating one. BagiDemo's `StressEntities` turns it on, so the demo shows the orbits; BagiStress and its benchmarks are unchanged. Adapt: nothing.
