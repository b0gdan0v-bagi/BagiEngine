# Computed values: no power, shift or saturating integer arithmetic

- Version: 0.32.3
- Entry: data-values-power-saturate
- Date: 2026-12-01
- Bump: patch

## Added
- Formulas have `add_sat`, `mul_sat` and `shl_sat` for `int` and `int64`: the exact result clamped to the range; the operators keep wrapping. Adapt: nothing.

## Changed
- The names `add_sat`, `mul_sat` and `shl_sat` belong to the language: a game's domain operation of one of these names is refused at registration. Adapt: rename such an operation.
