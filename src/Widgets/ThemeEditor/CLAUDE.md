# The theme editor

The editor's view of `config/UIThemes.xml` (the format and what the game makes of it: `.claude/rules/ui-controls.md`, "Themes"). Editor code: the folder is built with `BE_WITH_EDITOR` only.

## The document

`ThemeDocument` takes the text of the file, answers the themes and gives the new text; no ImGui, no services, no file. It is modelled on `StringTableDocument` (`src/Widgets/StringTable/CLAUDE.md`).

**It patches the text (`XmlTextPatch`) and never saves a DOM**, so no edit gives the loaded bytes and an edit changes its own value and nothing else (comments, BOM, line breaks, quotes, the `<contrast>` rows).

- It reads what `UIThemes` reads: the first of two equal tokens in a theme counts, and a `<color>` that `UIThemes` refuses or a theme with no id is no row and is left alone. The tokens of a theme are its own, in file order; `GetColor()` falls back to the default theme like the table.
- **A colour's text form is kept**: an edited `#rrggbb` stays hex (`#rrggbbaa` once the alpha is not 255, the case of the old digits kept), anything else is `r,g,b,a`. An edit back to the file's value stages nothing.
- **A token a theme lacks** becomes a new element after the nearest earlier token (the order the tokens first appear in the file) that the theme has, else first. The panel never invents a token: `SetColor()` refuses one no theme has.
- **A duplicate** is a new theme after the last `<theme>` with the source's colours as they are now, text forms included. `XmlTextPatch::NewElement` is a leaf, so it is written in two passes: the empty `<theme id=".."/>`, then, parsing that text, its colours as children. The id is `[A-Za-z0-9_.-]+` and unused.
- The result is not given out unless `UIThemes` reads it back to the colours of the document.
