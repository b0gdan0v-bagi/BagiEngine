# Utils — callables and small helpers

## The callable types

| Type | Owns | Copy | Use for |
|------|------|------|---------|
| `MoveOnlyFunction<R(Args...), InlineBytes>` | yes | no, `noexcept` move | a callback that is stored (a task, a handler, a hook) |
| `FixedFunction<InlineBytes, R(Args...)>` | yes | no, `noexcept` move | a stored callback that must never allocate |
| `FunctionRef<R(Args...)>` | no | trivial copy (two pointers) | a parameter that is called only during the call |
| `ScopeGuard` | by value | no | code that runs when a scope ends; a template, no type erasure |

- **`std::function` and `eastl::function`: new code does not use them** (`BagiTypesCheck`, rule `function`; the engine has none left, a test that needs copies marks it `//-NoStd`): both need a copyable callable, so a move-only capture (`UniquePtr`, another function) forces a `SharedPtr` made only to copy it. A `std::function` can still be the source of a conversion.
- **The buffer.** `MoveOnlyFunction` keeps a callable inside when it fits (size, pointer alignment, `noexcept` move; the trait `kFunctionFitsInline<T, InlineBytes>` says so) and otherwise takes one allocation through the global `operator new`, so `AllocTracker` counts it per zone. The default `kDefaultFunctionInlineBytes` makes one function one cache line with its two pointers and holds the captures of tasks and handlers; a callable that holds a function of the same type is above it and takes the heap path. A function that holds a function must pick its buffer on purpose.
- **The heap path has its own row in `zone_allocs`:** it names the allocation `MoveOnlyFunction heap` (`Detail::NameHeapCallable()`, out of line so the header includes no profiler), so `names` shows its count per zone. The row is expected to be absent in the engine's scenes: every callback they store fits the buffer. A pool of size classes for the heap path is worth building once a scene shows more than one heap-path allocation per steady frame.
- **`FixedFunction` is not `eastl::fixed_function`:** that one copies its callable, so it cannot hold a move-only capture. Both of ours are one implementation (`Detail::FunctionImpl`); `FixedFunction` has no heap path, and a callable that does not fit is not accepted (`std::is_constructible_v` says false, and the compiler's note names the callable).
- **`operator()` is `const`** and calls the stored callable as non-const, like `std::function`: a `mutable` lambda keeps its state, and a function reached through a `const` reference can be called. Calling an empty function is an `ASSERT`ed contract violation; test `explicit operator bool` first when it may be empty.
- **A moved-from function is empty**, and the callable is destroyed exactly once (moved-from, `Reset`, overwritten by assignment, destroyed with its holder, inline or on the heap). `Reset` and assignment put the new state (empty, or the new callable) in before the old callable is destroyed, so its destructor sees a valid function and may assign it. Construction from another function type moves the callable in; storage is never shared.
- **Not `std::move_only_function`:** it promises no buffer size, so the allocation of a capture could not be reasoned about.
- **`FunctionRef` is never stored** (a member, a captured value, a returned one): it points at the callable, which a temporary lambda keeps only to the end of the full expression that calls. A `FunctionRef` built from a `FunctionRef` is a plain copy, and nothing else can be assigned to one: `ref = [&] {...};` would keep a view of a lambda that dies with the statement.
- **`ScopeGuard` runs its callable in the destructor** and cannot be copied or dismissed; `ScopeGuard guard([&] { ... });` deduces the type.
- `tests/BECore/CallablesBenchTest.cpp` times the types against `eastl::function`; `BE_CALLABLES_BENCH=<iterations>` prints the numbers. It asserts nothing on time and is not a member of the perf set (`tools/perf/CLAUDE.md`).

`Overload{lambda, lambda}` (`Overload.h`) makes one callable of several, for `std::visit`.

## Hashes and encodings

`Sha256.h` (SHA-256, HMAC-SHA256, `ConstantTimeEquals`) and `Base64.h` (the standard form and base64url) are written from their specifications, no library. They read text a peer sends: the decoders are strict, and a MAC or a secret is compared with `ConstantTimeEquals` only.

`StringUtils.h` joins texts (`Join`, with a projection) and hashes with FNV-1a: `GetHash` for text, `HashBytes` for bytes (`AsBytes` views a text as them), `FoldHash` for one step over a whole word.

`HexText.h` writes and checks lower-case hex (`AppendHexWord`, `RandomHex`, `IsLowerHex`). `RandomHex` without a source takes the system's generator, not `BECore/Random`: its ids must differ between runs.

`WideText.h` is UTF-8 text as the zero-terminated UTF-16 of a wide Windows call, without the heap for a text of a path's length; Windows only, no Windows type in its header.

`ByteStream.h` writes and reads little-endian binary: `AppendU16` / `AppendU32`, `LoadU16` / `LoadU32` for bytes already known to be there, and `ByteCursor` for a file that may be cut short or hostile. A read that does not fit moves nothing, and a count is compared with what is left, so a length taken from the file cannot wrap the position.

## Environment variables

`ReadEnvironmentVariable(name)` (`Environment.h`) is the live value of the process as UTF-8, empty counted as unset. `SDL_getenv` answers from SDL's own copy, which misses a change made through the C runtime or the OS; `ToolProcess.h` takes a secret out of the environment with `TakeEnvironmentVariable`.

## Registrations

`RegistrationToken<TOwner, &TOwner::Unregister>` (`RegistrationToken.h`) is the move-only handle of an owner that hands out numbered registrations: an owner with such an `Unregister(uint64_t)` needs no handle class of its own. It holds the owner by a raw pointer, so it must not outlive it.

`NamedRegistry<TValue>` (`NamedRegistry.h`) holds values by name behind such a handle, with a parent for the names it does not have itself. A name registered again replaces the value with a warning, and the older handle then removes nothing, so two owners of one name never remove each other's entry.

## ASCII text rules

`AsciiText.h` (`BECore::AsciiText`) answers the questions of protocol text (HTTP headers, URLs, command lines): lower case and comparison without the locale (`ToLower`, `ToLowerString`, `EqualsIgnoreCase`, `StartsWithIgnoreCase`, `EndsWithIgnoreCase`, `ContainsIgnoreCase`), character classes (`IsDigit`, `IsAlpha`, `IsHexDigit`, `IsHostCharacter`, `IsBlank` for a space or tab, `IsWhitespace` with line breaks too), trimming (`TrimBlanks` for a header value, `TrimWhitespace` for a list, `Trim` and `TrimEnd` with the caller's blank set), `ParsePort` (1..65535, digits only), control bytes (`IsControl`), name characters of files and ids (`IsNameCharacter`) and identifiers (`IsIdentifierStart`, `IsIdentifierPart`, `IsIdentifier`). A byte over 0x7F is never a letter. `UI` uses these too, with its own CSS blank set (`UIWebText::TrimSpace`: form feed counts).

`HostAddress.h` splits `host[:port]` and says which hosts are this machine (`SplitHostPort`, `IsLoopbackHost`): the characters of a host stay the caller's to check. What a bearer token may reach in clear text and what a loopback server admits both come from here.

## Tool processes

`ToolProcess.h`: `RunTool(argv, limits)` runs a program to its end (over SDL's process API; on Windows over `CreateProcessW` with `CREATE_NO_WINDOW`, since SDL cannot ask for it and a console tool started from a `WIN32` executable, which has no console to share, would open a terminal window for every run) and gives its exit code, standard output and standard error (`limits.cancel`, set by another thread, kills a tool that runs); `StartDetachedProgram(argv)` starts one that goes on without this process; `FindShaderTool(name)` finds `slangc` or `spirv-cross` (`VULKAN_SDK`, then `PATH`). `EngineTools.h` (`FindProgramScript`, `EnginePython`) finds a Python tool of the engine and the Python to run it, for the editor's panels. A tool comes from the program's roots only (`FileSystem::GetProgramRoots`), never from the open project or a content overlay: a project may come from somebody else, and pressing Export or opening a panel would run its script.

- **No shell:** `argv` is the program and its arguments as they are, so a path with a space or a quote needs no escaping and no text of a content file can become a command. On Windows `RunTool` therefore refuses a batch file, as `ChildProcess` does ("Child processes").
- **Bounded:** a tool that runs past `timeoutMs` or writes past `maxOutputBytes` (each output on its own) is killed and refused, so a hung or runaway compiler ends a cook with a message. The two outputs are polled together; draining one to its end first would hang a tool that fills the other pipe.
- **The system's own opener** (`OpenWithSystem`) is the one way to show a person a page or a folder. It opens a window on their desktop, so no test calls it: an owner of such a call lets a test put its own in.
- **A non-zero exit is a result,** not an error: the caller reads the tool's own message. An error is a program that did not start, a limit, a cancel (`limits.cancel`), or a platform with no processes (the web, a phone), which says so and still compiles.

## Child processes

`ChildProcess.h`: `ChildProcess::Start(options)` for a program that runs beside this one and is read while it runs (an agent's CLI); `RunTool` is for one that ends by itself soon. A thread of the object reads both pipes, `Poll` hands the lines of standard output (with `errorLines`, of standard error too, for a program that reports its progress there) and then the exit code over without waiting, `onActivity` wakes a sleeping loop. `FindProgram` searches `PATH` and then the usual install folders, because an application started from a desktop has a short `PATH`.

- **No shell,** here too. On Windows a batch file is refused: `cmd.exe` would read its arguments by its own rules. The refusal (`WindowsProcessText::IsBatchFile`, which the terminal asks too) reads a name as Windows does: trailing dots and blanks name the same file, and such a spelling still reaches `cmd.exe`.
- **One builder of a child's environment,** `ChildEnvironment`, for every starter here and in the terminal, so they cannot differ in how a name is compared or replaced.
- **A bare name never means the current folder.** On Windows the OS looks there before System32 and `PATH`, and the current folder may be a project from somebody else. So `ChildProcess`, `RunTool` and `StartDetachedProgram` take the file from `ResolveStartProgram`, and code that starts a program through SDL or the OS itself does the same. What a started program looks up by a bare name is its own lookup.
- **Own platform code** (`ChildProcessPosix.cpp`, `ChildProcessWindows.cpp`) because SDL 3.2 starts a process in no chosen folder.
- **Ending takes the tree:** a POSIX child leads a process group and a Windows one sits in a job, so what it started does not outlive `Terminate`. The other side of that: Ctrl+C in this process's terminal does not reach a POSIX child. A POSIX kill takes the program before its group, so a killed program answers the signal and not a code it exits with on seeing its child die.
- **The program inherits the three standard streams only** (on Linux, what has no `FD_CLOEXEC` is closed one by one, here and in the terminal up to the same limit): a held socket would keep a port of the editor taken after it.
- **What a starter holds** is in two private headers, so a handle's lifetime is written once: `WindowsProcess.h` (handles, the pipes of a program, the attribute list; no Windows type, the code is in its `.cpp`) and `PosixProcess.h` (descriptors, `argv`, the inheritable descriptors).
- **The destructor waits** for the end, at most about the kill grace.
- **A Windows command line and environment block** are made in `WindowsProcessText.h`, for every code that calls `CreateProcessW` with arguments of its own: the quoting is the C runtime's, which `cmd.exe` does not follow.
- **The whole answer of a program** is collected by `ProcessAnswer` (`ProcessAnswer.h`): bounded, with a time limit if asked, and it ends a program past either. It gives the fault, not a sentence, because each caller words it for its own reader.

## Request worker

`RequestWorker<TRequest, TReply>` (`RequestWorker.h`) is the thread, the lock and the reply slot of a transport that may not block its caller: one request at a time. It knows no HTTP, because Android posts telemetry without `HttpClient`.

- `Start` waits behind the running request and replaces one already waiting (the Todo store, "My GPU machine"): a cancelled request still answers, so the caller tells replies apart.
- `Replace` gives the running one up, and only the newest request is ever answered (telemetry).
- The destructor cancels and joins; an `abort` hook, for a call that reads no flag, is repeated until the ask has returned. An owner declares the worker after what the ask reads.

## EASTL operators

`EASTLOperators.cpp` defines the `operator new` overloads with EASTL's debug parameters (name, flags, file, line) and forwards to the plain and the aligned global operators. EASTL allocates an over-aligned array with the aligned `new[]` but frees it with the plain `delete[]`, so the pair must be safe: on Windows the replacement of the global operators (`Profiler/Alloc/GlobalOperatorNew.cpp`, in every build but the ASan one) frees every block through `_aligned_free`, where the MSVC runtime's `delete` is `free` and corrupts the Debug CRT's heap; on macOS and Linux an aligned block is `posix_memalign` memory, which `free()` takes. `tests/BECore/EastlAlignedAllocTest.cpp` holds it.

## The engine version

`EngineVersion.h` holds `MAJOR.MINOR.PATCH` of the engine (a breaking change raises MINOR below 1.0.0 and MAJOR from it: `tools/changelog/CLAUDE.md`, "Fragments").

- An app may rely on the macros `BE_ENGINE_VERSION_MAJOR/MINOR/PATCH` and `BE_ENGINE_VERSION_AT_LEAST(a, b, c)` in `#if` (the constants cannot be used there), on `BE_ENGINE_VERSION_STRING`, and on the constants `kEngineVersionMajor/Minor/Patch` and `kEngineVersion`. The string is built from the macros, so it cannot drift from the numbers.
- A version that arrives as text (a project manifest, the answer of the release check) is read by `VersionText.h`, not by `EngineVersion.h`, which the changelog tool writes.
- The numbers are changed only by `tools/changelog/changelog.py` (run by `todo-merge` with the changelog fragment of the merged entry), which rewrites the three `#define` lines; a developer never edits them.
