# Memory: arenas and pools

Arenas (a bump pointer over a few big blocks, freed all at once) serve per-frame and per-task scratch data; pools of fixed-size blocks ("Pools") serve small objects that live and die one by one. **Neither replaces the global allocator:** `operator new` stays as it is, and an arena or a pool only serves the code that asks for it.

## The registry (`StatsRegistry.h`)

`StatsRegistry` is the table both `ArenaStats` and `PoolStats` keep their counters in; a slot's handle is move-only, so a slot has one owner. Every arena publishes its counters into a static `constinit` table, so an arena on any thread claims a slot without `CoreManager`, a lock or an allocation. A full table is not an error: that arena runs uncounted.

- **A table, not a list of arenas:** a reader must never hold a pointer to an arena, because a thread's scratch arena ends with its thread. It copies numbers out of slots and drops a slot that was released or reused during the copy.
- **The protocol** (`SlotSeqlock.h`): a reader takes the slot's epoch before its state, and a claim bumps the epoch with release and fences before it stores the fields, so a copy never mixes two owners.
- **Single writer:** only the arena that claimed a slot writes it, so publishing on the bump path is a relaxed load and store, no read-modify-write.
- `GetArenaStats()` allocates: never on a frame path. `GetArenaTotals()` does not.
- The arena name is a string literal; the registry keeps the pointer.

## LinearArena (`LinearArena.h`)

- Later chunks come from `::operator new`, not `malloc`, so `AllocTracker` shows them. Each new chunk after the first counts one overflow and is never fatal, a full caller's buffer included (heap fallback). `Reset()` and `Rewind()` keep every chunk; `Release()` frees all but the first.
- **No destructors run on `Reset()`:** `Allocate<T>` takes trivially destructible types only and returns uninitialised storage. A container on the default allocator that lives in the arena must be destroyed first.
- **Not thread-safe;** only the counters are read across threads.
- Marks rewind in reverse order. A mark from before `Reset()` or `Release()` asserts in Debug and rewinds nothing.
- Nothing is allocated or registered before the first `Allocate`, so an arena can be a `constinit` object.
- **Poisoning** (`ArenaPoison.h`): Debug fills memory the arena took back, and fresh chunks, with `kFreedPattern`; an ASan build poisons every byte past the bump pointer (alignment gaps too), so a use after `Reset` is reported where it reads.

## Scratch arena and scopes (`ScratchArena.h`)

`ScratchArena::Get()` is the calling thread's arena, a `constinit thread_local` and not a `CoreManager` service: it works on any thread, in a static initialiser or before the engine starts. The thread's end frees its chunks and its stats slot.

`ScratchScope` takes a mark and rewinds in its destructor; scopes nest like locals. **Rules:** memory of a scope must not outlive it (not returned, not stored in a longer-lived container) and must not cross to another thread; a scope ends on the thread that made it. Nothing is destroyed on rewind.

A function that returns a scratch tree opens no scope of its own: its caller holds it (`Values/Programs/CLAUDE.md`, "Compiling"). Every control call has a scope, so an answer struct dies with its reply (`Reflection/CLAUDE.md`, "Answers on the scratch arena"). Data that grows too fast to keep until the thread ends takes a local `LinearArena` instead (`XmlLayoutMerge`'s trace grows with the square of the edit count).

## ArenaAllocator (`ArenaAllocator.h`)

The EASTL allocator over a `LinearArena&`, behind `ArenaVector<T>` and `ArenaString` (declared in `Types/`, which keeps `eastl::` and the arena headers out of the PCH).

- **`deallocate` does nothing,** so a vector that grows by doubling leaves every old block in the arena until `Reset()` or the rewind: `reserve` first when the size is known. Destructors of non-trivial elements still run.
- **A default-constructed allocator binds to the thread's `ScratchArena`** (EASTL needs a default constructor). Such a container belongs to the scope alive when it is made and must not cross threads; a container of a longer life takes its arena explicitly.
- **Equality is by arena.** `offset` of the aligned `allocate` is ignored.

## Frame arena (`FrameArena.h`, `FrameAllocator.h`)

`FrameArena::Get()` is the calling thread's `LinearArena` named `Frame`, and `FrameVector<T>` takes its memory from it. It is for memory that is **handed on or kept for the rest of the frame** and given back at once after the present. There is one global frame number; `Application::RunFrame` calls `FrameArena::Advance()` once per frame that ran (a held frame too, not the manual-clock idle pass), after `frameStats.EndFrame`, which reads the use of the whole frame, and the frame-end hooks.

- **Reset:** `Advance()` resets the main thread's arena at once. **Every other thread resets lazily**, at its first `Get()` of a later frame: only the owner may reset an arena, and a pool thread cannot be reached without a lock or a hook in the pool. So an idle thread's counters show the last frame it worked in, and a late use on it is caught by the stamp, not by the poison.
- **Stamp (Debug):** a `FrameAllocator` records its frame and thread, and `allocate` asserts both are current: a `FrameVector` kept in a member and grown in a later frame, or used on another thread, trips it. `deallocate` does nothing: `reserve` first.
- **Task rule:** frame memory is valid until the end of the frame and is never kept in a member. **A task that can outlive the frame (delayed, background, anything `TaskManager` keeps past the call) must not use the frame arena or a `FrameVector`:** its thread resets the arena under the task's data. A task that finishes in the frame that made it may use its own thread's arena; memory made on one thread is never read by another. There is **no check at the capture of a task**: a captured container is invisible to a template, and a check would cost the hot path.
- **Overflow:** `kChunkSize` is not a limit. A frame that needs more takes a further chunk, counts one overflow **the first time** and keeps it, so a steady frame of any size allocates nothing after its first frames.
- **Which arena:** `ScratchScope` for what dies inside the call and may nest (a recursion's lists are given back as it unwinds); the frame arena for memory that is returned or stored until the frame ends (it would keep every nested call's lists that long); a heap container that reuses its capacity for what lives longer.

## Pools

For small objects made and freed one at a time: a freed block is the next one handed out, with no heap call and no fragmentation. **Pages** come from `::operator new`, so `AllocTracker` sees a few big blocks and not each object, and **are kept until the pool is destroyed**: a pool's memory follows its peak, never shrinks. Block size and alignment are fixed per pool; a block is at least two words (the free-list link and its mark).

- **`BlockPool`** (`BlockPool.h`): not thread-safe; can be `constinit`; `Allocate` never returns null. Debug asserts a double free, a pointer that is no block of this pool, a write after free (seen at the next `Allocate`) and a pool that dies with live blocks; an ASan build poisons freed blocks.
- **`ConcurrentBlockPool`** (`ConcurrentBlockPool.h`): for objects freed on another thread than the one that made them. A central `BlockPool` under a `Mutex`, and per thread and pool a short free list moved in batches: the hot path takes no lock, and blocks flow back so pages do not grow in a producer-consumer pattern. A thread's end gives its lists back (`DrainThreadCache()` by hand). **Lifetime rule:** a pool may die while another thread still lists blocks of it; that list is told apart by a never reused pool id and dropped untouched.
- **Opt-in** (`Pooled.h`): `BE_POOLED(T)` in the **public** section of the class body declares class-scope `operator new` / `delete`, so `New<T>`, `new T` and the `delete this` of the RefCounted bases reach the pool with no change at a call site; the macro's argument is the pool's name in the counters. **Choose `BE_POOLED` by default** (any thread may free). `BE_POOLED_SINGLE_THREAD(T)` (`SingleThreadBlockPool.h`) has no lock and fits only objects whose whole life is on one thread; Debug asserts it, Release trusts the contract.
- **Derived classes:** only `size == sizeof(T)` goes to the pool; a larger derived class stays on the heap unless it opts in itself.
- **Type pools are immortal** (`Immortal<T>`, `Immortal.h`): a static destructor may free a pooled object after the pool's own destruction and would write into freed pages. The pages stay reachable, so leak checkers stay quiet.
- **Counters:** `PoolStats.h` is the pools' table ("The registry"). **A `ConcurrentBlockPool` publishes late** (at refills and spills, every `kPublishEvery` list hits, on drain and at thread end): the registry lags per thread, so a test that reads it drains first; `GetLiveCount()` is exact only while no other thread allocates or frees. The counts are sharded per thread because one atomic shared by every thread made the pool far slower than `new` (`ConcurrentBlockPoolCostTest`, `.claude/rules/perf-project.md`).
- **Pooled blocks are invisible to the allocation counters and to `zone_allocs`** (a block never reaches `operator new`): the pool counters are where pooled objects are read.
- **Choosing the next type:** opt in a small refcounted type (block at most about 1 KB) that a steady scene creates about once per frame, or that one scene build or suite run creates about 10000 times. A rarer one stays on the heap, because a pool keeps its pages until exit. Single-thread only for a main-thread contract that a full Debug run confirms; a type made or freed on a task-pool or loader thread gets `BE_POOLED`. Read the creations from the `allocations` of `frame_stats` `pools` after a scratch opt-in, the other sources from `zone_allocs`. Task handles and frames come from size classes instead (`TaskSystem/CLAUDE.md`, "Memory of tasks").

## Counters

`ArenaStats` is the only source of arena numbers: `AllocTracker`, `FrameStats` and the control methods `frame_stats` and `memory_stats` forward it. The sums cover the arenas alive at that moment; `arenaOverflows` is the running total, not per frame. The use of the main thread's frame arena at the end of each frame is `FrameStats::frameArenaUsedBytes` (`Profiler/FrameStats/FrameStatsCollector.h`).

## Memory tags (`MemTag.h`)

`BE_MEM_TAG(UI)` counts every allocation the thread makes until the end of the scope under that `MemTag`, whoever makes it (global `operator new`, pugixml, ImGui, SDL, stb); `AllocTracker` reads the tag where it records the block (`Profiler/Alloc/CLAUDE.md`). Scopes nest, the innermost wins; a thread starts `Untagged`.

- **The tag is the thread's.** A task on another thread runs under that thread's tag, not its submitter's.
- Only with `ENGINE_PROFILER_ALLOC`; otherwise the macro costs nothing and the tag is always `Untagged`.
- Put a scope at a subsystem's coarse entry points, not in a per-element loop; a new subsystem entry takes its tag the same way. **Never in a coroutine:** it resumes on another thread, whose tag it would restore wrongly.

## EngineAllocator and ArenaAllocator: which one (`EngineAllocator.h`)

`EngineAllocator` is the allocator of the containers of `Types/` that live as long as their owner: it forwards to the global `operator new[]` / `delete[]`, so the tracker counts every block under the tag in force. It is as large as `eastl::allocator` in every build, so the debug name exists only where `EASTL_NAME_ENABLED`; it names the block for the tracker only where `ENGINE_PROFILER_ALLOC` is on too (`Profiler/Alloc/CLAUDE.md`, "Names"). All instances are equal.

- **`ArenaAllocator` is for scratch data freed at once.** An arena container never crosses its scope or its thread; anything that must outlive the scope is copied into an engine container.
- The two allocators are different types, so a `String` and an `ArenaString` (or the two vectors) do not assign or move into each other: copy by range or `append`.
