# Accept in Generate damages no other asset and no other record

- Version: 1.92.8
- Entry: artgen-accept-records
- Date: 2026-12-29
- Bump: patch

## Added
- `FindProvenanceFile()`: the generation record of an accepted file, under its new or its old name. `RemoveLegacyProvenance()`.
- `unsaved` in the answers of `artgen_pick`, `artgen_accept_set`, `artgen_keep`, `artgen_retry`, `artgen_more`, `artgen_cancel`, `artgen_set`, `artgen_inbox` and in the sets of `artgen_state`: why the set's `manifest.json` could not be written.

## Changed
- Accept refuses to write over a picture that another sprite draws, and names that sprite. A drop for a new sprite skips a name whose picture is taken.
- A picture, a sound and a model of one name have a generation record each: `<file>.artgen.json` (`jump.wav.artgen.json`). Records with the old name `<name>.artgen.json` are read as before. Adapt: a tool of an app that reads records beside `assets/artgen` files looks for the new name first.
- A sprite renamed only in letter case can be accepted again. A model whose name differs only in case from one the app has is refused.
- A set manifest that could not be written is told in the panel and written again by itself.
- The Art Inbox and the Reference slot show a picture that was written again under the same path.
