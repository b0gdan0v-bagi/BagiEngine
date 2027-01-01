# A project keeps its calculations in a sheet with units and limits, shown as equations and exported to LaTeX

- Version: 1.127.0
- Entry: equation-sheet
- Date: 2027-01-01
- Bump: minor

## Added
- A calculation sheet: a config `config/<Name>.xml` with the root `<Sheet>` holds named inputs and formulas in `double`, with units and limits. A formula whose units do not agree is an error at its row, and a change of the file is taken at once (`docs/guide/calculation-sheet.md`).
- One source for the numbers of a sheet: `bagi.sheet.get` and `bagi.sheet.check` in a script, `{sheet.<Sheet>.<name>}` in a UI text, `SheetLinkComponent` for a field of a component in a scene, `CoreManager::GetSheets()` in C++.
- The control methods and MCP tools `sheet_read` and `sheet_export`: an agent reads a sheet with its limits, exports it as a LaTeX document and fills a report template (`.tex` or `.md` in `assets/reports`) with its values.
- The Sheet panel of the editor draws each formula as an equation, with the numbers put in, its value and its limits, and exports LaTeX and reports.
- The formula language has `pow`, `exp`, `log`, `log10`, `sin`, `cos`, `tan`, `asin`, `acos`, `atan` and `atan2` for `float` and `double`. Their last bit follows the platform, so a deterministic simulation does not use them.
- `UIVars::Publish` sets a variable that mirrors content: `Clear()` keeps it.

## Changed
- Experimental: the names of the new functions of the formula language are reserved: a named formula, a loop variable or an app operation called `log` or `sin` is now an error, and a bare enumerator spelled so reads as the function. Rename it.
- A config file that failed to reload and then returns to its loaded text is followed by a `ConfigChangedEvent` (`Reloaded`), so a listener that was told of the failure hears that the file is good again.
