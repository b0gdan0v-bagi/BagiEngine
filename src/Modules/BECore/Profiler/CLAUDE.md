# Profiler — zones, frame marks, counters, allocations

How to use it (flags, Perfetto, sampling profilers, measured costs): `HowToProfile.md`. The build options `ENGINE_PROFILER`, `ENGINE_PROFILER_ALLOC`, `ENGINE_PROFILER_TRACY` and the preset `macos-profile`: `cmake/CLAUDE.md`.

## The stats build (`ENGINE_PROFILER_STATS`)

The light profiler for a shipped build, the web page included: a Release build with the zones, the frame ring, the overlay and its trace export (presets `*-release-stats`). No Tracy and no `--trace` (the web has no command line, so the ring export is the way out). The web presets count no allocations (`AllocPlatform` is not checked under wasm), and the overlay says so. The web smoke waits for the `Profiler: stats build` line that `Application` logs at start.

## The contract

- **Code is marked only with the macros of `Profile.h`** (in the PCH), and no backend name appears outside `Backends/`. With `BE_PROFILER=0` a macro does not evaluate its arguments, so they must have no side effect the program needs.
- Only the macros compile out. The recorder and the rest compile in every build, so the Debug tests cover the logic and drive a recorder directly.
- **A zone name is a string literal** (the address of its static `ProfileSite` is the zone's identity), or a text and a site that live as long as the process (the script zones). A thread name may be built at run time; counters are named by literals.
- **Zones are coarse:** a frame stage, a system, a task, one rollout of a search. A function called millions of times a second gets no zone: the sampling profiler sees it.

## Why not a CoreManager service

`Profiler` and the allocation counters are static classes over `constinit` globals (the one place the "no globals" rule is broken on purpose): zones run on every thread, the global `operator new` runs before `main` and after `CoreManager` is gone, and window-less tools have no `CoreManager` at all. Nothing in them is destroyed: a backend that was ever installed stays alive, because a zone ends on the backend it began on.

## Backends of a run

- `GetPrimaryBackend()` is what the application chose; `GetBackend()`, which zones read, is that or, with the ring on, the ring and it together. `ScopedTrace` (the RAII trace of one scope for tools) and `profiler_dump` use the primary.
- Thread ids, names and sort indexes are kept in `Profiler`, so a backend installed later still names the threads.
- `Application::Initialize` resolves `--trace=` / `--profiler=` first (an error stops the start-up). `Application::Cleanup` calls `Profiler::Finish` after `OnApplicationDeinit`, when the worker threads have been joined, so every zone is complete in the file.

## The Chrome trace

`tools/perf/trace_summary.py` reads this format.

- Each thread records into its own buffer, taken with `std::malloc`, never `new`, so recording does not enter the operator new it may count. A buffer is freed only with its recorder, so a thread may end at any time.
- Writing is safe at any moment from the main thread: zones still open are closed at their thread's last event, so the file always nests. `MarkTraceStart` starts a session: what was recorded before is left out and time restarts at 0.
- A buffer has one writer, its thread: `MarkTraceStart` only moves a session number, the owner empties its buffer at its next event, and the writer of the file skips a buffer of an earlier session. Recording stays lock-free this way.
- Events: `B` / `E` per zone (`args`: `file`, `line`; with `ENGINE_PROFILER_ALLOC` the `E` carries `allocs` and `bytes`, inclusive of inner zones), `C` counters, `i` frame marks, `M` thread names. Time in microseconds.
- A full thread buffer or too many threads drop events; a new session gives a full buffer its room back. `otherData.dropped` counts the losses of the recorder's whole life, not of the session. With `ENGINE_PROFILER_ALLOC`, `otherData.allocNames` and `otherData.allocSizes` hold the allocations per zone x name and per zone x size (`Alloc/CLAUDE.md`, "Names" and "Sizes") since the last reset of the zone statistics (`reset` of `zone_allocs` or `memory_stats`), not since the trace start.

## The ring

The frames the views show come from `FrameRingBackend`: `Ring/CLAUDE.md` (epochs, frame boundaries, the lock-free snapshot, `ScopedRingPause`, the export).

## Lock waits

`Mutex` / `SharedMutex` report the blocking lock that follows a failed `try_lock` through `LockHooks`. A wait of at least `Profiler::GetLockWaitThresholdUs()` becomes a zone **after the fact** (`RecordZone` with both ticks), so it needs no token and never leaves a begin open: the pair nests inside what the thread has open.

**Raw on purpose:** the recording path takes no engine `Mutex`, because a wait inside it would record itself without end. The profiler's own locks are `std::mutex` with a `//-NoStd:` marker (the allowed raw uses: `Threading/CLAUDE.md`), and no `Mutex` is taken in `RecordZone`, `SetThreadName`, `GetThreadBuffer` or `ProfilerClock`. Both recorders find a thread's buffer through `ThreadBufferRegistry`, by `std::thread::id`, which the OS may give to a later thread: such a thread writes under the earlier one's id.

## Allocations (`ENGINE_PROFILER_ALLOC`)

`Alloc/CLAUDE.md`: what is counted per source, `BE_PROFILE_NO_ALLOC`, and what stays invisible.

## Frame statistics (always on)

`FrameStatsCollector` (`CoreManager::GetFrameStats()`, a normal main-thread service, unlike the rest of this folder) keeps the last frames: times, stages, render counters, allocations (also per `MemTag`) and named counters. `Application::RunFrame` opens the frame after the clock and closes it after the present.

- `frameMs` is end to end without the loop's waits.
- **Stages nest** (`SceneUpdate` in `Update`, `SceneDraw` in `Render`). `Wait` (the Vulkan fence and swapchain acquire) is a sibling inside `cpuMs`; SDL and web have no such stage, so their vsync wait stays in `Present`. `Submit` (`SubmitBatch()`) is nested in whichever stage flushed, so a sum of stages leaves it out.
- `gpuMs` is the one source of GPU time: the newest frame the GPU finished, so some frames old; 0 means no value. Whether a value can come at all is `IRenderer::MeasuresGpuTime()`: where it is false `frame_stats` answers `gpuMs: null` and says so, since a reader takes 0 for a GPU that costs nothing.
- A held frame of a paused app is marked `paused`: it is not a game frame, so averages leave it out.
- `FrameReport` reduces the frames after a warm-up to one line of percentiles, for a run that no view or control call can ask: a page by `?frame-report=N` (`src/Application/FrameReportPage.h`), any other program by `--frame-report=N`.

**Control methods** (`ProfilerControl.cpp`): `frame_stats`, `profiler_dump`, `zone_allocs`, `memory_stats`, each an MCP tool of the same name. The answers are reflected structs (`ProfilerAnswers.h`) except `frame_stats`, streamed by hand because its frames hold objects keyed by names a module chooses, which a reflected map cannot write.

## The views

- **Ctrl+Shift+P** is read from the raw `SDLEventWrapper` by the panel's model and the overlay themselves, so it works over an ImGui text field. Both ignore it, and the overlay its touch gesture and Ctrl+Shift+T, where `WidgetManager::AllowsDeveloperChords` is false (a package marked `no-editor-switch`). Ctrl+P is the editor's command palette.
- **Play mode:** `ProfilerOverlayWidget` (`src/Widgets/`), listed in `config/PlayWidgetsConfig.xml`; an app with its own file adds the entry itself. It is compiled in every build, so a config that lists it never fails; a plain Release ignores the chord, and a build without `BE_PROFILER` shows frame lines and no zones. It runs the ring only while visible.
- **The overlay keeps its own cost out of its numbers:** its draws are under `ScopedRenderCountersPause`, its allocations under `ScopedAllocCountersPause` (`Alloc/CLAUDE.md`, "Pause"), and its draw is one zone `Profiler overlay` with a `ScopedRingPause` inside, which the top-zones list skips.
- **Export:** Ctrl+Shift+T or a click on `Save trace` saves the last seconds of the ring (a file in the working folder on the desktop, a download in the browser). The click goes through `UIInput`, so the press does not reach the app.
- **Editor:** the Profiler panel (`src/Widgets/Profiler/CLAUDE.md`). While open, its model holds a `ScopedAllocCountersPause` from `Update` to `EndUpdate`, so the panel's allocations are not in the counts it shows.

## Tracy (`ENGINE_PROFILER_TRACY`)

- `Backends/TracyProfilerBackend.cpp` is the only file that sees Tracy's headers; it and `TracyClient.cpp` get the Tracy definitions and no PCH (`BECore/CMakeLists.txt`), so `TRACY_ENABLE` never reaches another file.
- The client is on demand with a manual lifetime: its threads start when the backend is first installed and end in `Profiler::Finish`; it cannot start twice in a process. In a Tracy build Tracy is the default backend; `--trace=` picks the Chrome trace instead. Version and viewer: `src/Modules/tracy/README.md`.
- **Lockables:** only a backend that `WantsLockEvents()` (Tracy) gets every lock operation; with Chrome or the ring a lock pays one relaxed load and no virtual call. The lock's name is its `BE_LOCK_SITE`. Every Tracy call is a no-op once Tracy has shut down, so a lock may outlive it.

## Where the engine's zones are

The frame and its stages (`Application::RunFrame`, `CoreManager::OnGameCycle`), the systems, renderer backends, control calls, saves, the thread pool, the room server and `RoomClient`; `grep BE_PROFILE_SCOPE` finds them.

- **Task system:** a job on a pool thread is a `Task` zone and a waiting worker is in an `Idle` zone, so its row shows busy and idle. `BE_TASK_LABEL` (`TaskSystem/TaskLabel.h`) adds a named zone inside. The busy counters are sent on every change under one lock, so their points keep their order.
- `BE_PROFILE_THREAD_ORDER` sets the row order of the Chrome trace (lower is higher); Tracy has no such field.
- **Trap:** a worker's `Idle` zone began on the backend installed then, so a test backend that a pool thread can still see must never be destroyed.

## Tests

Traps: `AllocTrackerTest` calls `::operator new` explicitly so the optimizer keeps the calls; `EastlAlignedAllocTest` runs under the Debug CRT's heap checks on Windows (a report ends the process) and is skipped under ASan.
