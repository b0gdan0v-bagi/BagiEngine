# Blocks: a formula over blocks of cells

Operations on `double` built as a graph and run over a block of cells at a time, for a host that owns arrays (a solver's cells). It stands beside the scalar interpreter and shares only its kernels: no `Program`, no opcode, no checker, and no content names it.

## The graph

`BlockGraph.h` holds the operations (`BlockOp`), their one definition (`RunBlockOp`) and the graph.

- An operation means what the scalar interpreter's means for `double` (`Programs/CLAUDE.md`, "Meaning of the operations"): `RunBlockOp` calls the functors of `Kernels.h` and through them `Libm.h`. A second spelling would let the two drift apart, so there is none.
- A boolean is 0 or 1, in the same registers as the numbers.
- There is no `clamp` operation: it is `select(lo > hi, lo, min(max(x, lo), hi))`.
- Folding runs `RunBlockOp` on one cell, and `BlockGraph.cpp` compiles without floating-point contraction (`../../../CMakeLists.txt`), so a folded formula and a run one cannot differ.
- What building rewrites is stated on `BlockGraph`. A rewrite is added only when it keeps the bits of every finite result, apart from the sign of a zero, so `x - x` stays.
