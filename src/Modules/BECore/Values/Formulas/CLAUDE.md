# Formulas: formulas that have a name

A **named formula** is a formula (`../Programs/CLAUDE.md`) that other formulas read by its bare name, so data writes a subexpression once:

```xml
<context total="ScoreTotal"/>
<formulas>
  <formula name="capped" expr="min(total.raw, total.cap)"/>
</formulas>
<score expr="select(capped % 10 == 0, capped, capped + 10 - capped % 10)"/>
```

It is no variable and no `let`: nothing is stored, and a name means its text wherever it is read.

## Files

| File | Holds |
|------|-------|
| `NamedFormulas.h/.cpp` | the set: names and texts, up to `kMaxNamedFormulas` |
| `NamedFormulasAccessor.h/.cpp` | `Ser::DataAccessor<NamedFormulas>`: the `<formulas>` element |

The names are resolved by the checker (`CheckExpression`, `CheckNamedFormulas`) and the sharing is the lowering's (`../Programs/`).

## From code

`CompileOptions::formulas` (and `EffectOptions::formulas` for a script) is a set the compile reads and does not keep. `NamedFormulas::Add` looks at the name only; `CheckNamedFormulas` is what finds the mistakes of formulas nothing reads yet.

## Names

- A name is one name of the formula language: no dot, not `true` or `false`.
- Lookup order of a name, or of the first segment of a dotted one: loop variable, constant of the compile (`CompileOptions::constants`), named formula, then levels, functions and enumerators. So **a named formula wins over an enumerator**, as a level does.
- A name that is also a level, a function, a type or a registered operation is an error where it is read, never a silent shadow (the context and the registries are the compile's, so the set cannot know). A loop variable may not take a formula's name. `name(...)` is no call of it.
- A formula may read any other of the set, a later one included. A cycle is an error that spells it.

## What a name means

- **One type, the one its own text gives with no hint** and no loop variable of the reader in sight: it behaves like a field of the context and does not depend on who reads it first. So a literal alone is an `int` or a `float` (write `int64(...)`, `double(...)`), and a `select` of enumerators alone is an unknown name. A literal beside a name takes the name's type. The result is a value, not a list or an element. `.x` after the name is a component of the value.
- **Computed once per run of one program**, not across fields: two `Value`s that read a name each compute it. A result several readers share is `CachedValue`'s or `Derived`'s work (`../CLAUDE.md`, "Cache").
- A name read once outside a loop is computed where it stands: the program is the one of the written-out text, the same pool id. A name read twice, or inside a loop body (of the reader or of another formula), is computed once ahead of the whole formula and **holds a register of the 32** to the end of the program, so many shared names can end in the register error.
- A constant formula folds (an `at` entry may be one) and a formula that is one field is a plain load at each use; neither holds a register. A `Value` whose whole text is such a name loads as that `Const` or `Slot` and **saves as the literal or `from`**; a program saves as its text, names and all, so it reloads only beside its `<formulas>`.
- Total and pure like every formula: a shared value computed ahead of a loop that never runs changes nothing.

## Limits and errors

- A formula with all it reads obeys the limits of one text: their parts together are at most `ExprLimits::kMaxNodes`, and the walk through the names goes no deeper than the highest tree, so a long chain of names is an error.
- An error inside a formula has the column of the reference in the reader's text and the message `named formula 'x', column N: ...`, N in the formula's own text, one prefix per formula on the way. A cycle and the two limits are said once.

## In a document

A reflected document type has a field `NamedFormulas formulas;` **after** its `ContextDecl context;` and **before** its `Value` and `EffectScript` fields (a generated `Deserialize` reads in declaration order). Every format reads and writes the same list of `formula` entries (`name`, `expr`); an empty set saves nothing. The load reads all entries, then checks every one, read or not, against the declaration of the scope with its tables. A refusal (a bad or repeated name, no `expr`, too many, a check error, no declared context, a second element in one scope) is a load error that names the document and installs nothing, so the values that read a name of it fail as unknown names.

`ValueLinkScope` keeps a copy. `Formulas()` is that of the innermost scope that has one, and **a scope with a declaration of its own and no formulas hides the outer ones**: they were checked against another context. A scope opened around one field (an editor's) sees them. The values, the trees (`<tree>`, whose printed text may name them) and the scripts of the document read them.
