# PoolString: interned identifiers

`PoolString::Intern(text)` returns the one `PoolString` for a text; `Find(text)` returns it only when it was interned before and adds nothing. `StaticPoolString.h` (`"Key"_intern`, `StaticPoolString<"...">`) makes a literal a ready entry; `PoolStringMap.h` has the hashers for maps.

## What a PoolString is

- **One pointer** to an entry that holds the length and hash, so **equality is a pointer compare**. In a `consteval` context no pool exists and equality compares the hashes.
- **Entry layout** (`PoolStringEntry.h`): hash, size, the text and a NUL, padded to 8. A `static_assert` pins the text offset because the pool lays entries out by it. The empty text is built at compile time, is not in the table and not counted.
- **A code constant costs the pool no memory:** its entry is in read-only data and registered by pointer on first use. When the text was in the pool first, that older entry wins, so `Entry()` of a constant is not necessarily its `PoolString`: use the `PoolString` (`PoolString::RegisterStatic`).
- **The pool never frees.** A `PoolString` is valid forever and cheap to copy, and a text put in the pool is a permanent cost; batches and adopted blocks make loading cheaper, not this. Only **names that come from data** (a content key, a type, a field, an event) go in; never text for display, a message or an error. A path that lets a client choose the text (`allowInterning` of the control API, `Reflection/CLAUDE.md`) is off by default; the scene methods open it only in the authoring mode (`.claude/rules/control-scene-api.md`). Readers cap one value read into a `PoolString` field (`ReaderLimits::kMaxPoolStringBytes`).

## Constants in code

- **Three ways to name a text.** `Intern(StringView)` is for names from data. `"text"_intern` is for a constant. A **named constant** is a member of a structure, `static constexpr auto name = "text"_intern;`, in an anonymous namespace of the `.cpp` (`struct Ids`), or in a header when two files need the text (`MountPoints`, `ConfigNames`), so a typo is a compile error and one text has one place; a namespace of `inline constexpr` constants counts too. A loose `_intern` is a one-off inside a function, at most two in a file; `tests/` and `tools/*/tests` are exempt from these two rules, not from the ban.
- **The ban.** `Intern` and `Find` with an array argument (a literal or a `char` buffer) are deleted templates; the parameter's name in the compiler's note is the hint. A deliberately runtime text or a buffer is `Intern(StringView(buf))`; "was it interned" is `Find(StringView{"text"})`, since `"text"_intern` would intern it.
- **The check** `CI/scripts/check_pool_strings.py` (ctest `BagiPoolStrings`) holds these rules, also for literal spellings that still compile. `CI/pool_strings_allowlist.txt` holds the exceptions, each with a reason; a row that matches nothing fails, so the list only shrinks. An app runs the script from `engine/` with its own `--allowlist`.

## Storage (`PoolStringStorage.h`)

`Details::PoolStringStorage` is the pool: table, blocks, lock, counters. `PoolString.cpp` wraps the one process-wide instance, never destroyed because a static destructor may still read a `PoolString` at exit. A test builds its own over a `CountingBlockSource` (`IsolatedPool`) to check absolute numbers.

- **Blocks** come from an `IPoolBlockSource`: a bump-only reserved virtual-memory arena on native platforms, the heap on wasm or when the reservation is refused.
- **Allocation and locks:** one huge string must not waste the room left for small ones, and a hit, the common case, must write nothing shared. The invariants that do both are in the class comment of `PoolStringStorage`.
- **Table** (`PoolEntryTable`): open addressing that grows from the stored hashes.
- **`InternBatch` with `hashes`** saves hashing what a cook stored and trusts it, so data from outside uses the form that hashes (`PoolString::InternBatch`).
- **`AllocateBlock` / `AdoptBlock`** (`PoolBlock.h`) let a loader read a cooked string section straight into pool memory. The whole block is validated before anything is linked, because the pool never frees what a bad file would leave in it (contract: `PoolString::AdoptBlock`). Corpus: `FuzzBinaryContent` (`tests/Fuzz/CLAUDE.md`).
- **`Reserve` forgives, `AllocateBlock` does not:** a hint may come unchecked from a file header, a block size may not (`PoolString.h`).

## Inspection

For tools that look at the pool or watch it grow (`src/Widgets/PoolStrings/CLAUDE.md`); nothing here is on the hit path.

- **`TakeSnapshot`** copies statistics, strings and blocks under one shared lock, so they agree, and walks the whole table: on demand, not per frame. `GetTotals()` is the per-frame read.
- **`IPoolStringObserver`** (one at a time) is told each string copied in, under the unique lock on the interning thread, so **it must not call the pool**. After a removal no call is running.
- **Growth** (`PoolStringMonitor`, `CoreManager::GetPoolStringMonitor()`): a steady frame should copy nothing into the pool, so `runtimeStrings` / `runtimeBytes` of a frame are the figures to watch (a `PoolString` made every frame from changing data is a leak). `otherStrings` (registrations, adoptions) is apart. A frame is the change since the end of the one before, so nothing falls between frames; held frames count. A steady frame of the monitor allocates nothing.
- **Recording** (`SetRecording`) keeps new runtime strings with the frame and profiler zone of the thread; **zones are known only with `ENGINE_PROFILER_ALLOC`**. The observer takes the monitor's mutex under the pool's lock, so the monitor never calls the pool while holding it.
- **Checks** (`PoolStringAnalysis`, pure over a snapshot): hash collisions (`Find` still tells the texts apart, a `consteval` equality does not) and one text in two entries, which only a wrong hash can make.

## Control method

`pool_strings` (`RegisterPoolStringsControl`) is the pool's view for tests and tools. Each call takes a snapshot, so it is not for every frame, and it interns nothing of what the client sends. Parameters: `frames?` of `growth` (1 to `kFrameHistory`), `limit?` search rows (0 to 1000), `query?` (ASCII case ignored) and `source?` (`static`, `runtime`, `adopted`) select rows only, `record?` switches recording (editor builds, else `not_available`), `reset?` drops the records after the answer. A wrong type or value is `invalid_params` and switches nothing. The answer is `PoolStringsAnswer` (`PoolStringsAnswers.h`); a `hash` is 16 hex digits, since 64 bits do not fit a JSON double.

## Loading

- **The XML and JSON readers intern one value at a time:** a batch needs the texts up front, and the target of a `PoolString` read is not stable until the end of the document, so a deferred write would dangle.
- **A batch is for a caller that holds its texts** (`EnumerateFiles`, `SaveGameService::List`, the config stems): collect, then one `InternBatch`.
- **Binary files:** a cooked `.bin` that `ConfigManager` loads goes straight into a block, with no copy and no hashing in a release build (trust rules: `.claude/rules/reflection-module.md`, "Binary Format"). A save or node file is hashed and interned in one batch at its first `PoolString` read. A block is never freed, so only a file read once for the life of the program is adopted.

## Statistics

`PoolString::GetStats()` (`PoolStringStats`, what each field covers is in `PoolString.h`). The pool is process-wide, so a test of the shared pool compares two snapshots.
