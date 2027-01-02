# Blocks: a formula over blocks of cells

Operations on `double` built as a graph and run over a block of cells at a time, for a host that owns arrays (a solver's cells). It stands beside the scalar interpreter and shares only its kernels: no `Program`, no opcode, no checker, and no content names it.

## The graph

`BlockGraph.h` holds the operations (`BlockOp`), their one definition (`RunBlockOp`) and the graph.

- An operation means what the scalar interpreter's means for `double` (`Programs/CLAUDE.md`, "Meaning of the operations"): `RunBlockOp` calls the functors of `Kernels.h` and through them `Libm.h`. A second spelling would let the two drift apart, so there is none.
- A boolean is 0 or 1, in the same registers as the numbers.
- There is no `clamp` operation: it is `select(lo > hi, lo, min(max(x, lo), hi))`.
- Folding runs `RunBlockOp` on one cell, and `BlockGraph.cpp` compiles without floating-point contraction (`../../../CMakeLists.txt`), so a folded formula and a run one cannot differ.
- What building rewrites is stated on `BlockGraph`. A rewrite is added only when it keeps the bits of every finite result, apart from the sign of a zero, so `x - x` stays.

## The program

`BlockProgram.h` lowers the nodes a list of outputs needs into one instruction per node over registers of one block of cells, and runs them. No instruction is fused with another, and `Run` switches on the operation once per instruction, never per cell. Its accessors show the whole program, so another back end (generated C++) can be written from them.

- **Registers** are an array the caller owns and fills: one program runs on several threads at once, each with its own array, and `Run` allocates nothing.
- **Reuse.** A register is taken again after the last read of its value, which keeps a block in the cache. A constant's is never taken (the constants are filled once for many blocks) and neither is an output's (read after the run). An instruction may write a register it reads: cell `i` of the target is written after cell `i` of every operand is read.
- **Inputs** have their registers before any instruction is placed: all of them are loaded before `Run`, so a register an earlier instruction writes would lose an input that is read later. After its last read an input's register is taken like any other, so the host loads the inputs again for every block.
