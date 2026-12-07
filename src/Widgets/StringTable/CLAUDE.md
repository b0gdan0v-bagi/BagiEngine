# The string table of the editor

The editor's view of `config/UIStrings.xml` (the format and what the game makes of it: `.claude/rules/ui-controls.md`, "Variables and strings"). Editor code: the folder is built with `BE_WITH_EDITOR` only.

## The document

`StringTableDocument` takes the text of the file, answers the table and gives the new text; no ImGui, no services, no file.

**It patches the text (`XmlTextPatch`) and never saves a DOM.** The file is written by people and read in a diff, and a `pugixml` re-save loses its `<string .../>` forms. So the same edits give the same bytes everywhere else (order, comments, line breaks, indentation, BOM), and no edit gives the loaded bytes. A change of an existing `<string>` is staged (`StagedChanges`, never applied to the DOM: the patch reads the DOM as loaded); new and deleted elements are held beside it.

- It reads what `UIStrings` reads: of two strings of one key in one language the first with a `text` counts, and an element `UIStrings` refuses (no key, a `}` in it) is no row and is left alone. Rename and delete take every copy.
- A missing translation is no element, or an element without `text`; `text=""` is a translation. A new element goes after the nearest key above it in the table that its language has, else first in the language.
- A new key is `[A-Za-z0-9_.-]+`, so any file can name it with nothing to escape. A key the file already has keeps its characters.
- Renames are simultaneous, not a sequence (two keys can swap): whoever rewrites references to them must replace in one pass.
