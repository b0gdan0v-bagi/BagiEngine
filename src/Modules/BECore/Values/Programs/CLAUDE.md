# Programs: computed values compiled into typed code

A formula of a content file (`expr="caster.attack * 2"`) becomes a `Program`: typed instructions over registers (straight-line, but for the loops of `Lists/`), run by a `switch` interpreter. This folder holds the instruction set, the program and its pool, the builder and the interpreter, the text front end, the type checker and the compiler (`Values/CLAUDE.md` is the value, the context and the loading). Programs exist for `bool`, `int32_t`, `int64_t`, `float`, `double`, `Vec2`, `Vec3`, `Vec4`, `IVec2`, `Quat`, `Color`, every reflected enum, `PoolString` and every type an app registered (`Domain/CLAUDE.md`); any other type (`Rect`, an unregistered struct) is a load error that lists these.

Also here: `Domain/CLAUDE.md` (an app's own types and operations), `Lists/CLAUDE.md` (loops over reflected lists), `Native/CLAUDE.md` (generated C++ for programs), `../Explain/CLAUDE.md` (the traced run), `Blocks/CLAUDE.md` (operations on `double` over blocks of cells, beside the interpreter).

## The frame and the pool

Registers are 32-byte aligned objects of `kProgramRegisterBytes` (a `static_assert` holds each row type to it: `expr` on a bigger type is the load error that lists the types), a bounded number of them, on the stack of `Run` and left uninitialized: an instruction reads only a register an earlier one wrote as that type. **`Run` allocates nothing by construction**: only stack objects, no container, `String` or virtual function. A program is pure and total: it writes nothing, and `select`, `&&` and `||` have computed both operands (no control flow but the loops of `Lists/`). The interpreter's sources are compiled with `-ffp-contract=off`, so generated code can give the same bits (`Native/CLAUDE.md`).

`Instruction` has padding, so programs are compared and hashed field by field, never as bytes. Which of its operand fields are registers depends on the opcode (`Instruction.h`); `Finish` checks as a register only what it reads as one.

`ProgramPool` is process-wide and append-only, like `PoolString`: it interns by the program's code, never by its source text, so equal formulas written differently are one program, and `Get(id)` takes no lock and returns an address that never moves. It refuses a program beyond `kMaxPrograms`, so hostile content cannot grow it.

**Register images.** A value is its C++ bytes, zero-padded to the register, so equal constants are equal bytes. An enum is the index of the enumerator, and **which enum it is lives in the checker** (`ExprType` carries the `TypeDesc`, compared with `SameType`), so two enums of different names or widths never mix and the opcode is one `Enum` row. A `PoolString` is its interned pointer: `==` is a byte compare, and the pool of strings never shrinks, so a program may keep one in its constants.

## One list, one meaning

`Opcode.h` lists every typed instruction once (`BE_PROGRAM_ROWS`, operation by type; `BE_PROGRAM_MIXED_ROWS` for the pairs of two types); the opcode enum, the interpreter's `switch` and `kHasRow` are expanded from it. An operation has a type when its C++ operator or function does, and `Kernels.h` asserts that rows and concepts agree, so a type that gains an operator, or a row for an operation a type lacks, is a compile error. A new type is a row of `BE_PROGRAM_TYPES`, a `ProgramType` value and rows in the groups; `Domain` is the last row and stands for every registered type (`Domain/CLAUDE.md`). Operators are the engine's own (`Quat * Quat` is the Hamilton product); what its types lack (`Vec2` has no `-x`, `/`, `dot`; nothing orders a vector) is no row. Equality and `select` exist for every type, `lerp` for the types with a `Lerp`.

## Meaning of the operations

Operations never have undefined behaviour:

- Integer `+ - *` and unary `-` wrap (two's complement); `abs` of the minimum is the minimum.
- `add_sat`, `mul_sat`, `shl_sat` (`int`, `int64`) clamp the exact result to the range instead. `shl_sat(value, count)` is `value * 2^count`: a count of zero or less gives `value` (never a right shift), one of the width or more saturates every value but 0. All operands have one type, the count too.
- Integer `/` and `%` by zero give 0; `INT_MIN / -1` is `INT_MIN`, `INT_MIN % -1` is 0. A literal zero divisor is a load error (the checker's). `%` is for integers only.
- Floats follow IEEE (`1 / 0` is infinity, `sqrt(-1)` is NaN, a comparison with NaN is false except `!=`).
- `pow(x, y)`, `exp`, `log` (natural), `log10`, `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2(y, x)` are for `float` and `double`, angles in radians, IEEE results (NaN outside the domain, infinity on overflow and at a pole). Their last bit follows the platform's libm (`Libm.h`), so they are **not bit-equal across platforms**: a simulation that must be deterministic does not use them. Their names, as any function's, are no named formula, loop variable or app operation, and a bare enumerator spelled so reads as the function; a level spelled so is still read by a path.
- Comparisons, `&&`, `||`, `!` give `bool`; ordering is for numbers only, logic for `bool` only.
- `min`, `max`: a NaN operand gives the other. `clamp(x, lo, hi)` is `min(max(x, lo), hi)`, and `lo` when `lo > hi`.
- `lerp` is `std::lerp` (exact at 0 and 1, `t` not clamped) for `float` and `double`; a vector uses the engine's `Lerp` with a `float` weight, a `Color` the engine's `Lerp(Color)` (a NaN weight gives 0 in every channel), a `Quat` `Slerp`, the shortest arc. `round` goes away from zero on halves.
- Conversions between the four numbers: integer to integer keeps the low bits; integer to float rounds to nearest; float to integer truncates toward zero, saturates and gives 0 for NaN; `double` to `float` rounds to nearest and gives infinity beyond the range.
- `Select` takes the condition first, then the two values.
- `IVec2` arithmetic wraps like `int32_t`. Float vectors follow IEEE; `==` of vectors is componentwise and exact, so a NaN component is unequal to itself.
- `normalize` of a zero vector is zero, of a zero `Quat` the identity; `length` and `dot` are `float`. `Quat * Vec3` rotates (a non-unit `Quat` scales).
- `Extract` of a `Color` channel is an `int` 0..255; `Pack` of a `Color` clamps each `int` to 0..255, of a `Quat` does not normalize.
- A table read clamps the index to the ends of the table.

## The text of a formula

Loosest first: `||`; `&&`; `== !=`; `< <= > >=`; `+ -`; `* / %`; unary `- !`; postfix call, member and `[i]`. Binary operators group to the left; parentheses leave no node. A number has no suffix and no sign (a sign is the unary operator). `a.b.c` is one `Name`, `a.b(c)` a `Call` of the name `a.b` (the checker says why that is no function), `.x` after anything but a bare name a `Member`, `first[i]` an `Index` (what may be indexed is the checker's), `fold(list, v, body)` a `Call` (`Lists/CLAUDE.md`, "The language").

Parsing the canonical text of `PrintExpression` gives the same tree. The limits against hostile content (`ExprLimits`) include the **height of the tree**: a left-nested chain `a + b + c` grows it by one per operator while no parenthesis shows it, and the checker, the lowering and the printer recurse by it, so the limit keeps their frames inside the smallest secondary-thread stack. An error is `ProgramError{message, column}`, the column the 1-based byte of the token or node; the node of an operator is at its operator.

## The type rules

The checker is `ExprChecker.cpp` (the public functions and the core), `ExprCheckerLists.cpp` (lists, elements, folds), `ExprCheckerTables.cpp` (`at`, `ByLevel`) and `ExprMessages.h/.cpp` (the words of refusals); `ExprCheckerImpl.h` holds the class and is private to them.

`CheckExpression` types the tree. The opcode comes from `OpcodeOf(operation, type)`: **an operation exists for a type exactly when `BE_PROGRAM_ROWS` has its row**, and the error of a missing one lists the types that have it, so a new row needs no change in the checker. Registered types have their own rules (`Domain/CLAUDE.md`), so do lists (`Lists/CLAUDE.md`). The rules a reader cannot guess:

- **No implicit conversion.** Operands of `+ - * / %`, comparisons, `min`, `max`, `clamp`, `lerp` and the two values of `select` have one type; two types are an error at the second operand that names both and hints `float(x)` / `int(x)`. The conversions are the functions `int`, `int64`, `float`, `double`. `&&`, `||`, `!` and the condition of `select` need `bool`. The result is exactly the field's type (`SameType`): no widening of the whole formula either.
- **Literals** have no type of their own. An integer literal takes the type of the operand beside it, else the expected number type, else `int` (`int64` when it does not fit); a float literal is `float` or `double` and an error where an integer is needed. The operands that read the context are checked first, so a literal takes its type from either side; a subtree of literals beside none takes the expected number type, else `float` when it holds a float literal. A sign before a literal is part of it (`-2147483648` is an `int`). A literal that does not fit its type is an error; the argument of a conversion is read as it spells (`double(0.1)` is exact).
- **`==` and `!=` work for every type** except a registered one without bitwise equality; ordering and arithmetic only where `OpcodeOf` has the row. A bare name that is no level and no function is an enumerator when the other operand of `==` / `!=`, the other value of `select` or the expected type is an enum (case-sensitive, a level of the same name wins), so `Fire == ability.element` works and a bare pair `Fire != Earth` is an unknown name.
- **Components and `Pack`.** `.x` on a vector, `Quat` or `IVec2` and `.r` on a `Color` are `Extract`; on a slot that stores the component as the program computes with it (every type but `Color`) it is a slot at the component's offset. `vec2` .. `quat` and `color(r, g, b, a)` pack: an argument is a `float` (an `int` for `ivec2` and `color`), and a literal takes it.
- **Mixed pairs.** Operands of one type, or a pair of `BE_PROGRAM_MIXED_ROWS`; a literal beside a vector takes its scalar in `*` and `/` only (`v * 2`; `v + 1` is a type error). `vec3 * quat` is refused, `quat * vec3` rotates.
- **`at(i, e0, e1, ...)`** is an inline table: `i` an `int`, every entry one type, that of the operand beside it, else of the field, else of the first typed entry. Each entry must fold to a constant. A table has no type of its own: beside a name that reads the context it comes second. `ByLevel('Name', i)` is the same table copied from `CompileOptions::tables` (`Values/CLAUDE.md`, "Named tables"); its entries take the type beside it, so it waits for the typed operands as `at` does not.
- **Paths** are linked with `LinkSlot` against the field's own type, so its messages are the ones shown. A path that names no field as a whole is retried as a field with components plus one segment (`caster.velocity.x`).

## Compiling

`CompileExpression(text, declaration, expected)` is parse, check, fold, lower, and `CompileValue<T>` makes the `Value<T>` of it (`Const`, `Slot` or `Program`). **Folding** runs a node whose operands are all constants through the interpreter, so the folded value is what the program would compute; there is no algebra, and a divisor that folds to zero is a run-time 0, not an error. Running out of registers is an error of the lowering. Slot offsets are part of the code, so one text under two declarations of different offsets is two programs; where the offsets match it is one, and the pool notes each declaration (`../Explain/CLAUDE.md`, "The explanation of a value"). A shared named formula of `CompileOptions::formulas` is computed ahead of the root (`../Formulas/CLAUDE.md`). A name of `CompileOptions::constants` is a `double` constant of that compile: it folds like a literal and holds no register.

**The front end runs on the scratch arena** (`Memory/CLAUDE.md`, "Scratch arena and scopes"): tokens, trees, lowering tables and the builder's code. `LexExpression`, `ParseExpression`, `CheckExpression` return arena containers and **open no scope of their own** (it would rewind what they return): the caller holds the `ScratchScope`, `CompileExpression` for a compile, and code that calls them alone (`CalcNodes.cpp`, tests) holds its own. Nothing of the arena escapes: what is kept is copied to engine containers, and the error paths stay on the heap.

## Fusion

`Fuse` (`Peephole.h`, off with `CompileOptions::fuse` false) writes one instruction for `slot * k + b`, for a `lerp` of two fields and for a table read by a field (`BE_PROGRAM_FUSED_ROWS`). **A fused instruction computes what the code it replaces computes, bit for bit**: its kernel calls the unfused kernels, and `MulAddSlot` keeps the product in a variable of its own, because one expression `x * k + b` may be contracted into a fused multiply-add that rounds once.

## Loading and its errors

`expr` is compiled once per load, never per `Evaluate`: `Values/CLAUDE.md`, "Loading". A failed load adds nothing to the pool. Every limit and type error is such a load error; hostile text is an error, never a crash.
