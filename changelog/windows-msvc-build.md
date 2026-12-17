# Windows: main does not build or pass its tests with cl (windows-msvc-debug)

- Version: 0.52.7
- Entry: windows-msvc-build
- Date: 2026-12-17
- Bump: patch

## Changed
- `be_link_engine` gives every executable on Windows an 8 MB main-thread stack (`/STACK`, the size of macOS and Linux), so a script's endless re-entry into C++ ends as the script's "stack overflow" error in a Debug build of `cl` instead of crashing the process. Adapt: nothing; a game's executable gets it through `be_add_game_executable`.
- `BagiEngineTests` links `RuntimeModule` whole, so the factory registrations of the editor's panel models survive the link under `cl` too. Adapt: nothing.
- The engine builds with `windows-msvc-debug` again: designated initializers of `InstanceBatch` in member order, the explicit instantiations of `ScriptArgumentReader::ReadNumber` and `ScriptResultWriter::Store` (`cl` emitted the inline overrides that call them in every unit that constructs the reader or the writer), and two tests that left a `const` object default-initialised. Adapt: nothing.
