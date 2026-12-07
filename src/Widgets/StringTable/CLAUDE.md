# The string table of the editor

The editor's view of `config/UIStrings.xml` (the format and what the game makes of it: `.claude/rules/ui-controls.md`, "Variables and strings"). Editor code: the folder is built with `BE_WITH_EDITOR` only.

## The document

`StringTableDocument` takes the text of the file, answers the table and gives the new text; no ImGui, no services, no file.

**It patches the text (`XmlTextPatch`) and never saves a DOM.** The file is written by people and read in a diff, and a `pugixml` re-save loses its `<string .../>` forms. So the same edits give the same bytes everywhere else (order, comments, line breaks, indentation, BOM), and no edit gives the loaded bytes. A change of an existing `<string>` is staged (`StagedChanges`, never applied to the DOM: the patch reads the DOM as loaded); new and deleted elements are held beside it.

- It reads what `UIStrings` reads: of two strings of one key in one language the first with a `text` counts, and an element `UIStrings` refuses (no key, a `}` in it) is no row and is left alone. Rename and delete take every copy.
- A missing translation is no element, or an element without `text`; `text=""` is a translation. A new element goes after the nearest key above it in the table that its language has, else first in the language.
- A new key is `[A-Za-z0-9_.-]+`, so any file can name it with nothing to escape. A key the file already has keeps its characters.
- Renames are simultaneous, not a sequence (two keys can swap): whoever rewrites references to them must replace in one pass.

## References

`StringReferences.h` answers which content files name a key and rewrites them for a rename. It searches `config` (`.xml`) and `assets` (`.xml`, `.html`) as the file system sees them, never the table itself, and **no C++ source**: a key named in code is the person's to find.

- Rewritten: `{#key}` (the grammar is `UIStrings::FindReference`) in a node file or a screen (`.ui.xml`, `.ui.html`) of the top content root or the content overlay.
- Listed only: a scene file (the Scene Editor's next Save writes the live scene, with the old text, back over it), a file of a lower root (a game does not edit the engine's), any other file, and an attribute whose whole value is the key (a tutorial's `text="key"`: nothing says that attribute is a key).
- A rewrite changes the references and no other byte. A loaded config is written with `ConfigManager::SaveConfigText`, so `NodeFileSync` takes a node file into its instances.
