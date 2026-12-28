# Sprite names that differ only in case no longer share a file

- Version: 1.89.11
- Entry: sprite-library-files
- Date: 2026-12-28
- Bump: patch

## Changed
- A new sprite or atlas group name that differs only in case from one the app has is refused with the existing name, in a rename, an import, a client's write, an Accept and a drop: on Windows and macOS the two are one file. A slice leaves such a name out, Add and a drop take a suffix. A sound taken by Accept is checked too. Libraries that already hold such names still load and can be edited.
- After an Accept or an import saves the sprite library, an undo in the panel shows the library as unsaved.
- An import takes the folder spelling of the app when the engine spells the folder in another case.
- A drag in the sprite preview ends when its picture is loaded again.
