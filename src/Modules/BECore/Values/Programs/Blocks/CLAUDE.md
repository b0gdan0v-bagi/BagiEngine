# Blocks: a formula over blocks of cells

Operations on `double` built as a graph and run over a block of cells at a time, for a host that owns arrays (a solver's cells). It stands beside the scalar interpreter and shares only its kernels: no `Program`, no opcode, no checker, and no content names it.

## The graph

`BlockGraph.h` holds the operations (`BlockOp`), their one definition (`RunBlockOp`) and the graph.

- An operation means what the scalar interpreter's means for `double` (`Programs/CLAUDE.md`, "Meaning of the operations"): `RunBlockOp` calls the functors of `Kernels.h` and through them `Libm.h`. A second spelling would let the two drift apart, so there is none.
- A boolean is 0 or 1, in the same registers as the numbers.
- There is no `clamp` operation: it is `select(lo > hi, lo, min(max(x, lo), hi))`.
- Folding runs `RunBlockOp` on one cell, and `BlockGraph.cpp` compiles without floating-point contraction (`../../../CMakeLists.txt`), so a folded formula and a run one cannot differ.
- What building rewrites is stated on `BlockGraph`. A rewrite is added only when it keeps the bits of every finite result, apart from the sign of a zero, so `x - x` stays.

## The derivative

`BlockGraph::Derivative` gives the partial derivative by one input as nodes of the same graph, so the value and its derivatives share what they have in common when they are lowered together.

- **Forward mode**, one pass over the nodes in order per input, so that the derivative of `select(c, a, b)` is `select(c, a', b')` and the branch not taken brings neither a NaN nor an infinity. Reverse mode would multiply the zero adjoint of that branch by its local derivative at run time, and `0 * inf` is NaN: it is not built for this reason.
- A derivative that is the constant 0 stays 0 whatever it multiplies or divides, including a constant infinity that folding would make NaN.
- At a point that is not smooth it is the derivative of the side the operation takes: of the operand `min` or `max` returns, their NaN rule included, and of `x` for `abs` at 0. `floor`, `ceil`, `round`, comparisons and logic give 0, jumps included.

## The program

`BlockProgram.h` lowers the nodes a list of outputs needs into one instruction per node over registers of one block of cells, and runs them. No instruction is fused with another, and `Run` switches on the operation once per instruction, never per cell. Its accessors show the whole program, so another back end (generated C++) can be written from them.

- **Registers** are an array the caller owns and fills: one program runs on several threads at once, each with its own array, and `Run` allocates nothing.
- **Reuse.** A register is taken again after the last read of its value, which keeps a block in the cache. A constant's is never taken (the constants are filled once for many blocks) and neither is an output's (read after the run). The target of an instruction is never one of its operands: the loops of `RunBlockOp` are vectorised behind the compiler's overlap check, and one that writes over an operand runs cell by cell.
- **Inputs** have their registers before any instruction is placed: all of them are loaded before `Run`, so a register an earlier instruction writes would lose an input that is read later. After its last read an input's register is taken like any other, so the host loads the inputs again for every block.

## Field programs

`FieldLanguage.h` is what a formula over a field may name, `FieldProgram.h` a program that knows its sources and the frame that runs it.

- **Bindings.** Component `c` of cell `i` is `data[(index ? index[i] : i) * stride + c]`: a stride of 0 is one value for every cell, `index` a region per cell. So a host binds its arrays as they lie, structures included, and a source the program does not read may stay empty.
- **Components:** a vector is x y z, a symmetric tensor xx yy zz yz xz xy (the Voigt order), a matrix row by row.
- **Frame.** `FieldFrame` is one thread's registers on the scratch arena. It computes a list of at most a block of cells, and place `i` of a result is cell `i` of the list.
- **Threads.** The engine starts none, as `BECore` is below `TaskSystem`: the host splits the cells, each thread with a frame of the shared program. A result is of one cell alone, so neither the split nor the block size changes a bit; sums are the host's, in cell order.

## Derivative requests

`FieldRequest::derivatives` lists sources. Beside the value of a formula that is a number the program then gives the partial derivative by every component of each, in the shape of the source, 0 where the formula does not depend on it; the value and the derivatives are one program, so a common part is computed once.

A derivative by a symmetric tensor `e` is the conjugate tensor `s`, with `dw = sum over all nine of s_ij de_ij`: a diagonal component is the partial, an off-diagonal one **half** the partial by the stored component, which stands for two. So of a strain energy `s` is the stress. By a matrix it is the nine partials.

The engine gives partials only, and the host composes the field of an energy density `w`: `H = -1/(mu0 Ms) (dw/dm + the adjoint of each operator applied to dw/d(op))`.

A program gives the same bits in a cell whatever the thread count and the block size. Across platforms it need not: the transcendental functions are the platform's libm.

## The language

`FieldCompiler.h` compiles a text against a `FieldLanguage`. The parser is the scalar language's (`ParseExpression`, its limits); typing is the folder's own, and the scalar checker is not used.

- Every number is a `double`: `1/2` is 0.5.
- Names are the language's variables and constants, and `pi`. `m.x` arrives from the parser as one name and is split at the last dot. No name of the language may be that of a function, of `pi` or of another one.
- A value has a `FieldShape`. `+ -` take one shape, `*` a number and any shape, `/` divides any shape by a number.
- Components: `.x .y .z` of a vector; `.xx .yy .zz .yz .xz .xy` of a symmetric tensor, which takes `.zy .zx .yx` for the same stored ones; all nine of a matrix, row then column.
- Vectors: `vec3`, `dot`, `cross`, `length`, `normalize` (zero for a zero vector, as the scalar language).
- Tensors: `trace`, and `ddot(a, b)`, the sum of `a_ij b_ij` over all nine of two tensors of one shape, so an off-diagonal of a symmetric one counts twice.
- **Operators** are what the host computes from a stored field: `name(field)` or `name()`, the argument a variable's name and never a formula, which would take a second pass over all cells. Each is a source of its own, bound as a variable is; the host computes one only when `FieldProgram::Reads` it. What a row and a column of a matrix operator mean is that operator's contract.
- A bool comes from `true`, `false`, a comparison of numbers, `== !=` of numbers or of bools, and `&& || !`. It is the condition of `select`, and no result and no operand of arithmetic.
- `min max clamp abs floor ceil round sqrt pow exp log log10 sin cos tan asin acos atan atan2` take numbers; `lerp` two values of one shape and a number weight; `select` a bool and two values of one shape. Each means what the scalar language's means for `double`, with one difference: `pow(x, n)` with a literal integer `n` from 0 to 16 is written out as multiplications, so its last bits may differ from `pow`'s and its derivative asks no `log`.

## Units

A variable and an operator of a language state the SI unit of their data, and a constant has none. `FieldRequest::dimension` names what the formula has to give and turns the check on (`../../Units/CLAUDE.md`, "Field formulas"); without it nothing is checked, since a host may have no units to state.

## Notation

`FieldNotation.h` sets a field formula as a tree of `Values/Notation` (`../../Notation/CLAUDE.md`, "Field formulas"). The host gives the symbol of each name and, when it writes an operator its own way, that fragment.

## Tests

`tests/BECore/Block*Test.cpp` and `Field*Test.cpp`; hostile text is the fuzz target `FieldFormula` (`tests/Fuzz/CLAUDE.md`); `ValueBenchTest.Blocks` times a program against the same C++.
