# Windows: the engine builds with cl again, and a clang build loses about 700 warnings

- Version: 1.122.1
- Entry: windows-msvc-build-2
- Date: 2026-12-31
- Bump: patch

## Changed
- A `NodeRef`, a `ComponentRef` and every soft reference take the size of their text on Windows too (8 bytes instead of 16), and `ObjectRef.h` no longer warns about an ignored `no_unique_address` in every file that includes it.
- The `windows-msvc-*` presets build again: the engine had four places that only clang accepts.
