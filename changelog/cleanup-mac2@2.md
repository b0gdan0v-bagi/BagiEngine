# Uncalled helpers are deprecated, one colour product, one main-thread check of the web code

- Version: 1.100.0
- Entry: cleanup-mac2
- Merge: 2
- Date: 2026-12-29
- Bump: minor

## Added
- `Multiply(Color, Color)` (`Math/Color.h`): the product of two colours per channel, rounded to the nearest.
- `AssertBrowserMainThread()` (`Threading/BrowserMainThread.h`, Emscripten only).

## Changed
- Deprecated, each with its replacement in the message: `CountDigits`, `TaskHandle::GetTask`, `AppendOkResponse`, `FrameDemand::SetLowPower`, `ParticleSimulation::BuildGeometry` and `BuildBillboards`.
- Experimental: `ProgramBuilder::InstructionCount()` is removed.
- Comments of the control, animation, clip, task and `PoolString` headers point to the `CLAUDE.md` of their folder instead of repeating it.

## Migration
- `SetLowPower(v)`: `GetParams()`, `Configure()` with `lowPower` set, then `Request()`. `BuildGeometry` is `PrepareGeometry` and `BuildQuads` over all quads, `BuildBillboards` is `PrepareBillboards` and `BuildBillboardRange`.
- `GetTask()` is `GetResult()`, `AppendOkResponse` is `TryAppendOkResponse`, `CountDigits(v)` is the length of `Format("{}", v)`.
