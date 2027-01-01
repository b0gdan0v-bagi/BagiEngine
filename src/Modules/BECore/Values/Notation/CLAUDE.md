# Notation: the typeset form of a formula

`NotationNode` (`Notation.h`) is the one tree of a typeset formula: `BuildNotation` makes it from an `ExprAst`, `WriteLatex` (`NotationLatex.h`) and any drawing of it read it. It names no sheet and no app, and draws nothing: the caller says what each name is shown as, a symbol or a quantity.

## Parentheses

They are nodes of the tree (`Fence`), put there by `BuildNotation`, so no view decides them and two views cannot disagree. A wrong one prints another formula than the one computed, and it looks right. They come from the tree of the formula, never from the parentheses of its text:

- an operand that binds looser than its operator; comparisons are one level and do not chain, so a comparison in a comparison is fenced on either side;
- the right operand of `-` when it is a sum or a difference;
- an operand after an operator that starts with a minus;
- the operand of a unary minus when it is looser than a product, or of `!` when it is any operator;
- the base of a power unless it is a symbol or a plain number.

A fraction, a root and the argument list of a function delimit by themselves. `+` under `+` and `*` under `*` need none. A fragment the caller gives for a name gets the same rules.

## What cannot be set

A member, an index, a text, `%` and a call that is no function of the language with its arity: `BuildNotation` answers nullopt and the caller shows the text. Everything `CheckDimensions` accepts is set (`../Units/CLAUDE.md`).

## Symbols

`base` or `base_sub`. The base is ASCII letters or one Greek letter, by its name (`sigma`, `Delta`) or as itself; the subscript is letters and digits in parts separated by `,`, each part a Greek letter the same way. `ParseSymbol` (`NotationSymbol.h`) refuses everything else: it is the only way a text of a file becomes a symbol, so no file text reaches LaTeX as a command. A name with no symbol of its own is split at its `_`: the first part is the base, the others the subscript (`NameSymbol`). `pi` is π in every formula.

## Layout

`LayoutNotation` (`NotationLayout.h`) turns a tree into texts to draw and strokes, with the box of the whole; it draws nothing and knows no font, so any view can use it. The caller measures a text. Text is upright: the editor ships no italic font. What a font may lack is strokes: the brackets, which are as tall as what they hold, the root sign, `&&` and `||`.

Tests: `tests/BECore/NotationTest.cpp`, `tests/BECore/NotationLayoutTest.cpp`.
