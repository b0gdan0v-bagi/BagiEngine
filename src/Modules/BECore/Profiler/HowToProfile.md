# How to profile

Two kinds of tool answer different questions. **Zones** (this module) say how long the marked stages of a frame or a tool take and, with allocation tracking, how much each of them allocates. **A sampling profiler** needs no marks and sees every function, but not the frame structure. Start with zones to find the stage, then sample inside it.

## Measure a build that is fast

Numbers come from the `macos-profile` preset (RelWithDebInfo, asserts and expects off, no editor, `ENGINE_PROFILER` and `ENGINE_PROFILER_ALLOC` on), never from Debug, whose code is several times slower and differently shaped:

```bash
cmake --preset macos-profile
cmake --build --preset macos-profile --target BagiStress BagiEngineTests
```

`macos-release` keeps the profiler off: the baselines of a performance check are measured without any overhead.

`macos-profile-editor` is the same build with the editor, for the ImGui Profiler panel (Ctrl+Shift+E to the editor, then Ctrl+Shift+P). The editor draws the scene into the viewport's offscreen target under ImGui, so its frame is not the Game frame: measure in `macos-profile` or with Tracy.

## A Chrome trace of an app run

```bash
build/macos-profile/bin/BagiStress --trace=trace.json
```

The file is written when the app ends (relative to the working folder). Open it in https://ui.perfetto.dev (drag the file in) or `chrome://tracing`. Each thread is a track; frame marks are the vertical lines; counters are graphs; a zone's `args` hold its file, line and (with allocation tracking) the allocations it made.

A headless run with the manual clock gives a trace of exactly N frames: `--headless --control --manual-clock --trace=trace.json`, then a `step` of N frames and `quit` through the control API (`tools/control/`). The stepped frames of such a run are not rasterised or presented: add `--draw-steps` when the drawing is measured (`.claude/rules/control-startup.md`, `tools/perf/CLAUDE.md`).

`--profiler=chrome` without `--trace` records without writing at the end. Flags in a build without the profiler stop the start-up with a message.

## In the editor

Ctrl+Shift+E to the editor, then Ctrl+Shift+P opens the Profiler panel. Zones need a build with `ENGINE_PROFILER` (`macos-profile-editor`); without it the panel says so. The panel records into a ring only while it is open, so it shows frames since it was last opened (a reopened panel starts clean; the time it was closed is in no frame).

- **Frame bars:** one bar per recent frame against a budget line (16.6 ms, 33.3 ms or custom); "Bars" switches to the stage split; a click opens that frame. Counters (draw calls, allocations, ...) can be picked as graphs.
- **Timeline:** a lane per thread with nested zone bars of the opened frame; wheel zooms, drag pans, hover shows name, `file:line`, duration and allocations; Pause freezes the view.
- **Zone table:** calls, total, self, mean, max, p95 and allocations over the frame, the last 60 frames or the ring; sortable, filterable, "Timeline" jumps to the slowest call.
- **Spikes:** frames above a threshold (ms or times the median) are frozen with their zones; open one in the timeline. "Write frozen frames" writes them (or, with none, the selected frame) as a Chrome trace that Perfetto and `tools/perf/trace_summary.py` read.

## In the app: the overlay and its trace

In a build with the profiler (or the editor) Ctrl+Shift+P shows the overlay over the app (the zones and the export need the profiler: in an editor-only build the overlay shows the frame lines; an app that the editor's **Export** made answers neither the chord nor the gesture): the last frame, the six zones with the largest self time per frame (over the last 60 frames, refreshed twice a second) and a bar per frame. Ctrl+Shift+T, or a click on the line `Save trace`, saves the last 10 seconds of the ring: a file `profiler-trace.json` in the working folder, in the browser a download. The overlay says `Saved profiler-trace.json (N frames)` under its text. Read the file in Perfetto (ui.perfetto.dev, "Open trace file") or with `python3 tools/perf/trace_summary.py profiler-trace.json`: the file has real `Frame` marks, so the summary gives frame times and the zones by self time. The overlay's own work is one block, `Profiler overlay`, on the timeline.

## The stats build: Release and the browser

`ENGINE_PROFILER_STATS=ON` is the profiler a shipped build can carry: the presets `macos-release-stats`, `windows-clang-release-stats`, `web-release-stats` and `web-release-single-thread-stats` are Release (no editor, no Tracy) with the zones, the frame ring and the overlay; the two desktop presets count allocations, the two web ones do not until `AllocPlatform` is checked under wasm. With the overlay closed a mark runs the allocation snapshot and one atomic load ("What a zone costs"). The page of a stats build prints `Profiler: stats build ...` to the console once.

```bash
cmake --preset macos-release-stats
cmake --build --preset macos-release-stats --target BagiStress
# the browser (an app's page: the engine has no web executable of its own)
python CI/scripts/setup_emsdk.py                       # once per machine
cmake --build --preset macos-release --target <App>Cook     # the page has no shader tools: a desktop build cooks them
cmake --preset web-release-stats -DENGINE_WEB_SHADER_DIR=build/macos-release/cooked/<App>
cmake --build --preset web-release-stats --target <App>
python tools/web/package.py build/web-release-stats/bin dist
python tools/web/serve.py --root dist                  # http://localhost:8080
```

Open the page, press Ctrl+Shift+P for the overlay and Ctrl+Shift+T to save the last 10 seconds as `profiler-trace.json` (a download in the browser). Read it with `python3 tools/perf/trace_summary.py profiler-trace.json` or in Perfetto. `tools/web/tests/web_smoke.py --dist dist --stats` does the same in a headless browser and checks the file (`tools/web/tests/CLAUDE.md`). A phone has no keyboard for the chords: three fingers on the screen show and hide the overlay, and a tap on `Save trace` writes the file into the app's storage (Android: `tools/mobile/CLAUDE.md`).

## A trace of a tool without a window

```cpp
#include <BECore/Profiler/ScopedTrace.h>

{
    BECore::ScopedTrace trace("arena-trace.json");  // records from here
    RunRollouts();                                  // marked with BE_PROFILE_SCOPE inside
}                                                   // written here
```

## Who allocates in a steady frame

In `macos-profile`, with the app running (`--headless --control --manual-clock`), call `zone_allocs` with `reset: true`, `step` some frames, then `zone_allocs` again (add `--draw-steps` when the drawing is measured: without it the stepped frames are not rasterised or presented, `.claude/rules/control-startup.md`, `tools/perf/CLAUDE.md`). `zones` says which zone allocates; `names` says through which container (`zone`, `name`, `allocs`, `bytes`, innermost zone, most bytes first). The default names split by kind (`"EASTL vector"`, `"EASTL basic_string"`); when one zone holds several vectors, name the suspect:

```cpp
_cells.get_allocator().set_name("Board cells");  // a literal: the table keys the name by its address
```

The name has to be a string literal (or live as long as the program). An allocation with an empty `name` came through a plain `operator new`, not an EASTL container; a block of a vendored library that EASTL did not name carries the library's own name (`pugixml`, `ImGui`, `SDL`, `stb`, `dr_libs`). A trace written during the run (`--trace`) carries this table in `otherData.allocNames`; like `allocSizes` it covers the window since the last reset of the zone statistics (`reset` of `zone_allocs` or `memory_stats`), not since the trace start.

`sizes` (`otherData.allocSizes` in a trace) is the histogram of what each zone allocates by size: per zone the non-empty power-of-two buckets, `upTo` the largest size of the bucket in bytes (`0`: the open last bucket, above 16 MiB). Read it when judging a pool: a zone whose allocations all sit in one or two small buckets (many 32-byte nodes) is a candidate for a block pool or an arena of that size; a few large buckets are buffers a pool does not help. Like `names` it counts the innermost zone only.

## The asset load by zone

`build/macos-profile/bin/BagiEngineTests --gtest_also_run_disabled_tests --gtest_filter='AssetLoadAllocBenchTest.DISABLED_*'` (from `build/macos-profile`) prints, after the medians of the benchmark `asset-load`, one report per case (`library-xml`, `library-bin`, `wide-*`, `scene-*`, `particles-*`) of one more load of a file of fresh names, its phases in zones (parse, build; stream open, build cooked; the XML scene splits its build into parse, expand and deserialize, and `scene-xml-off` repeats it with the deserialize in diagnostics `Off`, so the cost of `Warn` is the difference of the two). The pass is a run of its own, so the medians carry no zone cost. The zones are literals in `AssetLoadAllocTest.cpp`; the engine has none in its loaders (the scene load stays free of profile code).

Three line kinds per zone, each with `case=<c> zone="<name>"`: `AssetLoadZone` (`calls`, `allocs`, `bytes` inclusive of the zones inside, `selfAllocs`), `AssetLoadZoneSizes` (`sizes=<upTo>:<n>,...`, `upTo` the largest size of the bucket, `inf` the open one) and `AssetLoadZoneNames` (the first allocation names of the zone: `pugixml` for the parser's blocks, `(unnamed)` for a plain `operator new`). Sizes and names are self, as in `zone_allocs`. The phase zones of a case hold the load's allocations, so their `bytes` come near the `AssetLoad*` totals of the case, not to the byte: the file of the pass has fresh names, but the pool and the allocator are in another state than in the median run. `(no zone)` is what the case allocates outside a zone (the scratch of the report itself included).

The XML cases show what `pugixml` and the global `new` allocate during a load, and in which sizes: what stays is the DOM's own pages and one block per scene node. `AssetLoadParticlesRun` is the particle scene (looping and burst emitters) after its warm-up frames: per frame the allocations and bytes of the update and of the draw, each in a zone, and the report `case=particles-run`; the draw figure includes the test double `RecordingRenderer` when it shows any.

## The room server and its probe

`BagiRoomServer` and `BagiRoomClientProbe` take `--trace=FILE` (profile build only; the file is written at SIGTERM, after the threads are joined). `python3 tools/rooms/load.py --preset macos-profile --clients 16 --messages 200` runs both with traces, one probe process of N clients against a server without the per-address limits, and prints `trace_summary.py` of each: the zones `Room *`, `WS *` and `Client *` by time and, with `ENGINE_PROFILER_ALLOC`, their allocation names and sizes. Those numbers rank `websocket-frame-buffers`.

## Tracy

For a live view (zones, frames, plots, allocations with call stacks, while the app runs):

```bash
cmake --preset macos-profile-tracy
cmake --build --preset macos-profile-tracy --target BagiStress
build/macos-profile-tracy/bin/BagiStress        # Tracy is the default backend of this build
```

Then open the Tracy viewer of the **same version** as the vendored client (v0.15.0; `src/Modules/tracy/README.md` says where to get it) and connect to `127.0.0.1`. Nothing is sent until a viewer connects. Blocks allocated before Tracy started show as frees of unknown memory. `--trace=<file>` in this build records the Chrome trace instead.

In Tracy every `Mutex` and `SharedMutex` is a lockable named after its `BE_LOCK_SITE` (`Task queue`, `Pool busy report`, ...): open the viewer's **Locks** window (or the lock rows of a thread's timeline) to see who held it, who waited and for how long. A lock shows once it has been used while the viewer is connected; Tracy's `lock wait` zones of the Chrome trace are not duplicated there.

## GPU time

`gpuMs` of `frame_stats` (and the trace counter `GPU ms`) is the span the GPU spent on one frame: a timestamp at the start of the frame's command buffer, after the wait for the swapchain image, to one after its last render pass (offscreen passes included, texture uploads not). No zone inside a frame is timed.

- **Backends:** Vulkan; WebGPU in a browser, from the timestamps of the frame's render passes (`timestamp-query`; `src/Modules/WebGpu/CLAUDE.md`, "GPU time"), which Chrome quantizes to 100 µs, so a light frame reads coarse or 0; and WebGL 2 in a browser, where the value is instead the elapsed time of one query around the frame's GL calls (`EXT_disjoint_timer_query_webgl2`; `src/Modules/WebGl/CLAUDE.md`). SDL (`SDL_Renderer`, SDL GPU) has no timestamp query and Android's GL is not asked, so they report 0, as does a Vulkan device without timestamps and a browser without the extension or the feature (one info line at start-up). A page has no control API in a release build: `?frame-report=N` makes it print its percentiles (`tools/web/web_frames.py`, `tools/web/CLAUDE.md`).
- **Lag:** Vulkan reads the value when the frame slot comes round again, so it belongs to the frame two before the one that carries it; a browser answers a query in a later frame of its own choice. Skip the first frames after a change of the load.
- **0 means no value, not no work.** Average over the frames that have one. KosmicKrisp (Mesa on Metal) often answers with an earlier frame's timestamps when frames follow each other closely; the backend drops those, so on a light load most frames have no value.
- **Which driver on macOS:** the instance asks for no portability drivers, so the loader hides MoltenVK and the app runs the other driver the SDK installs, KosmicKrisp; `VK_LOADER_DEBUG=driver` prints which.

### CPU-bound or GPU-bound

Settle this before optimising either side. The numbers are those of `frame_stats` and of the `BagiStress` line, in ms: `cpuMs` is the frame on the main thread, `Wait` and `Present` are stages inside it, `workMs` is `cpuMs` without both (in the line of `headless_frames.py` too), `gpuMs` is the GPU's span above. `frameMs` also holds the time between frames (on the manual clock the idle between `step`s), so it decides nothing.

Measure uncapped, so that no display paces the frame: `--hidden-window` turns vsync off (`tools/perf/stress_frames.py --backend` runs this way). Vulkan, which has both the stage and the GPU time:

| Reading | The frame is |
|---------|--------------|
| `workMs` is most of `cpuMs`, `waitMs` near 0, `gpuMs` below `cpuMs` | CPU-bound: the CPU waits for nobody; the zones say where (`perf-investigate`) |
| `waitMs` is most of `cpuMs`, `workMs` small, `gpuMs` close to `cpuMs` | GPU-bound: the CPU waits for the GPU |
| `workMs` and `gpuMs` both close to `cpuMs` | both: gaining on one side alone moves the frame little |
| `waitMs` large, `gpuMs` far below it | neither, as far as these tell: the swapchain or the driver holds the frame (a present mode that waits: the log line `Vulkan: swapchain ..., present mode ...`), or the GPU time misses work (texture uploads) |

- **With vsync** (a window on the screen) a frame lasts a display period whatever the load, and the waiting sits in `Wait` (Vulkan) or `Present` (SDL, the browser): a large one says nothing about the GPU. Hold `workMs` and `gpuMs` against the frame budget, or measure uncapped.
- **`gpuMs` of the newest frames:** it is two frames old and a 0 is no value (above). The line's `gpuMs` and `gpuMsP50` take the frames that have one, which on KosmicKrisp may be few of them, the fewer the lighter the load; with none they read 0.
- **SDL** (`sdl-gpu`) has neither `gpuMs` nor `Wait`. `presentMs` holds the wait for the GPU and the drawable **and** CPU work (the queued geometry is uploaded and submitted there), so a large one does not by itself mean GPU-bound. Move the pixels and not the calls (`--stress-sprite-size`; an app: its large layers smaller, or a smaller window in its config) and see whether `presentMs` follows; or run the same scene on Vulkan; or record the Metal trace below. The headless software renderer rasterizes on the CPU inside `Present`: it has no GPU side at all.
- **The check of a verdict** is to move one side: a GPU-bound frame gets shorter with fewer or smaller pixels, a CPU-bound one with fewer objects at the same pixels.

### Tools outside the engine

The engine has no per-pass GPU zones; what happens inside the GPU's frame is read with the platform's tool.

- **macOS:** Metal System Trace (below).
- **Windows and Linux, Vulkan:** RenderDoc (frame capture: every call, its state and overdraw views). Not tried on the engine's macOS machine, so no commands here.
- **Browser:** a WebGL inspector extension of the browser. Not tried here.
- **A frame for the eye:** `screenshot` of the control API (`tools/control/CLAUDE.md`, "Comparing backends": `bagi_backends.py` keeps the pictures of a scenario). On Vulkan also `tools/stress/qa/vulkan_look.py`, with the SDK's layers (it opens a window; `src/Modules/Vulkan/CLAUDE.md`, "Looking at the pixels").

### Metal System Trace (macOS)

Comes with Xcode and records both GPU backends: `--backend=vulkan` (KosmicKrisp runs on Metal) and `--backend=sdl-gpu`, for which it is the only GPU time. The run has to end by itself (`--stress-frames`; an app: a `quit` over the control API), and `--time-limit` stops one that does not.

```bash
cd build/macos-release/bin
xcrun xctrace record --template 'Metal System Trace' --output /tmp/gpu.trace --time-limit 60s --target-stdout - \
    --launch -- "$PWD/BagiStress" --control --control-port=0 --hidden-window --backend=vulkan \
    --stress-scene=sprites --stress-count=5000 --stress-frames=300 --stress-warmup=30
xcrun xctrace export --input /tmp/gpu.trace --toc
xcrun xctrace export --input /tmp/gpu.trace --output /tmp/gpu.xml \
    --xpath '/trace-toc/run[@number="1"]/data/table[@schema="metal-gpu-intervals"]'
```

`--target-stdout -` shows the app's own line beside the recording; `--toc` lists the tables of the trace. `metal-gpu-intervals` is XML with one row per interval the GPU worked, of **every process** on the machine: keep those whose `process` is the app. A row has `start`, `duration` (ns), `channel-name` (`Vertex`, `Fragment`, `Compute`), `frame-number` and `event-label`. The rows with a frame number are the encoders of that frame, labelled with their names (Vulkan: `MTL4 Render Command` and `MTL4 Compute Command`; SDL: `SDL metal renderer backbuffer`); rows labelled `GPU Execution` carry none. A value that repeats is written once with an `id` and then as `ref="<id>"`, so resolve the references before adding durations up. The `.trace` opens in Instruments for the timeline.

## Marking code

```cpp
void SearchPlayer::Decide() {
    BE_PROFILE_FUNCTION();
    for (...) {
        BE_PROFILE_SCOPE("Rollout");
        ...
    }
    BE_PROFILE_COUNTER("Rollouts", count);
}
```

Mark coarse work: a stage, a system, one rollout. A zone that runs millions of times a second distorts what it measures; leave such functions to the sampling profiler.

## A thread that waits for a lock

A `Mutex` or `SharedMutex` of `BECore/Threading/` (every engine lock) that makes a thread wait at least 50 microseconds shows as a zone `lock wait: <the lock's name>` on that thread, inside the zones the thread has open, in the Chrome trace and in the editor's ring. So a stage that is long because it waits shows the lock and for how long; a lock nobody waits for shows nothing. The wait is timed only after a failed `try_lock`, so an uncontended lock reads no clock. `Profiler::SetLockWaitThresholdUs(n)` changes the threshold (a test or an investigation: 0 records every contended wait); with no backend installed nothing is read or recorded.

## What a zone costs

Measured on an Apple M-series machine (`BagiEngineTests --gtest_also_run_disabled_tests --gtest_filter='ProfilerCost*'`; ns, the lowest of three runs, the machine loaded by other builds; the `macos-profile` column is an older measurement). `ProfileZone` is compiled in every build, so the test measures the same code in `macos-release` and `macos-release-stats`; what differs is whether the marks (`BE_PROFILE_SCOPE`) exist and whether allocations are counted.

| What | `macos-release` | `macos-release-stats` | `macos-profile` |
|------|-----------------|-----------------------|-----------------|
| `steady_clock::now()` | 13.3 | 13.1 | 13 |
| `ProfilerClock::Now()` (`mach_absolute_time`) | 4.3 | 3.8 | 4 |
| a zone, no backend, ring off | 1.7 (the mark itself is compiled out) | 6.3 (the allocation snapshot) | 4.5 |
| a zone into the frame ring | 19.4 | 22.2 | |
| a zone recorded into the Chrome trace | 24.4 | 27.0 | 26 |
| `new` + `delete` of 64 bytes, one thread | 33 (the C++ runtime's) | not measured (counted, as in `macos-profile`) | 28 (counted) |

**The stats build with the panel closed** (the ring off, no backend) pays about 4.6 ns more per zone that runs than `macos-release` (the allocation snapshot of the zone) and about 2.8 ns more per zone into the ring. `BagiStress` entities (`stress_frames.py --scene entities --count 30000 --frames 1000 --warmup 120`, three runs of each build one after the other, load average 6 to 10): `workMsP50` 1.99, 1.77, 1.72 ms in `macos-release-stats` against 1.91, 1.88, 1.81 ms in `macos-release`: no gap beyond the noise (the spread inside one build is larger), because that scene has few marks per frame. A scene with thousands of zones per frame would show the 4.6 ns. The ring costs a zone about 22 ns while the overlay is open, and a frame has some tens of zones.

Counting allocations costs nothing measurable on one thread (the replacement calls `malloc` directly, the runtime's `operator new` adds its own layer); many threads allocating at once share the atomic totals and pay more. The libraries that allocate with their own malloc (pugixml, ImGui, SDL, stb, dr_flac) are routed through the same counters in the `macos-profile` build and keep malloc in a shipped one (`Alloc/CLAUDE.md`).

## Sampling profilers

Use them on a `macos-profile` or Release build when the zones show a slow stage but not why, or for code without zones.

- **macOS, Instruments Time Profiler:** `xcrun xctrace record --template 'Time Profiler' --launch -- build/macos-profile/bin/BagiStress`, then open the `.trace` in Instruments. Allocations: the `Allocations` template. An `os_signpost` backend that would show the zones inside Instruments is not built (a later entry may add it).
- **macOS, `sample`** (nothing to install; a Release build keeps the function names, an inlined function counts in its caller). An app without a window, uncapped:

  ```bash
  cd build/macos-release/bin
  ./BagiStress --control --control-port=0 --hidden-window --backend=vulkan --stress-scene=sprites --stress-count=500000 > /tmp/app.log 2>&1 &
  sleep 8   # the scene is built and the frames are steady
  sample $! 10 -mayDie -file /tmp/sample.txt
  kill $!
  ```

  The end of the file ("Sort by top of stack") is the self time per function, the call tree above it gives a subtree's total: the draw pass is `SceneDrawSystem::Run` less the `IRenderer::Flush` calls under it (the submissions). A leaf's samples can include its wait for values the caller loaded, so read neighbouring functions as one step.
- **Windows, Visual Studio:** Debug > Performance Profiler > CPU Usage on a Release build (or ETW with Windows Performance Recorder / WPA for whole-system views).
