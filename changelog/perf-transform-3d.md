# A moving sprite costs less on the CPU again after transform-3d, though not quite what it did before

- Version: 0.37.1
- Entry: perf-transform-3d
- Date: 2026-12-04
- Bump: patch

## Added
- `MakeSinCos(radians)` (`BECore/Math/SinCos.h`): an inline sine and cosine of one angle.

## Changed
- A flat node (nothing above it but a move, no scale, a turn about Z only) that moves or turns is not resolved again: `Scene::GetWorldResolves()` no longer counts it.
- `TransformPlacement` carries the `size` of the unscaled box and the `pivot` of the upright rect; `ReadNodeBox` takes both from it.
- `SubscriptionHolder` keeps its connections in pooled blocks behind one pointer, so every component is about 80 bytes smaller; the first subscription of a holder takes a block from the pool.
