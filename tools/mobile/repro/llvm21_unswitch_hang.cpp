// Clang 21 at -O3 does not finish this file: non-trivial loop unswitching (SimpleLoopUnswitchPass) clones the loop of TakesPartIn again and
// again, and the memory of the compiler grows with it.
//
//   clang++ -O3 -c llvm21_unswitch_hang.cpp                                  no result after 5 minutes, gigabytes of memory
//   clang++ -O3 -mllvm -unswitch-threshold=0 -c llvm21_unswitch_hang.cpp     done in seconds
//
// Reproduces with the clang 21.0.0 of Android NDK 30.0.16248370 (--target=aarch64-none-linux-android26) and with Homebrew clang 21.1.8 on
// arm64 macOS. `-Xclang -fdebug-pass-manager` shows SimpleLoopUnswitchPass running over the loops of TakesPartIn without end.
//
// The shape: `operation` and `type` are invariants of the loop, and Lookup is an inlined chain of `if`s over them and the loop's element,
// called with the two operands both ways round.
//
// Todo entry of BagiEngine: android-o3-exprchecker-hang. The engine keeps this shape out of its code (`MixedOpcodeOf`, Values/Programs/Opcode.h).

inline int Lookup(int operation, int lhs, int rhs) {
    if (operation == 2 && lhs == 5 && rhs == 3) {
        return 1;
    }
    if (operation == 2 && lhs == 6 && rhs == 3) {
        return 2;
    }
    if (operation == 2 && lhs == 7 && rhs == 3) {
        return 3;
    }
    if (operation == 2 && lhs == 3 && rhs == 6) {
        return 4;
    }
    if (operation == 2 && lhs == 3 && rhs == 7) {
        return 5;
    }
    if (operation == 2 && lhs == 8 && rhs == 1) {
        return 6;
    }
    if (operation == 2 && lhs == 1 && rhs == 8) {
        return 7;
    }
    if (operation == 2 && lhs == 9 && rhs == 6) {
        return 8;
    }
    if (operation == 3 && lhs == 6 && rhs == 3) {
        return 9;
    }
    if (operation == 3 && lhs == 7 && rhs == 3) {
        return 10;
    }
    return 0;
}

bool TakesPartIn(int operation, int type, const int* begin, const int* end) {
    for (const int* other = begin; other != end; ++other) {
        if (Lookup(operation, type, *other) != 0 || Lookup(operation, *other, type) != 0) {
            return true;
        }
    }
    return false;
}
