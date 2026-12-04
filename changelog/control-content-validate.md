# Control API: no check of a document as a whole (references, round trip, cook) after edits

- Version: 0.36.5
- Entry: control-content-validate
- Date: 2026-12-04
- Bump: patch

## Added
- Control method `content_validate {document?, cook?}`: checks the active scene, or an open document with its unsaved edits (Editor mode), as a whole: sprite, file and node references that are not there, what does not load, what a save would drop or rewrite, the findings of the UI layout validator, what a load of the saved form would not give back, and with `cook` what the cook finds. It writes nothing and answers `{document, errors, findings, ok, truncated, warnings}` (`.claude/rules/control-validate-api.md`, `docs/guide/control-api.md`).
- A field marked `drawer(sprite)` counts as a reference to a sprite of the `TextureLibrary`, and a field with `asset(...)` as one to a file. Adapt: mark a game's own sprite name fields with `drawer(sprite)` to have them checked.
