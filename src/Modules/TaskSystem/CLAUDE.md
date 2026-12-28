# TaskSystem Module Guidelines

## Overview

Coroutine-based asynchronous tasks (C++20 coroutines, no exceptions: results are `std::expected<T, TaskError>`).

## Key Components

| Component | Purpose |
|-----------|---------|
| `Task<T>` | coroutine return type; move-only, not thread-safe |
| `TaskHandle<T>` | track and cancel; `GetResult()` returns `std::expected`. `Wait()` blocks on a condition variable and also returns on cancel; completion is signalled from `final_suspend`. `GetStatus()` reads a done task as `Completed`; `Cancel()` on a finished task is a no-op that keeps its result (both decided under the completion's mutex). A copyable result can be read again; a move-only one is handed out once |
| `TaskManager` | singleton: `Run()` (default `Normal` on `Background`), `RunOnMainThread()`, `RunDelayed()` (wall clock), `RunDelayedGameTime()` (game time, default `MainThread`). The scheduled job holds the handle and the handle keeps itself alive until the coroutine ends, so **dropping the returned handle is safe** (fire and forget). `SetFrameBudget()` / `ShouldYield()`: "Frame budget" |
| `ThreadPool` | workers with work stealing; an idle worker waits on the pool, so a job of any queue wakes it; `ThreadPool(InlineTag{})` is the inline pool of a single-thread build; `Fork` / `Join` of a `ForkedWork` (section "Fork and join") |
| `ParallelFor` | `ParallelFor(pool, count, minChunk, body)` / `TaskManager::ParallelFor`: a fork-join of `body(begin, end)` over chunks of `[0, count)` on the workers and the caller; no task, no handle (section "ParallelFor") |
| `TaskScheduler` | priority queues, the cooperative queue, delayed tasks on two clocks (`WallClock`: `steady_clock`; `GameTime`: moved only by `AdvanceGameTime`, which ignores NaN, infinity and negative steps) |
| `TaskLabel` | `BE_TASK_LABEL("name")`, last argument of `Run*` / `SwitchTo*`: names the profiler zone of the slice (`Profiler/CLAUDE.md`) |
| `CancellationToken` | `Create()`, `CreateLinked()`: a child sees the parent's cancellation, cancelling the child leaves the parent |
| `TaskGroup` | `Add()`, `WaitAll()`, `CancelAll()` |
| `EventAwaiter<E>` | awaits an `EventBase` event once; `WaitForEventWithTimeout<E>(time)` gives an empty `Optional` when the wall-clock time runs out first (main thread only: `TaskManager::Update` releases the timeout). A suspended await adds no allocation of its own: the connection is inline in the awaiter (`SubscriptionHolder`) and the timeout's `Detail::TimerLink` is one pooled block shared by every event type (`SubscriptionAllocationTest`); the event channel's listener list still grows at a new peak of listeners |

## Awaitables

| Awaitable | Purpose |
|-----------|---------|
| `SwitchToMainThread()` / `SwitchToBackground(priority)` | continue on the main thread / a pool thread |
| `DelayMs` / `DelaySec` | WALL-CLOCK delay: ignores clamp, pause and manual clock; does not return to the main thread. Not for animation |
| `DelayGameMs` / `DelayGameSec` / `DelayGame` | GAME-time delay (the frame deltas `CoreManager::OnGameCycle` feeds: clamp and manual clock apply, a pause does not count). Default `MainThread`: released in `Update` right before the main-thread queue drains, so it resumes in that frame. Zero, negative or NaN does not suspend. A delay equal to the sum of the frame deltas releases on that frame, but a decimal delay equal to a float frame delta (0.7) may release one frame later |
| `Yield()` | always a real re-queue. Threaded: back to the pool (a main-thread job: next frame). Single-thread: a background job goes to the cooperative queue, a main-thread job keeps the main-thread queue |
| `YieldIfNeeded()` | suspends only when the frame budget is spent; never on a threaded build or in a main-thread job. The call for a long background loop |

## Lifecycle

`Initialize`, `AdvanceGameTime`, `Update`, `Shutdown` take `PassKey<CoreManager>`:

| Method | Called from |
|--------|-------------|
| `Initialize()` | `CoreManager::InitializeCoreServices()` (app PreInit, `OnTestEnvironmentInit`), before `ConfigManager` |
| `AdvanceGameTime(seconds)` | `OnGameCycle`, once per game frame right before `Update`, with `Time::GetDeltaTime()`. Neither `RunIdleCycle` nor a held frame of a paused app advances it, so a task finished on a worker reaches the app at the next game frame. No-op outside `Initialize`..`Shutdown` |
| `Update()` | `OnGameCycle`, once per game frame: releases delayed tasks, runs main-thread tasks, then (single-thread) the background slices within the budget |
| `Shutdown()` | `OnApplicationDeinit`, `OnTestEnvironmentDeinit`: stops the scheduler, releases the waits of pool jobs ("Waiting"), joins the pool, abandons the remaining tasks |

**Tweens are not tasks** (`BECore/Animation/`). `AwaitTween(handle)` and `TweenManager::Wait(seconds)` (`TweenAwaiter.h`) resume from `TweenManager::Advance`, inline on the main thread on game time; the coroutine must already be on the main thread. Choose: `TweenManager::Wait` for an animation pause; `DelayGame*` / `RunDelayedGameTime` for a game-time timer on any thread type; `Delay*` / `RunDelayed` only for a wait that must ignore clamp, pause and manual clock (a timeout). The tween manager's `Clear()` never resumes a waiter.

## Waiting

**A pool job never calls `Wait()`, `WaitAll()` or `GetResult()` on an unfinished task**, in any build: it `co_await`s the `Task<T>`. A blocked job keeps its worker and runs nothing else, so once every worker is a waiting parent no child ever runs, and a waiting job also holds the join of `Shutdown`. A Debug build asserts on such a wait. `Shutdown` releases it before the join and cancels the awaited task (`Detail::LiveTasks::MarkPoolStopping`), so it cannot hang there; a running program gets no such rescue. `Wait()` belongs on a thread that is neither the pool's nor the main one, except the start-up `WaitAll`.

## A main loop that waits

A loop that sleeps between frames (`BECore/Time/CLAUDE.md`) is woken by the task system (`WakeMainLoop`) for what **another thread** does: a job queued for the main thread, a delayed task (the loop has to plan for the nearer deadline) and the end of a task with a handle (`CompletionEvent::Signal`), so a result somebody polls through the handle is shown without input. What the main thread does itself sends no wake (`MainThreadWake.h`: the thread of `TaskManager::Initialize`). `TaskManager::HasQueuedWork`, `GetNextWallDeadline` and `GetGameSecondsToNextDelay` say what the loop has to wait for. Only `Update` runs any of it, so a loop must not count them for frames that skip `Update`, or it never sleeps in them.

## Single-thread build

`ENGINE_SINGLE_THREAD=ON` (presets `web-*-single-thread`; Emscripten does not force it, "Browser") defines `BE_SINGLE_THREAD=1`, and `Initialize` creates an **inline** `ThreadPool`: no worker, `GetWorkerCount()` 0, `IsMainThread()` true. Scheduler, delays, main-thread queue and `TaskGroup` are unchanged.

- The inline pool's `Submit` runs the job **at once on the calling thread**. This keeps start-up alive: `ConfigManager::Initialize` runs the config loads with `Run(...)` and `WaitAll()`s before any frame, and a `co_await SwitchToBackground()` just continues inline. A deferred queue would make that `WaitAll` block for ever.
- A job submitted while an inline job runs is queued and run FIFO before the outer `Submit` returns (bounded recursion). The pool asserts it is used only from its creating thread; `Shutdown` is idempotent and later jobs are dropped.
- `Wait()` on the main thread works only for tasks that finish inline. A task parked on a delay, the main-thread queue or the cooperative queue is released by `Update`, which cannot run while the main thread waits. `SwitchToMainThread` never parks here.
- **Two deadlocks here:** an inline job that starts a child with `Run(...)` and then `Wait()` / `GetResult()` / `WaitAll()` on it (the child runs only after the outer job returns: `co_await` the child, as in every build, "Waiting"; no assert here); and, in this build only, `Run(...)` / a background `Schedule` while holding a mutex the job also takes (locked twice on one thread).
- Test guards depend on `BE_SINGLE_THREAD` only, so the web-like desktop build (`cmake/CLAUDE.md`) runs them without Emscripten.

### Frame budget

A coroutine cannot be preempted, so a long background task shares the only thread by calling `co_await YieldIfNeeded()` in its loop.

- **Threaded build:** `YieldIfNeeded()` never suspends (`ShouldYield()` reads only the stop flag and the pool kind).
- **Single-thread build:** a background task's first slice (to its first suspension) runs inline in `Run()`; the rest run in `Update`, within the budget, **at least one slice per frame** even at budget 0 (nothing starves), FIFO and round robin while time remains.
- **Only background jobs, only where the coroutine suspends.** A task that never yields runs to its end in one go. A main-thread job is never budgeted.
- The logic lives in `TaskScheduler`, chosen by `ThreadPool::IsInline()` at run time, not by `#if`, so it is testable in every build. The window is open before the first frame (the start-up `WaitAll` is safe) and spent between drains (a task started then yields at its first check): `TaskScheduler.h`.
- "A background job is on this stack" is `ThreadPool::IsRunningInlineJob()` (the outermost inline `Submit`, the jobs it queued included); `ScheduleYielded` and `ShouldYield` read it, so a main-thread job outside an inline `Submit` is never budgeted.
- `Yield()` routing: `TaskScheduler::ScheduleYielded`. `GetPendingTaskCount()` counts parked continuations. `SetBudgetClock` is for tests and not synchronized.
- **Cancellation** stays cooperative: check the token before `YieldIfNeeded()`. A drain never drops a parked slice (the frame must run to its end to free itself); `Shutdown` clears the queue and abandons the handles.
- **Limits:** `Wait()` / `WaitAll()` on the main thread for a task that yielded deadlocks. Before the first frame an explicit `Yield()` parks until frames start; `YieldIfNeeded()` never parks at start-up. The budget state needs no lock only because an inline pool has one thread.
- Set with `SetFrameBudget` or the `taskFrameBudgetMs` attribute of `ApplicationConfig.xml` (fractional ms; missing or negative keeps the default).

### Browser

On Emscripten the default is the **threaded** build: `-pthread` everywhere, workers as on the desktop, and the page needs cross-origin isolation (`SharedArrayBuffer`). The single-thread build is the option the frame budget exists for.

- **The pool is sized in two places that must agree.** `TaskManager::kMaxWorkerThreads` caps the workers; `BE_WEB_THREAD_POOL_SIZE` (`cmake/BagiWeb.cmake`) is `-sPTHREAD_POOL_SIZE`, the Web Workers loaded **before** `main()`. The main thread blocks at start-up (`ConfigManager::Initialize` -> `WaitAll`), and a worker that only the main thread's event loop could create would never start, so the pool is the workers plus one. A `static_assert` in `TaskManager.cpp` and `tools/web/tests/check_bagi_web.cmake` keep them together. No `PROXY_TO_PTHREAD`: `main()` and the SDL loop stay on the main thread, which owns the canvas (link flags: `cmake/BagiWeb.cmake`).
- **Blocking on the main thread** busy-spins (browsers forbid `Atomics.wait` there). The start-up `WaitAll` is short; a long main-thread `Wait()` stays a DON'T. A **Debug** build (`-sASSERTIONS`) prints "Blocking on the main thread is very dangerous" once to `console.error`: harmless, so its browser smoke needs `--allow-console "Blocking on the main thread is very dangerous"`; a Release build that prints it fails.
- **EASTL atomics are ARM assembly** (`eastl::cpu_pause()`, the barrier of `eastl::atomic`) and do not assemble for wasm: use `std::atomic` only.

## ParallelFor

For data-parallel work inside one frame step (the particle geometry, `BECore/Particles/CLAUDE.md`), where a task per slice would cost more than the slice. Contract in `ParallelFor.h`; what the code does not say:

- **Who runs the chunks.** The caller opens the call to up to `workers` workers (`ThreadPool::RunShared`) and claims chunks in the same loop as they do (`fetch_add` on a counter); the ranges are fixed by `count`, `minChunk` and the worker count. Which thread runs which chunk is timing.
- **The caller spins only for the workers still inside the call** (`yield`, never `Wait()`, a condition variable or a lock): each is in its last chunk, which is bounded by its size, and the main thread never sleeps on the pool. A pool whose workers are all busy, a call from inside a chunk and a call from a pool job all finish by the caller's own chunks.
- **Inline cases:** `count == 0` (nothing), the inline pool of a single-thread build, a pool with no worker, a stopped pool and fewer than `2 * minChunk` indices run `body(0, count)` once on the caller and ask no worker; `TaskManager::ParallelFor` does the same before `Initialize` and after `Shutdown`. The result is the same everywhere.
- **Lifetime.** The call's state is on the caller's stack, in a list of the pool that a free worker looks at before the queues. The caller takes it off the list before it waits, so a late worker finds nothing. **No helper jobs in the queues:** one per worker and call outlives a call the workers were late for, so on a loaded machine they pile up without a bound and the queues grow in a steady frame. A call allocates nothing, the first one and one with every worker busy included (`ParallelForTest`; the counts need `macos-profile`).
- Each chunk is the zone `ParallelFor chunk`, so a trace shows them on the worker threads.

## Fork and join

For work that starts now and is needed later on the same path, where the join must not depend on a free worker (Box2D's task callbacks in the `Physics` module). Contract in `ThreadPool.h`; what the code does not say:

- **Why not `Submit` and a flag.** A queued job cannot be taken back: a join that waits for it deadlocks on a busy pool or from a pool job, and a "claim flag" that lets the joiner do the work leaves stale jobs that pile up in the queues.
- **One mechanism with `ParallelFor`.** `RunShared` and `Fork` offer a record in the owner's memory on one list, listed while it has places left; whoever takes the last place, or the owner who retracts it, unlinks it. Workers look there before their queues, the newest offer first.
- **Shutdown** leaves the offers listed: a worker that is leaving takes none of them any more, and their `Join` runs them.

## Best Practices

### DO
- `co_await SwitchToMainThread()` before touching UI or scene state.
- Pass a `CancellationToken` to long tasks and check it.
- In a long background loop, check the token, then `co_await YieldIfNeeded()` after each unit of work: free on a threaded build, it keeps the single-thread page drawing.
- `TaskGroup` for related tasks; `Critical` only for urgent work; check the `std::expected` of `GetResult()`.

### DON'T
- Schedule a game-time delay from a worker when the run must be deterministic: it counts from whatever game time the main thread has reached. Schedule it from the main thread.
- Write outside its own range `[begin, end)` in a `ParallelFor` body, or block in it on the caller or on another chunk (it runs on several threads at once; the caller waits for it).
- Block the main thread with `Wait()`. Only start-up does (`ConfigManager::Initialize`, `WaitAll` over background tasks).
- `Wait()` on the main thread for a `ThreadType::MainThread` task: that queue drains in `Update`, so it blocks for ever.
- Create tasks in a tight loop without yielding, or run a long background task that never yields (freezes the single-thread page).
- Ignore cancellation tokens; hold locks across `co_await`.
- `Task::GetResult()` on a task suspended on the pool: it resumes the coroutine in a loop and races the pool. Start it with `TaskManager::Run(...)` and wait on the handle (`.claude/rules/tests-module.md`).
- `co_await` a `TaskHandle`: it is not awaitable. `co_await` the `Task<T>`, or `Wait()` where "Waiting" allows it.
- Count on a task surviving `Shutdown()`: queues are dropped, so a parked task is never resumed; every unfinished task is abandoned (`Detail::LiveTasks::AbandonAll()`: the handle becomes `Cancelled`, the frame is freed with the last handle).
- Start tasks after `Shutdown()`: dropped and never abandoned, so `Wait()` blocks for ever.

## Tasks are move-only

- A job is a `MoveOnlyFunction<void()>` (`TaskQueue::TaskFunc`), moved scheduler -> queue -> worker, never copied; clearing a queue destroys each job once. A worker keeps the job it ran until it takes another.
- Priority queues are `Detail::MovableHeap` (`eastl::priority_queue` copies on push); equal keys are not FIFO.

## Memory of tasks

A submitted task allocates nothing in steady state, on every route (`TaskAllocationTest`, the perf entry `task-submit-cost`; the counts need the `macos-profile` preset).

- **The job** is a `MoveOnlyFunction` with the 48-byte inline buffer: the start job of `Run*` and the awaitables' captures (a handle or a `coroutine_handle` plus a `TaskLabel`, 16 bytes) fit. A capture above the buffer is one heap block per job (`kFunctionFitsInline<T>` says which).
- **The queues** (`TaskQueue`, the inline pool's queue, the scheduler's cooperative queue) are `Detail::MoveRing`: one array that only grows to the peak and never shrinks, so a steady queue never touches the heap. `ProcessMainThreadTasks` and `ProcessDelayedTasks` take the storage of a member batch out under their mutex, so a frame with tasks builds no vector (a nested call finds the member empty and allocates as before).
- **`LiveTasks`** is an intrusive list through the handles (`_liveNext` / `_livePrev`, guarded by its mutex).
- **The handle and the coroutine frame** come from `Detail::TaskMemory`: size-class `ConcurrentBlockPool`s (classes up to `kMaxPooledSize`, named `Task memory <size>`), because frames of different coroutines differ in size and the thread that ends a task frees them. The promise and `TaskHandle<T>` have a class `operator new` and a **sized** `operator delete`: the size picks the class, so an allocation and its free must agree on it (a virtual destructor passes the dynamic size). Blocks are aligned as the default `operator new` of the target (16 on desktop, 8 on wasm32), because the frame has no aligned form: `TaskMemory::kBlockAlignment` is that value, and the pools only need every class size to be a multiple of it. A frame above the last class goes to the heap, so an app's coroutine that keeps more than about 1 KB across a suspension still allocates.
- **The end of a task under `cl`:** `cl` keeps the handle that `await_suspend` returns in the coroutine frame, so `FinalAwaiter` must not signal in its body (the waiter frees the frame, `cl` then writes to it). It returns `CompletionEvent::GetSignalHandle()` instead, a hand-made frame head whose resume is `Signal()`. Any other awaiter whose `await_suspend` returns a handle must not let the frame die inside it.
- **Pooled blocks are invisible to `zone_allocs`** (only their pages come from `operator new`) and are counted in the `pools` of `frame_stats`. Pages stay until exit: the memory follows the peak of tasks alive at once.

## Thread Safety

`TaskManager`, `ThreadPool`, `TaskScheduler`, `TaskHandle<T>` and `CancellationToken` are thread-safe, except the frame-budget state of `TaskScheduler`, which only the one thread of an inline pool touches (details: `TaskScheduler.h`).
