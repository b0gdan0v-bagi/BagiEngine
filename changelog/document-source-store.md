# Content documents keep their open files in one shared list

- Version: 1.112.0
- Entry: document-source-store
- Date: 2026-12-30
- Bump: minor

## Added
- `OpenDocumentList` (`BECore/Widgets/OpenDocumentList.h`) keeps the open documents of a `ContentDocumentSource`, and `RegisteredDocumentSource` holds a source together with its two registrations. An app's own document source can use both.
- `LayeredConfigFile.h` (`BECore/Config`) finds, reads and saves one XML file of the `config` layers that the program manages itself.

## Changed
- `ContentDocuments::Close` closes a shaped file (texts, UI strings, the project manifest) without unsaved edits, as it does a screen, a material and a node file; before, it always answered false for one. Adapt: nothing to do.
