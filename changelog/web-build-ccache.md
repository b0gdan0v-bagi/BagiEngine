# The web build goes through ccache

- Version: 0.45.16
- Entry: web-build-ccache
- Date: 2026-12-09
- Bump: patch

## Changed
- The Emscripten presets compile through ccache: `BagiCompilerCache.cmake` sets `EM_COMPILER_WRAPPER` to `cmake/BagiCcacheEmccWrapper.sh`, which calls the PCH-aware launcher; the launchers also read emcc's joined `-o<file>` of a PCH. A web build on a Windows host still has no ccache. Adapt: reconfigure a web build folder (`cmake --preset web-...`); nothing else.
