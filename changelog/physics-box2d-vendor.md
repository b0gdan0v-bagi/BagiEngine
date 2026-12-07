# Box2D v3 vendored, and a Physics module linked into every executable

- Version: 0.38.1
- Entry: physics-box2d-vendor
- Date: 2026-12-07
- Bump: patch

## Added
- Box2D v3.2.0 in `src/Modules/box2d/` (row in `THIRD_PARTY_NOTICES.md`), compiled with deterministic floats; on the web it is built with WebAssembly SIMD. Adapt: nothing.
- Module `Physics`: Box2D's allocator, assert and log hooks installed before `main`, and the bridge that runs Box2D's tasks on a `ThreadPool`. Every executable of `be_link_engine` links it whole. Adapt: nothing.
- `ThreadPool::Fork` / `Join` of a `ForkedWork`: a piece of work that idle workers may take while the owner goes on, joined later; it shares one mechanism with `ParallelFor`. Adapt: nothing.
