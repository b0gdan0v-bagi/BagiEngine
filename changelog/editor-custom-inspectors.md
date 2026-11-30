# Editor: no custom inspectors by field type (an anchor is a dropdown, an asset is a picker)

- Version: 0.31.30
- Entry: editor-custom-inspectors
- Date: 2026-11-30
- Bump: patch

## Added
- The inspector draws a field by a registered drawer: by the field's type (colour, vectors, the UI anchor as one grid widget) or by the field attribute `drawer(<name>)`; asset and sprite pickers with a preview and a node reference picker are drawers too (`src/Widgets/SceneEditor/CLAUDE.md`). Adapt: nothing; a game registers a drawer of its own for a type of its own.
- `IPropertyVisitor::VisitCustom(name, FieldTypeId, void*, changed)` offers a reflected enum or a compound value to the visitor by type first; one that takes it gets no other call for it. `FieldAttributes::drawer` holds the attribute. Adapt: a visitor that wraps another forwards `VisitCustom`.
