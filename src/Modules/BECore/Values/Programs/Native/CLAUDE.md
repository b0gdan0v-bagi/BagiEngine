# Native programs: generated C++ for the interpreter's programs

Read `../CLAUDE.md` first (the opcodes, `Kernels.h`, the pool). An app keeps the interpreter: content loads, compiles and runs with no compiler on the player's machine. A **tool** of the app that loads the same content can write one C++ function per program, the executable compiles that file, and `Value::Evaluate` calls the function instead of `Run` when one is bound to the program. Opt-in per executable: with no generated file linked nothing here runs, and `Run(program, ...)` never calls generated code (it is the reference the tests compare with).

## Files

| File | Holds |
|------|-------|
| `NativePrograms.h/.cpp` | `NativeProgramEntry` (one function and the code it came from), `NativePrograms` (`Install`, `SetEnabled`, `SetWarnOnMiss`, `Counts`, `HasGeneratedCode`, `LogSummary`), `NativeProgramRegistrar` (the static object a generated file defines) |
| `ProgramCodegen.h/.cpp` | `GenerateNativeSource` (the text of one translation unit), `EmitNativeInstruction` (the statement of one instruction) |
| `NativeProgramsFlags.h/.cpp` | `--emit-native-programs=<file>`, `--interpreted`: `EmitNativeProgramsIfAsked`, `ApplyNativeProgramsFlags`, `WriteNativePrograms` |

`ProgramPool` (`../Program.h`) keeps the binding: a slot beside every program, `Native(id)` is one atomic load with acquire and no lock, and `Program` itself stays immutable.

## The key: the code, never the pool id

A pool id is the order of loading in one process and differs between runs, so it cannot name a function in a file written earlier. A function is found by `Program::CodeHash()` and bound only when the entry's result type and register, register count, `reads`, instructions, constants and text marks equal the program's (`ProgramCodeView::operator==`, the same test `SameCode` uses, written once). The source text is no part of the key: it is there for the warning. Consequences:

- A formula, a table, a context declaration or an engine change that makes other code is another program: it finds no function. **A stale or missing file is the interpreter, never a stale function.** A slot offset is part of the code, so a field that moved in a reflected class gives another hash.
- A miss is counted (`Counts().missed`: programs in the pool with no function while generated code is on; a scan, no counters) and warned **once, at `Intern`**, naming the formula and how to regenerate, only when a tool asked (`SetWarnOnMiss`, `ApplyNativeProgramsFlags`). The warning is off by default: the engine's own test executable links a set that covers part of its programs. `Install` rebinding programs already in the pool does not warn, since one `Install` per generated set would warn for every program the other sets cover.
- `Install` may run more than once (the engine's set and an app's) and binds the programs already in the pool; the pool's lock is taken before the registry's, never the other way round. The entries must outlive the process.
- **A program that calls an app's operation** (`CallDomain`) names it by the id of the registry, the order of registration, so the generated file records `ProgramDomain::Fingerprint()` (`kDomainFingerprint`, the `domainFingerprint` of those entries only; a set with no such program has no trace of it and its text is unchanged). `Install` keeps such an entry waiting and binds it only while the process's fingerprint equals it: the registrar runs while the process starts, before the app registered, so `NativePrograms::BindPending()` (called by `ApplyNativeProgramsFlags`) binds it once the same types and operations are registered in the same order. A mismatch binds nothing, counts the programs as missed and warns once. A bound entry stays bound; registering after `ApplyNativeProgramsFlags()` is not supported. The other programs of the set are never held back.
- **A text constant is matched by its text.** Its image is the address of a pool entry, another one in every process, and constants are untyped, so the builder marks the texts (`Program::TextConstants()`). `CodeHash()` folds the text's hash instead of the bytes, and the file writes the constant as `NativeTextConstant(...)`, which interns the text, so in the executable the entry holds the addresses its content's programs hold and the byte comparison and the kernels need nothing of their own. That intern runs during static initialisation: safe because the pool is made on its first use, and in time because a translation unit initialises its variables in the order of definition, the constants before the registrar.
- `SetEnabled(false)` clears every slot (`--interpreted`, the equality tests and the benchmark) and `true` rebinds.

## Same bits as the interpreter

A generated function calls the **same kernels** the interpreter's `switch` calls (`Kernels.h`, `Lists/ListKernels.h`, expanded from the same X-macro lists, so a row cannot be missing; a new row without an emitter fails the every-opcode tests), with the instruction written as a literal so the compiler sees the register numbers and offsets. `LoadConst`, `LoadTable`, `LoadTableSlot` and the store of the result are kernel functions too (`ExecuteLoadConst`, ..., `StoreResult`), so both paths have one meaning for them. The transcendental kernels call out of line into `../Libm.cpp`, so the compiler of a generated file sees no libm function to fold or rewrite. A jump is decided by the kernel too (`ExecuteLoopBegin`, `ExecuteLoopEnd` and `ExecuteBreakIf` return it), so the generated code only branches: `if (Kernel::ExecuteLoopEnd(...)) goto L<i>;`, with a label before exactly the instructions a jump goes to (an unused label is a warning) and one when a jump leaves the code. `NativeProgramEqualityTest` compares **bytes**, except the payload and sign of a NaN: LLVM folds an operation on a constant NaN to some NaN, so which one is not defined.

Equal bits need equal floating-point code, so the generated file **and** the interpreter's sources (`Interpreter.cpp`, `Peephole.cpp`, `ExprChecker.cpp`, `ExprCheckerLists.cpp`, `ExprCheckerTables.cpp`, `ExprMessages.cpp`, listed in `BECore/CMakeLists.txt`) are compiled with `-ffp-contract=off` (`/fp:precise` on plain MSVC; written from the compiler's documentation, not built by the loop). Clang's default contraction made `Dot` and `Lerp` one ulp different between two inlined kernels. Do not drop the flag from one side. A test that compares a program's bits with plain C++ is a third side: it is listed with the flag in `tests/CMakeLists.txt`.

**Drift guards** (`NativeProgramEqualityTest`): the file regenerated from the set must equal the one the build made, compared without the source text of each entry (a program another test compiled first carries that test's formula as its source, which is no part of the code); a stale constant or a moved field is a miss, never a wrong answer.

## The generator

`GenerateNativeSource(programs, {contentSet})` is deterministic: programs ordered by `CodeHash` (a tie by the code, a text constant by its text), equal programs once, nothing of the process (an address, an id, the time, a path) in the text, so a file under version control changes only when a program does. Per program: the code and the constants as `constexpr` arrays (the entry's views; the constants of a program with texts are a `const` array, beside the array of the text indices), a `static void Program_<hash>(const Context&, void* result)` (`_<n>` after the hash only for programs of the same hash) with a `RegisterImage regs[N]` and one kernel call per instruction, then a table of entries and a `NativeProgramRegistrar` that installs it while the process starts. `WriteNativePrograms` leaves the file untouched (modification time too) when the text is the same, so a build that regenerates it without a change compiles nothing.

## How an app takes it

1. A tool target of the app links the engine, **registers the app's types and operations exactly as the executable does** (`Domain/CLAUDE.md`; the same function, so the order is the same), loads the content and compiles what the app compiles (a tool is a plain `be_add_headless_executable`), calls `EmitNativeProgramsIfAsked(options, programs)` after the content loaded, and ends with the result's `exitCode` when it returns a value. Example: `tests/NativePrograms/NativeProgramsTool.cpp` (the set `BagiEngineTests` links; `NativeProgramSet.cpp` registers the toy mask first, and `ProgramDomainTypes.h` binds the set right after it, since the tests add operations of their own later).
2. `be_add_native_programs(<exe> GENERATOR <tool> [ARGS ...] [DEPENDS ...])` (`cmake/BagiEngine.cmake`): a custom command runs `<tool> --emit-native-programs=<build>/Generated/<exe>.native.cpp` and the output is a source of `<exe>`. The command depends on the tool, which links the engine, so a change of a kernel or of the generator regenerates it. Two stages: **the tool that loads the content writes the file, the executable links it**, so the tool itself never links its own output. A `PoolString` of an app is no problem: the tool and the executable load the same content.
3. The app's code registers its types and operations, then calls `ApplyNativeProgramsFlags()` before its content loads (the engine's `Application` calls nothing of this: `--interpreted` is the reference run of a comparison, and the miss warning needs the call) and may log `NativePrograms::LogSummary()` after.

On the web and when cross-compiling the tool cannot run: `be_add_native_programs` adds nothing, prints one status line and the executable keeps the interpreter. The tool and the executable must be built from the same engine: a stale file only costs speed.

## Measured

The ratios against the interpreter and the plain C++, and what the look for a bound function costs on the interpreter's path, are in `Values/CLAUDE.md`, "Benchmark".

## Not yet

- **A constant of an app's registered type that holds a `PoolString` never binds**: it is no text constant, the engine cannot see into the type, so the address in its bytes differs in the next process and the program runs in the interpreter.
- Typed locals instead of the `RegisterImage` array (the generated code still loads and stores through the registers): the benchmark (`Values/CLAUDE.md`) shows what is left over the plain C++; this is the next step if it is wanted.
- The proof on a whole app run (generated against `--interpreted`, the report bytes compared) belongs to the app's repository.
