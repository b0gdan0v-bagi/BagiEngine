# Computed values: a formula cannot name a value, so data repeats subexpressions

- Version: 0.32.4
- Entry: data-values-named-values
- Date: 2026-12-01
- Bump: patch

## Added
- Named formulas: a document declares them in `<formulas>` (a reflected field `NamedFormulas` after `ContextDecl` and before the `Value` and `EffectScript` fields), code passes them in `CompileOptions::formulas` or `EffectOptions::formulas`, and other formulas read them by name. One read more than once or inside a loop is computed once per program run; a cycle and an unknown name are errors. Adapt: nothing.
- `CheckNamedFormulas` checks every formula of a set against a declaration. Adapt: nothing.

## Changed
- A name of a formula's text is looked up as a loop variable, then a named formula, then the rest, so a named formula wins over an enumerator. Adapt: nothing.
