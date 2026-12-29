# The theme editor

The editor's view of `config/UIThemes.xml` (the format and what the app makes of it: `.claude/rules/ui-controls.md`, "Themes"). Editor code: the folder is built with `BE_WITH_EDITOR` only.

## The document

`ThemeDocument` takes the text of the file, answers the themes and gives the new text; no ImGui, no services, no file. It is modelled on `StringTableDocument` (`src/Widgets/StringTable/CLAUDE.md`).

**It patches the text (`XmlTextPatch`) and never saves a DOM**, so no edit gives the loaded bytes and an edit changes its own value and nothing else (comments, BOM, line breaks, quotes, the `<contrast>` rows).

- It reads what `UIThemes` reads: the first of two equal tokens in a theme counts, and a `<color>` that `UIThemes` refuses or a theme with no id is no row and is left alone. The tokens of a theme are its own, in file order; `GetColor()` falls back to the default theme like the table.
- **A colour's text form is kept**: an edited `#rrggbb` stays hex (`#rrggbbaa` once the alpha is not 255, the case of the old digits kept), anything else is `r,g,b,a`. An edit back to the file's value stages nothing.
- **A token a theme lacks** becomes a new element after the nearest earlier token (the order the tokens first appear in the file) that the theme has, else first. The panel never invents a token: `SetColor()` refuses one no theme has.
- **A duplicate** is a new theme after the last `<theme>` with the source's colours as they are now, text forms included. `XmlTextPatch::NewElement` is a leaf, so it is written in two passes: the empty `<theme id=".."/>`, then, parsing that text, its colours as children. The id is `[A-Za-z0-9_.-]+` and unused.
- The result is not given out unless `UIThemes` reads it back to the colours of the document.

## The panel

`ThemeEditorPanelModel` (no ImGui) reads the file of the loaded config `UIThemes` itself; with no such config, a cooked one or a text that does not parse the view has a line instead of themes.

- **The running table follows the edits** (`CoreManager::GetUIThemes()`): `SetColor` calls `UIThemes::Set`, so an open screen recolours at its next draw, in a theme that is not current too once it is chosen. The model remembers each colour and theme it put there; **Revert, a reload and the end of the model** give those the file's value again (`Set`), or take them out (`Remove`, `RemoveTheme`) when the file lacks them, and touch nothing else. A theme the file has after Save stays.
- **The shown theme is the table's current theme.** A choice in the panel is `UIThemes::SetTheme` (the live preview), the panel follows the app's own switch, and Revert and the end of the model put back the theme that was current before the panel chose one, unless the app chose another since. The contrast table is the shown theme's, from the document's colours with the default theme as fallback; a pair naming a token no theme has says so, and only a pair below its minimum counts in `failingCount`.
- **Save** is refused when the bytes on disk are no longer those read (the patch is of those bytes), and while `editor_state` lists the file as another editor's unsaved one (its own row is left out of that question). It writes through `ConfigManager::SaveConfigText`, then reads the file again.
- **Someone else changes the file** (a `ConfigChangedEvent` with other bytes on disk): the edits are dropped, the file is read again, every colour of it is put into the table (nothing else reloads `UIThemes`) and the view says so. A file that then cannot be read or does not parse drops nothing: unsaved edits stay, the view says why and Save is refused, until an event finds a readable file (`EditorLayout/ConfigTextDocument.h`). A file that is no well-formed XML, or is gone, sends only `ConfigReloadFailedEvent` and no `ConfigChangedEvent`: the edits stay, a toast names the config, the panel shows no line, and Save says why. With no file watch the change is found by Save, Revert or the next opening.
- **Commands** run only while the panel is open: `themeEditor.save`, `themeEditor.revert`, `themeEditor.duplicate` (the name is `newThemeName`; the copy becomes the shown theme) and `themeEditor.setColor` (the argument is a token and a colour in any text form of `UIText::ParseColor`, `panel #223344`).

## The slot and the asset

`config/panels/ThemeEditorPanel.xml` (window `Theme Editor###ThemeEditor`, hidden until `view.themeEditor`, an item of the Assets menu) binds the view of the model: the theme combo, Save, Revert, the name field with Duplicate, the slot `themeTokens` and the contrast `PanelTable`. A cell of a table has no colour of its own, so a failing pair says `Fail` in its Result column; a file with no pairs gets a line that says so.

- **`ThemeEditorSlot`** draws a row per token of the file (`GetAllTokens()` order) of the shown theme with the editor's own `Color` field drawer (`FindFieldDrawer`, `src/Widgets/FieldDrawers/CLAUDE.md`), so the swatch, the picker and the channels are those of the inspector; the model gets `SetColor` once per changed colour. A token the theme does not define itself is marked and shows the default theme's colour. The rows are made again only when `GetRevision()` or the shown theme moved, so a settled frame allocates nothing.
- The tests of the widget (`ThemeEditorPanelAssetTest.cpp`) make the model through `ThemeEditorPanelTestModel.h`, which the widget cannot hand out otherwise. Not covered: the look.
