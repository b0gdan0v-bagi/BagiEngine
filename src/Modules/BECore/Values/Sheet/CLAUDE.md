# Sheet: a calculation of named inputs and formulas with units and limits

`SheetDocument` (`SheetData.h`) is a sheet as written; `EvaluateSheet` (`SheetEvaluate.h`) gives every row with its value and limits, or every error and no value. A sheet with one error has no values at all: a number computed beside a mistake would look as good as any other.

```xml
<Sheet>
  <inputs>
    <input name="force" value="1" unit="kN" title="Force on the screw"/>
    <input name="d" value="10.5" unit="mm"/>
    <input name="mu" value="0.12" min="0.05" max="0.3"/>
  </inputs>
  <formulas>
    <formula name="torque" unit="N*m" expr="force * d / 2 * mu" max="11"/>
  </formulas>
</Sheet>
```

## Rows

- **Names** are one free name of the formula language, unique over inputs and formulas: not `true`, `false`, `pi`, a function or a type. `pi` is every sheet's.
- **Units.** A formula computes in SI (`../Units/CLAUDE.md`), in `double`; a row's `unit` is what its number is written and read in, and the dimension its formula must give. No `unit` is no dimension.
- A formula may read any row, a later one too; a cycle is an error. It reads rows and `pi` only: no context, no tables, no operation of an app.
- `digits` is how many significant digits a text shows; readers get the whole number.
- `symbol` is how an equation writes the name (`../Notation/CLAUDE.md`, "Symbols"); one that `ParseSymbol` refuses is an error of its row.

Every error says which row it is about (`SheetError`), and the library keeps the written document beside the errors, so a view shows a sheet with errors row by row.

## Limits

`min` and `max` are a number in the row's unit or a formula of the row's dimension, evaluated after every value, so it may read any row. A broken limit is an answer (`ok` false), never an error. `margin` is positive on the allowed side, in the row's unit; `factor` is how many times over the value is inside, and exists only for a positive value and bound.

## How it computes

Each formula goes through the ordinary compiler with the other rows as `CompileOptions::constants`, so it folds to a number and adds nothing to the `ProgramPool`. A row that failed is read as a placeholder by the formulas after it: their own type and unit mistakes are still listed, and what only follows from the failed row is not.

## Equations and LaTeX

`BuildSheetEquations` (`SheetEquations.h`) is the one notation of a sheet's rows, which every view of a sheet reads: the symbol, `symbol = formula`, the formula with numbers put in, the value and each limit. The numbers put in are the rows' own values in their own units, each with its unit, so the line stays true whatever the units are (`kN` times `mm` reads as `N*m`). A limit is written with the relation that holds, not the one asked for. A sheet with errors still gives symbols and equations.

`SheetToLatex` (`SheetLatex.h`) writes a computed sheet as a document that pdfTeX and the Unicode engines compile. Every text of a file in it is escaped.

## Reports

`FillSheetReport` (`SheetReport.h`) fills a template of the project with values of the sheets. A placeholder is `{{Sheet.name}}` or `{{Sheet.name:form}}`, blanks inside allowed; only text of that shape is one, so the braces of LaTeX stay. Forms: none (the value, rounded to `digits`), `unit`, `equation`, `max`, `min`, `max.margin`, `max.factor`, `min.margin`, `min.factor`. A `.tex` template gets upright units, display equations and, in `\ensuremath`, what text mode cannot set; a `.md` template gets plain units and `$$` equations. One problem (an unknown sheet, row or form, a limit the row has not, a sheet with errors) fails the whole fill, with every problem and its line.

A report is a snapshot: nothing fills it again when a sheet changes, so no file is rewritten behind the person.

**Files** (`SheetExport.h`): templates and outputs are `.tex` or `.md` under `assets/reports/`, a virtual path, so the file system confines it and redirects the write to the project or the overlay. The output has the template's extension and is not the template; a path with a second spelling of one file (a `.` part) is refused. No other path is read or written.

**An export replaces only an export.** Every file written at `out` ends with a comment line that marks it, and an existing file without the mark, or with a placeholder, stays and the call is refused before anything is written. Templates and exports share the folder, so a person's file is told apart by its content, never by its name: a spelling or a file system that folds case cannot get around that. `text` does replace the template it names.

## The sheets of a project

A project's sheet is a config, `config/<Name>.xml` with the document element `Sheet`: that makes it typed, editable, reloaded and packaged with nothing of its own. `CoreManager::GetSheets()` (`SheetLibrary.h`) holds every such config computed, named by its stem; a stem with a dot is no sheet, since a value is read as `<Sheet>.<name>`.

- A sheet is computed again when its config changes (`ConfigChangedEvent`), appears or is gone, then `GetVersion()` grows and `SheetChangedEvent` follows. A reader keeps no `SheetRow` pointer past that.
- The file is read strictly: an unknown key is an error.
- **A failed reload leaves no values.** A file that cannot be parsed keeps the manager's old document, and numbers computed from it would pass for the file's: the sheet holds the reason instead, until the file is good again.
- A lookup takes a client's text and interns nothing.

## Variables and scripts

The library mirrors every row into the variable `sheet.<Sheet>.<name>` (`FormatSheetValue`: rounded to `digits`), so a text shows it with no code. The variables are **published** (`UIVars::Publish`): the end of a Play keeps them and a state dump leaves them out, as they are the project's content and not the run's. A sheet with errors has none. A script reads the number itself (`bagi.sheet`, `LuauHost/CLAUDE.md`).

## A scene reads a sheet

`SheetLinkComponent` (`SheetLinkComponent.h`) lists links `{value, component, field}` and writes each value into that field of a component on its node: the number for a number field (a whole one for an integer), `FormatSheetValue` for a text field. The field is a path of the control API, so a script's declared field (`values.torquePerForce`) is one, which is how a script's constant follows the sheet.

- It writes by a main-thread task, since the scene update does not run while the scenes are edited: after it is attached or woken, after a sheet or its own `links` change and after the Stop of a Play, which restores the older values. It costs nothing in a steady frame, so a component added after it is found at the next of those.
- The write is a client's reflected write (range, `readonly`; a name field takes only a pooled text), told by `OnPropertyWritten`. It is no step of the edit history and marks nothing unsaved.
- A link that writes nothing leaves the field and is named in `warning` (never saved); `content_validate` reports it.

## Editing

`SheetConfig.cpp` registers the document by its root element (`Cook/CLAUDE.md`, "Editable configs") with `EvaluateSheet` as its `ConfigCheck`: `doc_save` refuses a sheet with any error, `content_validate` lists them, and `doc_open {create: "sheet"}` makes an empty one.

## The Sheet panel

`view.sheet` (`SheetPanelModel`, `src/Widgets/SheetPanel/`; the commands: `widgets-module.md`): the sheets with their state, the chosen one's rows with errors at their row, Edit (the config editor), Copy and Export LaTeX (`assets/reports/<Sheet>.tex`) and a Fill per template, which writes `assets/reports/out/` under the template's own path. An earlier export (`IsSheetExport`) is not listed as a template.

## Over the control API

`sheet_read {sheet?}` (`SheetControl.h`, also the MCP tool) is quiet. Without `sheet`: `{sheets: [{brokenLimits, errors, name, ok, rows}]}`, `ok` false for a sheet with errors, which has no rows. With it: `{name, ok, rows | errors}`, a row being `{name, value, symbol?, unit?, title?, expr?, min?, max?}` and a limit `{bound, margin, ok, factor?}`. An unknown name is `unknown_sheet`.

`sheet_export {sheet | template, text?, out?}` answers `{text, path?}`: the LaTeX of a sheet, or a filled template, `text` saving the template first. Without `out` it writes nothing but that template. A written file is reported as touched, also when the fill then fails (`report_failed`, its message listing the problems; `write_failed`). It writes files, so it is not quiet, but it is no scene write; the remote gateway does not serve it.

Tests: `tests/BECore/SheetTest.cpp`, `tests/BECore/SheetEquationsTest.cpp`, `tests/BECore/SheetReportTest.cpp`, `tests/BECore/SheetExportTest.cpp`, `tests/BECore/SheetLibraryTest.cpp`, `tests/BECore/SheetControlTest.cpp`, `tests/BECore/SheetPanelModelTest.cpp`, `tests/BECore/LuauSheetTest.cpp`, `tests/BECore/SheetLinkComponentTest.cpp`.
