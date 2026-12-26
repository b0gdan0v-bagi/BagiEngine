# Editor: a new content file of any kind the engine knows can be made from nothing

- Version: 1.48.0
- Entry: content-create-any-type
- Date: 2026-12-26
- Bump: minor

## Added
- `doc_open` with `create` makes a material (`material`, with `of` naming its shader) and a node file (`node`), next to a screen, bindings and a config.
- `create: "config"` also makes `UIStrings.xml` with the language `en`, `TextConfig.xml` and a document of a content root.
- `doc_list` with `creatable: true` lists the kinds of content file: the word that makes one and its path, or the reason why none is made.
- The New popup of the Asset Browser offers the same kinds.
- `ConfigManager` makes a new document of a content root.

## Changed
- `doc_list` rows of content root documents carry their `path`, so `doc_open` finds them by it.
