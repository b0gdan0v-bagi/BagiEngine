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

## Limits

`min` and `max` are a number in the row's unit or a formula of the row's dimension, evaluated after every value, so it may read any row. A broken limit is an answer (`ok` false), never an error. `margin` is positive on the allowed side, in the row's unit; `factor` is how many times over the value is inside, and exists only for a positive value and bound.

## How it computes

Each formula goes through the ordinary compiler with the other rows as `CompileOptions::constants`, so it folds to a number and adds nothing to the `ProgramPool`. A row that failed is read as a placeholder by the formulas after it: their own type and unit mistakes are still listed, and what only follows from the failed row is not.

Tests: `tests/BECore/SheetTest.cpp`.
