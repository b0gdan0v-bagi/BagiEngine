# The string table of the editor

The editor's view of `config/UIStrings.xml` (the format and what the app makes of it: `.claude/rules/ui-controls.md`, "Variables and strings"). Editor code: the folder is built with `BE_WITH_EDITOR` only.

## The document

`StringTableDocument` takes the text of the file, answers the table and gives the new text; no ImGui, no services, no file.

**It patches the text (`XmlTextPatch`) and never saves a DOM.** The file is written by people and read in a diff, and a `pugixml` re-save loses its `<string .../>` forms. So the same edits give the same bytes everywhere else (order, comments, line breaks, indentation, BOM), and no edit gives the loaded bytes. A change of an existing `<string>` is staged (`StagedChanges`, never applied to the DOM: the patch reads the DOM as loaded); new and deleted elements are held beside it.

- It reads what `UIStrings` reads: of two strings of one key in one language the first with a `text` or a plural form counts, and an element `UIStrings` refuses (no key, a `}` or a `|` in it) is no row and is left alone. Rename and delete take every copy, forms and all.
- A missing translation is no element, or an element with neither `text` nor a form; `text=""` is a translation. A new element goes after the nearest key above it in the table that its language has, else first in the language.
- A new key is `[A-Za-z0-9_.-]+`, so any file can name it with nothing to escape. A key the file already has keeps its characters.
- **Plural keys:** a key is plural once a language has a form of it, and each language then takes the forms its CLDR rules give (and those the file has). A plain text there is the form `other`: it stays `text` while only `other` is edited, and moves into the attribute `other` when another form is written or the key is made plural, because a reader that sees a form ignores `text`. A language with unknown rules keeps `text`, since its forms never answer. Missing for a plural key is a gap of `UI/UIStringGaps.h`.
- Renames are simultaneous, not a sequence (two keys can swap): whoever rewrites references to them must replace in one pass.

## References

`StringReferences.h` answers which content files name a key and rewrites them for a rename. It searches `config` (`.xml`) and `assets` (`.xml`, `.html`, `.luau`) as the file system sees them, never the table itself, and **no C++ source**: a key named in code, or built by a script, is the person's to find.

- Rewritten: `{#key}` (the grammar is `UIStrings::FindReference`) in a node file or a screen (`.ui.xml`, `.ui.html`) of the top content root or the content overlay.
- Listed only: a scene file (a write of the program loads no scene again, so the live scene keeps the old text: the Scene Editor's Save is then refused, and Save over writes the old text back), a file of a lower root (an app does not edit the engine's), a script, any other file, and an attribute whose whole value is the key (a tutorial's `text="key"`: nothing says that attribute is a key).
- A rewrite changes the references and no other byte. A loaded config is written with `ConfigManager::SaveConfigText`, so `NodeFileSync` takes a node file into its instances.

## The panel

`StringTablePanelModel` (no ImGui) reads the file of the loaded config `UIStrings` itself; with no such config, a cooked one or a text that does not parse the view has a line instead of a table.

- **The running table follows the edits** (`CoreManager::GetUIStrings()`), because a text that does not fit has to show before Save. Texts, forms and added keys go there at once; renames and deletions only at Save, since until then every `{#key}` names the old key. Revert, a reload and the end of the model put the file's strings back and remove what only the edits had; nothing else of the table is touched, and nothing at all when the model is made (the app may have set strings of its own).
- **Save** is refused while any text or form of the table cannot be drawn (`Text/CLAUDE.md`, "The string table check"), edited or not; when the bytes on disk are no longer those read (the patch is of those bytes); and while `editor_state` lists the file as another editor's unsaved one (an inspector of a config, a control client): the write would make that editor drop its edits. Its own row is left out of that question, since the first row of a file wins. It writes through `ConfigManager::SaveConfigText`, shows the new file in the table, then rewrites the references of the renames ("References"); a file `editor_state` lists as dirty is left alone, and what was not rewritten stays listed.
- **Someone else changes the file** (a `ConfigChangedEvent` with other bytes on disk): the edits are dropped, the file is read again and the view says so. A file that then cannot be read or does not parse drops nothing: unsaved edits (a cell that still holds its text too) stay, the view says why and Save is refused, until an event finds a readable file. A file that is no well-formed XML, or is gone, sends only `ConfigReloadFailedEvent` and no `ConfigChangedEvent` (`BECore/Config/CLAUDE.md`, "Hot reload and `ConfigChangedEvent`"): the edits stay, a toast names the config, the panel shows no line, and Save says why. The file side of this and of Save is `EditorLayout/ConfigTextDocument.h`, shared with the Theme Editor. With no file watch the change is found by Save, Revert or the next opening.
- **An agent's document of the same file** (`doc_open` of `config/UIStrings.xml`, `UIStringsShape`, `control-document-api.md`): while it has unsaved edits `editor_state` lists it and this panel's Save is refused; a Save of the panel changes the bytes, so the document drops its unsaved edits and says so at its next save. A save of the document changes the file under the panel, which drops its edits as for any change from elsewhere; neither reloads the running table.
- **A plural key** is one row per form (`points [few]`), so every row keeps one height for the clipper; a form that a language does not take is a disabled cell. `stringTable.makePlural` makes the selected plain key plural; only Revert takes that back.
- **Deleting** a key that content files name asks first (`stringTable.deleteConfirm`).
- **Cells** (the slot, `StringTableSlot`): a text reaches the document when its field is left or a command comes, not at each key press (until then the model already lists the file as unsaved for `editor_state` and the leave question), and only when it differs, so a visit of a missing cell makes no empty translation. One buffer holds the edited cell, because a click on a cell drawn earlier in the frame takes the keyboard before the old field is drawn again. A text too long for the buffer is read only.
- **Language:** the view lists the running table's languages and follows its current one, also when the app switches it. The end of the model puts back the language found before the first choice, unless the app chose another since.

## Fit highlight

The box asks the viewport (`ViewportTextFitHighlightEvent`) to outline every element of the active scene's canvases whose text does not fit, with a tooltip each and with every toolbar overlay off; it is on only while the panel is open with the box checked, and no preference stores it. A text cut by an ellipsis counts (`UILayoutValidatorOptions::reportCutText`): `Ellipsis` is the default overflow, so without it most buttons whose translation is too long would pass. The marks follow the running table, so a language switch or a left cell shows in the next frame.
