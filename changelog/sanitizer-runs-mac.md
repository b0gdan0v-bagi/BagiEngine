# The sanitizer presets no longer stop on three known faults of vendored code

- Version: 1.89.15
- Entry: sanitizer-runs-mac
- Date: 2026-12-28
- Bump: patch

## Changed
- Sanitizers: `macos-tsan` no longer reports two races inside Box2D and SDL's Metal backend, and `macos-asan` no longer stops on an overflow in Luau's garbage collector. Each exception names one function or file and says why. The engine is unchanged.
