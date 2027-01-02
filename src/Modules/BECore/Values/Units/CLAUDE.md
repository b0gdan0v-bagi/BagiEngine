# Units of a calculation

`Dimension` (`Dimension.h`) is what a quantity is made of: the exponents of the seven SI base units in half steps, so a fracture toughness in `MPa*m^0.5` is exact. `ParseUnit` (`UnitText.h`) turns a unit text into its dimension and the factor to SI; a calculation runs in SI and only reads and shows in a unit.

## Unit text

`symbol[^n]`, joined by `*` and `/`, read left to right: `/` divides by the one symbol after it, so `J/kg/K` is `J/(kg*K)`. No parentheses, no spaces, no `1/s` (write `s^-1`). `n` is a whole or half number and may be negative. An empty text is no unit, factor 1. An error carries the 1-based byte of what is wrong.

- **Symbols:** `m g s A K mol cd`, `N Pa J W Hz C V Ohm F H T S Wb`, `L bar t min h`, `rad deg rev %`. The last four are dimensionless with their factor: an angle is radians, `%` is a hundredth.
- **Prefixes** `p n u m c d h k M G T` go on the base and derived SI symbols and on `L`, `bar` and `rad` (`mL`, `mbar`, `mrad` are ordinary), not on `t min h deg rev %`. A whole symbol wins over a prefix and a symbol, so `min`, `mol`, `T`, `h`, `cd` and `Pa` mean what they say.
- **No offset units** (`degC`, `degF`): a factor cannot express the offset, and a difference of temperatures would mix silently with a temperature. Use `K`. A bare `C` is the coulomb.

`SplitUnit` gives the symbols of a text one by one, for a view that sets a unit (`../Notation/CLAUDE.md`).

`DimensionText` is the one spelling a message uses; it reads back through `ParseUnit` with the factor 1. A torque and an energy are one dimension and read `N*m`.

## The dimension check of a formula

`CheckDimensions` (`UnitCheck.h`) walks the tree of a formula with the dimension of each name from the caller. It checks units only: types are the compiler's, so a formula is compiled as well. The first disagreement is the error, with the column of the node that disagrees.

| Construct | Rule |
|-----------|------|
| `+ -`, comparisons, `min max clamp`, the two values of `select` | one dimension |
| `lerp` | the two ends one dimension, the weight none |
| `atan2(y, x)` | one dimension, the angle none |
| `*` `/` | the dimensions combine |
| unary `-`, `abs` | kept |
| `sqrt` | halved, refused when it would need a quarter |
| `pow(x, y)` | `y` none; a dimensioned `x` only with a number written as `y` (minus signs allowed) that leaves every power whole or half |
| `exp log log10 sin cos tan asin acos atan` | none in, none out |
| `floor ceil round`, conversions | none only: a rounded number would depend on the unit it was taken in |
| `&&` `\|\|` `!`, the condition of `select` | none |

- **A number literal has no dimension**, so a length or a coefficient with a unit is a named input, where the check can see it. **A written zero** is the exception: it agrees with any dimension in `+ -`, comparisons, `min max clamp` and `select`, and so does what is made of zeros alone, since zero is zero in every unit.
- **A construct without a row above is refused by name** (vectors, texts, `%`, `at`, `ByLevel`, lists, app operations, members, indexes): passing it through would report a formula as checked that was not.

## Field formulas

`CheckFieldDimensions` is the same walk for a formula over a field (`../Programs/Blocks/`), against the dimension the result has to be. The rules above hold, and:

| Construct | Rule |
|-----------|------|
| a component, `.x` or `m.x` | kept |
| `vec3` | one dimension |
| `dot`, `cross`, `ddot` | the dimensions multiply |
| `length`, `trace` | kept |
| `normalize` | any in, none out |
| a call of the host's operator | what the language gives it |

Data is in SI, so no factor is involved. A written zero as the whole formula agrees with the dimension asked.

Tests: `tests/BECore/UnitTest.cpp`, `tests/BECore/UnitCheckTest.cpp`, `tests/BECore/FieldUnitTest.cpp`.
