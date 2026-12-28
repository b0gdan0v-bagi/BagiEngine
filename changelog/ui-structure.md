# The HTML screen compiler is split into files of one task each, and the UI readers share their parsing rules

- Version: 1.89.16
- Entry: ui-structure
- Date: 2026-12-28
- Bump: patch

## Changed
- UI: `UIWebCompiler.cpp` is split into the properties, the attributes, the tree and the writer. The screens it makes are the same.
- UI: names, numbers, colours, line numbers and `state:variable` lists are read by one set of functions. The on-screen touch button and stick share the new `InputPointerHold`.
- UI: `UIEnvironment::GetSafeAreaOverride()` and `kWcagAaLarge` are deprecated: the engine does not use them and nothing replaces them. They go in the next major release.
- Experimental: `GridZoneComponent::IsFlippedX()` and `IsFlippedY()` are removed. Read the fields `flipX` and `flipY`.
- Experimental: `RmlUiDocumentComponent::GetContextHeight()` is removed; nothing called it.
