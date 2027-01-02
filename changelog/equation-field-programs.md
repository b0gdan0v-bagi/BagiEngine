# A formula runs over a field of cells and gives its derivatives, its units and its LaTeX

- Version: 1.128.0
- Entry: equation-field-programs
- Date: 2027-01-02
- Bump: minor

## Added
- Experimental: a formula over a field (`Values/Programs/Blocks/`): `CompileField` turns a text over the scalars, vectors and tensors of a host into a program that runs in `double` over blocks of cells, without an allocation in a run and with the same bits for any block size and number of threads. The host owns the arrays and the threads.
- The exact derivative of such a formula by its sources: an energy density gives its field, and by the strain its stress.
- Operators the host supplies in C++ (a gradient, a strain) that a formula calls by name.
- `CheckFieldDimensions` checks the units of a field formula, and `BuildFieldNotation` sets it as an equation for the editor and LaTeX.

## Changed
- Experimental: `NotationSign` has `Cross` and `DoubleDot`: a switch over every sign needs the two cases.
