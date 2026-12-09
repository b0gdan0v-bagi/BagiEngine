# Editor: no theme token editor with live preview and a contrast check

- Version: 0.45.10
- Entry: editor-theme-editor
- Date: 2026-12-09
- Bump: patch

## Added
- The editor's Theme Editor panel: the tokens of a UI theme by role, a colour changed live through `UIThemes`, switching and duplicating a theme, a WCAG contrast table over the theme's `<contrast>` pairs, and Save / Revert through a text patch of the file. Adapt: nothing; the editor build of a game gets it.
- `UIContrast.h`: `RelativeLuminance`, `WcagContrastRatio` and the thresholds `kWcagAa`, `kWcagAaLarge`; `UIKeyedTables::RemoveTable`. Adapt: a game with its own contrast helper may use `WcagContrastRatio` instead.
