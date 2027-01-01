# A calculation sheet

A calculation sheet holds the numbers of a design: inputs and formulas, with units and limits. The engine computes it and checks the units. A change of the file is taken at once, with no build. This page computes the torque that turns a screw under a load.

## The file

A sheet is a config file, `config/<Name>.xml`, whose first element is `<Sheet>`. The file name is the sheet's name.

<!-- source: docs/guide/examples/calculation-sheet/config/Screw.xml -->
```xml
<Sheet>
  <inputs>
    <input name="force" symbol="F" value="1" unit="kN" title="Force on the screw"/>
    <input name="d" symbol="d_2" value="10.5" unit="mm" title="Mean thread diameter"/>
    <input name="lead" symbol="P" value="3" unit="mm" title="Thread lead"/>
    <input name="mu" symbol="mu" value="0.12" min="0.05" max="0.3" title="Friction in the thread"/>
    <input name="halfAngle" symbol="alpha" value="15" unit="deg" title="Half angle of the thread profile"/>
  </inputs>
  <formulas>
    <formula name="torque" symbol="T" unit="N*m" title="Torque to turn the screw"
             expr="force * d / 2 * tan(atan(lead / (pi * d)) + atan(mu / cos(halfAngle)))" max="11"/>
  </formulas>
</Sheet>
```

- An input is a number with its unit. A formula reads inputs and other formulas by name, and `pi`.
- The `unit` of a formula is what its result is read in. The units of the calculation must agree with it, so a force times a length can be `N*m` and can not be `N`.
- A number written inside a formula has no unit. A quantity is always an input.
- `min` and `max` are limits, in the unit of the row. A broken limit is shown, it is not an error.
- `symbol` is optional. It is how an equation writes the name: a letter or a Greek letter by its name (`alpha`), with an optional subscript after `_` (`d_2`). Without it the name is used.

## Read it

1. Build the demo, if you have not: [Run the demo](run-the-demo.md). This page runs the demo through a script, so you need Python 3.10 or later.
2. Run the script. It starts the demo in the editor, with no window, over a copy of the example folder. So the repository stays as it is.

<!-- command -->
```bash
python3 docs/guide/scripts/calculation_sheet.py build/macos-debug/bin/BagiDemo
```

The script asks for the sheets, then for the rows of one. `sheet_read` is a method of the control API, and a tool of the engine's MCP server, so a coding agent reads the same answer.

<!-- source: docs/guide/scripts/calculation_sheet.py -->
```python
    listed = session.call("sheet_read")["sheets"]
    print("sheets:", listed)
    assert {"brokenLimits": 0, "errors": 0, "name": "Screw", "ok": True, "rows": 6} in listed

    torque = rows_of(session)["torque"]
    print("torque:", torque["value"], torque["unit"], torque["max"])
    assert abs(torque["value"] - 1.1426) < 0.0001 and torque["max"]["ok"]
```

The torque is 1.14 N*m, within its limit of 11. A row also has its formula, and a limit has its `margin` (how far the value is inside) and its `factor` (how many times over).

## Export it as LaTeX

A sheet can be written as a LaTeX document: the inputs, then each formula with its numbers put in, its value and its limits. `sheet_export` does it, also as an MCP tool. It answers the text, and writes it to the file `out`. That file is in the folder assets/reports of the project.

A file that an export wrote ends with a comment line that says so. An export replaces such a file only. Any other file there, such as a template of yours, stays as it is, and the call is refused.

<!-- source: docs/guide/scripts/calculation_sheet.py -->
```python
    latex = session.call("sheet_export", {"sheet": "Screw", "out": "assets/reports/Screw.tex"})["text"]
    assert "\\begin{document}" in latex
```

## Write a report

A report is your own document with values of the sheet in it. You write a template, a `.tex` or `.md` file in the same folder. The example has this one:

<!-- source: docs/guide/examples/calculation-sheet/assets/reports/press.tex -->
```latex
A force of {{Screw.force}} {{Screw.force:unit}} on the screw needs a torque of {{Screw.torque}} {{Screw.torque:unit}} to turn it.
The limit is {{Screw.torque:max}} {{Screw.torque:unit}}, the margin {{Screw.torque:max.margin}} {{Screw.torque:unit}}.

{{Screw.torque:equation}}
```

A placeholder is `{{Sheet.name}}` or `{{Sheet.name:form}}`. Other braces stay as they are, so LaTeX is safe.

| Form | What it becomes |
| --- | --- |
| none | the value, rounded to the row's `digits` |
| `unit` | the unit of the row |
| `equation` | the symbol and the formula as an equation (an input: the symbol and its value) |
| `max`, `min` | the bound of the limit |
| `max.margin`, `min.margin` | how far the value is inside the limit |
| `max.factor`, `min.factor` | how many times over the value is inside |

The extension of the template chooses how units and equations are written, for LaTeX or for Markdown. The filled file has the same extension.

<!-- source: docs/guide/scripts/calculation_sheet.py -->
```python
    report = session.call("sheet_export", {"template": TEMPLATE, "out": REPORT})["text"]
```

A wrong name fails the whole report, and no report is written. The message lists every problem with its line. With `text`, `sheet_export` saves the template first, so an agent needs no other way to write it. A saved template stays when the fill fails.

<!-- source: docs/guide/scripts/calculation_sheet.py -->
```python
    try:
        session.call("sheet_export", {"template": "assets/reports/typo.tex", "text": "{{Screw.torqu}}"})
```

A report is a snapshot. Nothing fills it again when the sheet changes: call `sheet_export` again.

## A wrong unit

The script gives the torque the unit `N`. A force times a length is not a force, so the save is refused and the file does not change. The message names the row.

<!-- source: docs/guide/scripts/calculation_sheet.py -->
```python
    session.call("doc_set", {"document": SHEET, "path": "formulas[0].unit", "value": "N"})
    try:
        session.call("doc_save", {"document": SHEET})
```

A sheet file that you edit by hand with a mistake has no values at all until it is right again. A number that looks current and is not would be worse than none.

## Change a number

Last, the script raises the force to 12 kN and saves. The sheet is computed again at once: the torque is 13.7 N*m, over its limit, and the margin is negative.

<!-- source: docs/guide/scripts/calculation_sheet.py -->
```python
    session.call("doc_set", {"document": SHEET, "path": "inputs[0].value", "value": 12})
    session.call("doc_save", {"document": SHEET})
```

The report that was filled before still has the old numbers. The script fills the template again.

## Read it in the app

A script reads a row by name as a number in the row's unit, and its limits:

<!-- illustration: calls of a script over the sheet of the example -->
```lua
local torque = bagi.sheet.get("Screw.torque")
local check = bagi.sheet.check("Screw.torque")   -- check.ok, check.max.margin
```

A wrong name, or a sheet with an error, raises an error with the reason. It is never `nil`.

A text on the screen shows a value with no script: write `{sheet.Screw.torque}` in it. The value is rounded to the row's `digits` significant digits, 4 when the row has none. It follows a change of the file.

## Put a value into a scene

A `SheetLinkComponent` writes values into fields of the components of its node, so a number of the design is in the scene with no script. Each link names the value, the component and the field:

<!-- illustration: a node of a scene file, the example folder has no scene of its own -->
```xml
<component type="SheetLinkComponent">
  <links>
    <item value="Screw.torque" component="ScriptComponent" field="values.torquePerForce"/>
  </links>
</component>
```

The field may be one of the component, such as `x`, or one that a script declares, such as `values.torquePerForce`. It is written again after a change of the sheet. A link that writes nothing shows in the component's `warning` and in the check of the content.

## Look at it in the editor

The Sheet panel shows the sheets of a project. Open it from the Assets menu, or search for `Sheet`.

- The list at the top shows each sheet and its state. Click a name to choose it.
- Each row is drawn as an equation, then with the numbers put in, then as its value. A limit has its margin. A broken limit is red.
- A sheet with a mistake has no values. Each error stands under its row.
- The panel follows the file, so a saved change shows at once.
- **Edit** opens the file in the config editor.
- **Copy LaTeX** and **Export LaTeX** give the whole sheet as a LaTeX document. The export is written to `assets/reports/<Name>.tex`, unless a file of yours is there.
- Each report template of the folder assets/reports has a **Fill** button. It writes the filled report into its subfolder out.

A template is the file of [Write a report](#write-a-report), with placeholders such as `{{Screw.torque}}`.

## A sheet of your own

Make `config/<Name>.xml` in your app or project with the shape above. In the editor's MCP server, the recipe "Make a calculation sheet" lets an agent create it, fill it and check it: ask it to make a sheet and give it your formulas.
