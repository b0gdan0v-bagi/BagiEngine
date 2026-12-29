# XML files over the size or nesting limit are refused, and a cut scene is not saved

- Version: 1.99.0
- Entry: hostile-size-limits-win
- Date: 2026-12-29
- Bump: minor

## Changed
- An XML file over 4 MiB or nested deeper than 256 elements is refused whole, with the reason in the log and in `content_validate`. Before, a node file of up to 256 MiB loaded, and a deeper config lost its deepest part in silence.
- Node files that nest each other are expanded within the same limits. A scene that lost content to a limit is marked (`Scene::IsCutByLimit()`) and is not saved until it is loaded again; a node file whose nested content was cut is not saved either.
- No save writes a scene or a node file nested deeper than the limit. An asset drop refuses a node file that would compose past it, and a changed node file that would is not taken into its instances.
