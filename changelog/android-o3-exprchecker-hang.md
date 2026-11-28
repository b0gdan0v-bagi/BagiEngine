# NDK Clang 21 at -O3 never finishes ExprChecker.cpp, so Android Release is forced to -O2

- Version: 0.31.10
- Entry: android-o3-exprchecker-hang
- Date: 2026-11-28
- Bump: patch

## Added
- `tools/mobile/compile_limit.py --build <build>`: compiles each source of a build alone under a time limit and names those the compiler does not finish; `tools/mobile/repro/llvm21_unswitch_hang.cpp` is the standalone reproducer of the LLVM 21 hang.

## Changed
- Android Release builds with the NDK's `-O3` again: `MixedOpcodeOf` reads a `constexpr` table instead of a chain of comparisons, which LLVM 21's loop unswitching cloned without end inside `ExprChecker.cpp`. A game's own sources are now `-O3` too.
