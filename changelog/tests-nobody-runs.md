# The full run covers the web renderers, and desktop builds can run without threads

- Version: 1.105.0
- Entry: tests-nobody-runs
- Date: 2026-12-29
- Bump: minor

## Added
- The presets `macos-debug-single-thread` and `windows-clang-debug-single-thread`: a desktop build without worker threads, as the single-thread web page has. Their engine test set is not green yet.
- The engine's `-all` test presets of a plain Debug build have `BagiWebGlPageTests` and `BagiWebGpuPageTests`, which build and run the test pages of the two browser renderers; they skip without the Emscripten SDK or the web venv.

## Changed
- `alltests` on macOS counts allocations in `macos-profile-editor` in place of `macos-profile`.
