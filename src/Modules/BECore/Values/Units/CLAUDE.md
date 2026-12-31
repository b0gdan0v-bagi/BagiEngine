# Units of a calculation

`Dimension` (`Dimension.h`) is what a quantity is made of: the exponents of the seven SI base units in half steps, so a fracture toughness in `MPa*m^0.5` is exact. `ParseUnit` (`UnitText.h`) turns a unit text into its dimension and the factor to SI; a calculation runs in SI and only reads and shows in a unit.

## Unit text

`symbol[^n]`, joined by `*` and `/`, read left to right: `/` divides by the one symbol after it, so `J/kg/K` is `J/(kg*K)`. No parentheses, no spaces, no `1/s` (write `s^-1`). `n` is a whole or half number and may be negative. An empty text is no unit, factor 1. An error carries the 1-based byte of what is wrong.

- **Symbols:** `m g s A K mol cd`, `N Pa J W Hz C V Ohm F H T S Wb`, `L bar t min h`, `rad deg rev %`. The last four are dimensionless with their factor: an angle is radians, `%` is a hundredth.
- **Prefixes** `p n u m c d h k M G T` go on the base and derived SI symbols and on `L`, `bar` and `rad` (`mL`, `mbar`, `mrad` are ordinary), not on `t min h deg rev %`. A whole symbol wins over a prefix and a symbol, so `min`, `mol`, `T`, `h`, `cd` and `Pa` mean what they say.
- **No offset units** (`degC`, `degF`): a factor cannot express the offset, and a difference of temperatures would mix silently with a temperature. Use `K`. A bare `C` is the coulomb.

`DimensionText` is the one spelling a message uses; it reads back through `ParseUnit` with the factor 1. A torque and an energy are one dimension and read `N*m`.

Tests: `tests/BECore/UnitTest.cpp`.
