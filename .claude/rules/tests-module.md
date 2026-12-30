---
paths:
  - "tests/**/*"
  - "src/Modules/BECore/Assert/**/*"
  - "config/AssertHandlersConfig.xml"
---

# Test System & Assertions

One kind of unit test, GoogleTest:

| Kind | Where | Runs | Use for |
|------|-------|------|---------|
| GoogleTest (unit / module) | `tests/` (target `BagiEngineTests`), `tests/Vulkan/` (`BagiVulkanTests`) and `tests/SdlGpu/` (`BagiSdlGpuTests`, both "GPU tests"), `tools/stress/tests/` (`StressTests`), `tools/demo/tests/` (`DemoTests`) and `tools/player/tests/` (`PlayerTests`); an app's tests live in its repository | `ctest --preset <preset>`, or the binary directly | Everything that can run without the app loop: containers, reflection, serialization, events, tasks, file system layering, app rules |

A check that needs the running program is a control smoke test or a scenario. The shipped configs are held by `EngineConfigFilesTest`.

## GoogleTest (`tests/`)

```
tests/
├── CMakeLists.txt      # target BagiEngineTests via be_add_app_tests
├── Common/             # BagiEngineTestSupport (static lib): TestMain.cpp, EngineEnvironment, AssertBridge, Printers.h, RecordingRenderer.h
└── BECore/             # engine tests of every module (+ ReflectionTest.h / ReflectionEventTest.h / SceneEventsTest.h / TimeTest.h: reflected test data)
    └── Rooms/          # the Rooms module and Apps' ISeatedGame: FakeSeatedGame, HubHarness (TestClient.h), RoomsScenarioTest.cpp, and the socket tests over `RoomServer`: RoomSocketClient.h, WireJudge.h, ManualClock.h, RoomServerScenarioTest.cpp, RoomHostileTest.cpp, RoomServerHostileTest.cpp, RoomTableDriver.h (src/Modules/Rooms/CLAUDE.md and src/Modules/RoomServer/CLAUDE.md, "Tests"), and the client: FakeRoomTransport.h, HubTransport.h, JudgedTransport.h, RoomClientPlayer.h, RoomClientTest.cpp, RoomClientHubTest.cpp, RoomClientSocketTest.cpp (src/Modules/RoomClient/CLAUDE.md)
tests/Vulkan/           # BagiVulkanTests ("GPU tests")
tests/SdlGpu/           # BagiSdlGpuTests (the same section)
tools/stress/tests/     # StressTests (be_add_app_tests in tools/stress/CMakeLists.txt); an app's tests are in its repository: tests/, built as <Name>Tests
tools/demo/tests/       # DemoTests, the same way (tools/demo/CMakeLists.txt)
tools/player/tests/     # PlayerTests, the same way (tools/player/CMakeLists.txt)
```

```bash
cmake --build --preset macos-debug --target BagiEngineTests StressTests DemoTests PlayerTests
ctest --preset macos-debug                                       # each gtest executable in shards, 8 entries at a time, without label extended
ctest --preset macos-debug-all                                   # every test, the hygiene checks and fuzz mutations included
ctest --preset macos-debug -j1                                   # one at a time
(cd build/macos-debug && bin/BagiEngineTests --gtest_filter='Reflection*')    # cwd = the build folder: __FILE__ is relative to it with a ccache base_dir; config/ is found by walking up
```

### Adding a test

1. Add `tests/BECore/<Name>Test.cpp` for an engine test of any module (TaskSystem, RemoteControl and the Widgets included: one executable; a subfolder such as `BECore/Rooms/` keeps one module's helpers together), or `tests/<Name>Test.cpp` of an app's repository (the CMake globs pick it up, so re-run `cmake --preset ...`).
2. Write `TEST(<Name>Test, <Case>)` inside `namespace BECore::Tests`. One case per behavior, not one big `Run()`.
3. Compile-time checks are `static_assert` at file scope, plus an empty `TEST(<Name>Test, CompileTimeChecks)` so they show up in the report.
4. Include `<Common/Printers.h>` when comparing EASTL strings or `PoolString` with `EXPECT_EQ`; it makes failures readable.
5. Test data with `BE_CLASS` / `BE_EVENT` goes into a header next to the test (see `tests/BECore/ReflectionTest.h`). A helper header next to a test is included as `<Folder/Helper.h>` from the test root (`tests/BECore/Rooms/TestClient.h` is `<BECore/Rooms/TestClient.h>`), never by a quoted or `../` path, and its path under the root must not repeat a path of an engine header (the roots are searched in order). For engine tests its directory must be in `source_dirs` and `scan_dirs` of `CI/meta_generator/reflection_targets.json`; include the `.gen.hpp` from the `.cpp` only. Reflected test data in an app's tests would need `SOURCE_DIRS` on that app's `be_add_app_reflection` call.
6. A test that needs a running program starts one of the system (`/bin/sleep`), never a binary it copied or signed into a temp folder: macOS checks each new executable at its start, and one removed during that check can hang `syspolicyd`, after which no new program or script starts on the machine.

### Rules

- **A test pins a contract or reproduces a bug.** It does not retell the implementation (the same steps in the same order, so it breaks on every refactor and on no bug), repeat a neighbouring case with other numbers, or check the value of a constant. A new test that does is a review finding.
- **A failing case fails, it never crashes.** A lookup the case reads through goes through `Require(pointer | IntrusivePtr | Optional | expected)`, `At(container, i)` or `Back(container)` (`tests/Common/Require.h`), or is `ASSERT_NE`d first; a helper that `EXPECT_NE`s and then dereferences is the bug. No `ASSERT_*` returns while a thread or a queued task still uses the case's locals: stop and join first, then assert.
- A check inside a loop over a result asserts first that the result is not empty (or its size): an error reply or a renamed member gives no iteration and a pass. An allocation check in a case skips with `kNoAllocTracker` (`tests/Common/AllocCheck.h`) where nothing is counted.
- A test finds an ImGui control on the screen with `LocateImGuiItem` (`tests/Common/ImGuiLocate.h`), not with a mouse sweep of its own.
- An ImGui test builds on `ImGuiHarness` (`tests/Common/ImGuiHarness.h`), not on frame, settle, find or click helpers of its own. `Click` needs a label that names one item: name it more precisely (a longer label, `##id`, the window through `Only`), and use `FindNth` only for items nothing tells apart.
- A test records toasts with `ToastRecorder` (`tests/Common/ToastRecorder.h`) and states the level: it keeps every level, so a check asks for the one it means.
- A test records editor commands with `EditorCommandRecorder` (`tests/Common/EditorCommandRecorder.h`); one that acts on a command keeps its own listener.
- A loopback HTTP server is `LoopbackHttpServer` (`tests/Common/LoopbackHttpServer.h`); a server that does more keeps its class and reads a request with its `ReadHttpRequest`.
- A document test stands on `Common/ContentDocumentFixture.h`, a `doc_*` control test on `BECore/DocumentControlFixture.h`.
- Saving, loading and reading the reports of a reflected value go through `tests/Common/ReflectedRoundTrip.h`.
- A math case that holds for float and double is a typed case over `tests/Common/MathScalarTypes.h`; near compares come from `tests/Common/MathTestSupport.h`.
- Replace, repeat, count and contains over a test's text come from `tests/Common/TestText.h` (a fuzz target: `TextEdit.h`, no gtest).
- The layout context of an output size is `Output()` (`tests/Common/UITestSupport.h`), a sprite entry of a library `LibraryEntry()` (`tests/Common/ArtGenTestSupport.h`).
- Suites over particle effects, replays, animation players, telemetry screens or a manual clock build on `tests/BECore/ParticleEffectTestSupport.h`, `ReplayFixture.h`, `AnimationPlayerFixture.h`, `TelemetryScreenFixture.h` or `tests/Common/ControlFrames.h`.
- The engine's `Run<T>(program, context)` is written `BECore::Run<T>` in a `TEST`: `testing::Test` has a private `Run()` of its own, and `cl` finds that one first.
- Use gtest macros (`EXPECT_*`, `ASSERT_*`), **not** the engine `ASSERT` / `EXPECT`: the engine ones are compiled out in Release presets, which would make a test pass without checking anything. `ASSERT_*` where the next line depends on the check, `EXPECT_*` otherwise. In a helper that must stop the test, use `ASSERT_*` and call it through `ASSERT_NO_FATAL_FAILURE(...)`.
- A failed engine `ASSERT` / `EXPECT` / `FATALERROR` inside the tested code is reported as a gtest failure by `AssertBridge` (Debug presets only, because the engine macros are off in Release).
- Tests that need the engine services (FileSystem, ConfigManager, ResourceManager, TaskManager) call `EngineEnvironment::EnsureCoreServices()` from `SetUpTestSuite()`. Pure-logic tests must not, so they do not read `config/` or write `engine.log`. The environment pins the engine's `config/` and `assets/` (`BagiContentRoots::kEngine`, generated per target); an app's own content is not mounted.
- A test that needs an `IRenderer` and no window or GPU uses `RecordingRenderer` (`tests/Common/RecordingRenderer.h`, header only): it records every `DrawFilledRect` / `DrawTexture` / `DrawGeometry` (`DrawKind::Geometry`, the vertices in output pixels) in output pixels with the tint and the clip in effect, reports a settable `width` x `height`, and `CreateTexture()` returns a `RecordedTexture` that keeps its pixels. Render targets are opt-in (`makesRenderTargets`, else `CreateRenderTarget()` refuses): while one is bound the output size is the target's, as with a backend, and `DrawCall::target` names it, so a viewport test needs no target class of its own. Set it with `CoreManager::GetRendererManager().SetRenderer(...)` and reset it in `TearDown` (`tests/BECore/RendererPrimitivesTest.cpp`, `SceneViewTest.cpp`). The renderer loads no texture from a path, so a test that needs a `SpriteRendererComponent` to draw gives it one: `sprite->SetTexture(renderer->CreateTexture(...))` (`SpriteRendererComponentTest.cpp`). A check of the real SDL pixels uses the headless pair of `SDLCaptureTest.cpp`.
- **What is turned off gives back what it made.** `RecordingRenderer::GetLive()` and `RecordingGpuDevice::GetLive()` count and size what they made and still exists (`tests/Common/LiveCounts.h`). `ReturnsToBaseline()` (`tests/Common/ReturnsToBaseline.h`) turns a feature on and off over and over and compares those counts, the resource cache, the font atlases and the frame demand with what they were before the first turn on. Its `setUp` makes only what the product keeps for good: a longer warm-up would hide a leak in the baseline.
- A test of a UI screen runs its canvas over the size matrix: `ValidateOnMatrix(canvas)` (`tests/Common/UILayoutMatrix.h`, header only) lays a `UICanvasLayout` out for ten aspect ratios at 480 to 2160 px short sides with no insets, a notch and side insets, each scale mode and user scales 1.0 and 1.5, and returns the cases the validator found issues in. `EXPECT_TRUE(failures.empty()) << DescribeMatrixFailures(failures).c_str()`. It needs no scene, window or renderer (`src/Modules/BECore/UI/CLAUDE.md`). A test of `UICanvasComponent` itself loads scenes from XML into a `RecordingRenderer` (`tests/BECore/UICanvasComponentTest.cpp`); input goes through `CoreManager::GetUIInput().Dispatch*()`, and `TearDown` resets the scene manager so the canvases unregister.
- A test of a component that switches scenes (`SceneManager::SetActiveScene` through `CoreManager::GetSceneManager()`, which is empty in the gtest executable) hands the manager it built to `EngineEnvironment::UseSceneManager(manager)` after `Initialize()` and takes it back with `UseSceneManager({})` in `TearDown`, before releasing it. A test that loads the **app's own** scene file reads it from the source tree (`Path(__FILE__).Parent()`), since an app's content is not mounted, and its `be_add_app_tests` call links the app module with `WHOLE_ARCHIVE` so that the components named in the file are registered.
- A path built from `__FILE__` may be relative (a ccache `base_dir`, as in the worker folders). The file helpers read it from the build folder, but the engine's `FileSystem` and the loaders over it refuse its `..`, so a test that hands such a path to the engine makes it absolute with `AbsoluteNormalPath`.
- **A test runs beside others.** This rule and the next cover gtest, the pytest and unittest suites (in `ctest` or not) and the smokes over real programs. `ctest --preset <p>` runs 8 entries at once (`execution.jobs` of `test-base`), each a shard of cases in one process, and the parallel todo-loop workers run whole `ctest`s at the same moment. A test may share read-only inputs (`config/`, `assets/`, the source tree) and nothing it writes or binds. A test that writes files gets the folder or file name from `tests/Common/TempPath.h`: `TestTempDirectory(prefix)` (`<prefix>_<test name>_<8 hex digits drawn once per process>`, for the folder the constructor clears; `FileSystemTest`), `TestTempFolder(prefix)` (that folder, cleared, created and removed with the object; `UIDocumentTest`, `UIWebTest`) or `TestTempPath(stem)` (a file in the system temp folder; `ReflectionTest`); `TestTempDirectory` and `TestTempPath` return a `Path` (`TestTempFolder`'s `Root()` is that `Path`, its `PathOf` and `Write` give a `String`). A root handed to code that may write under it comes from `TempPath.h` too, never a literal: `D:/...` is on macOS and Linux a folder under the working one, shared by every shard. Files are written and read with `WriteFile` / `ReadFile` / `ReadFileBytes` of `tests/Common/TestFiles.h` (a failure fails the test), not with a local stream or `fopen` copy; the same header holds `MakeDirectory`, `MakeEmptyDirectory`, `RemoveDirectory`, `RemoveFileIfPresent`, `PathExists`, `IsFile` and `IsFolder` over the file layer. A test spells no `std::filesystem` (ctest `BagiTypesCheck`): what the layer has no call for (the system temp folder, `SetWriteTime`, `CreateSymlink`, `ResizeFile`) and `ScopedCurrentDirectory` are `std::filesystem` in the marked sections of `TestFiles.h` and of `tests/Common/NativePath.h` (gtest-free, shared with the fuzz targets); add a function there, never a `<filesystem>` include in a test. A name made of the test name alone is safe inside one `ctest` run but not between two. A test does not read the `engine.log` of the working directory: every process that calls `EnsureCoreServices()` truncates it (a test that checks a log points its sinks at a folder of its own, `ConfigEditorSaveTest`). A wait ends on an event or a condition (gtest: `WaitUntil` of `tests/Common/Wait.h`), never a fixed sleep followed by a check; its limit only ends a hung test (a minute is right; `kWaitLimit`) and a passing test never waits it out. No sleep stands before a "nothing happened" check: it needs an event that shows the chance has passed, else the check is dropped.
- **Nothing in `ctest` depends on the time or the load of the machine.** A test asserts the outcome. A time rule of the code is checked on a clock the test sets; a smoke over the real program keeps only that the flag reaches it. A "faster than" limit, a measured duration and a benchmark are a `DISABLED_` case that prints its number, listed in `.claude/rules/perf-project.md`; a check that only means something on an idle machine is a `DISABLED_` case run by hand. A bound that stays is a lower one (load only makes a wait longer), or a limit of minutes that tells a wait that was skipped from one that was sat out.
- **Seeded sequence tests** hold a state machine to its invariants over random operations on the real object. The operations are drawn from `SeededSequence` (`tests/Common/SeededSequence.h`, the same stream on every platform) with fixed seeds written in the test, every invariant is checked after every step under a `SCOPED_TRACE` of the seed and the steps so far, so a failure replays, and the test tallies the states it is there to reach and asserts each was reached, so a change of the generator cannot silently stop reaching them.
- **A new document kind or a new file the editor saves** gets an adapter of the outside-write suite (`tests/BECore/OutsideWriteCases.h`, its rows in `OutsideWriteTest.cpp` and `FailedSaveSequenceTest.cpp`): they hold every one to the same rules when somebody else writes the file, and after a save that could not.
- **A new editor gesture** (a drag, a typed value) gets its cells in the interruption tables (`tests/BECore/GestureInterruptionTest.cpp`, `DocumentGestureInterruptionTest.cpp` over a document): whatever interrupts it, the scene or document keeps either nothing of it or one finite step.
- **A new way out of the editor** (a command, a signal, a restart) gets its cells in the table of `tests/BECore/EditorLeaveTest.cpp`: while something is not on disk the program stays and the person is told.
- **A new operation of the hierarchy or of the inspector** gets its row in the table of `tests/BECore/SceneEditorSavedEditsTest.cpp`: on every kind of node it is either refused with nothing changed or loaded from the saved file as it stands.
- **A new operation of the scene history or of a node file** is added to the operations of `tests/BECore/SceneEditSequenceTest.cpp`, which holds any order of them to the same rules. The ctest entry `BagiEditSequences` (label `extended`) walks many more seeds than the shards.
- **A failed write** is tested with `tests/Common/DiskFull.h` (macOS and Linux).
- **A number test** (a time, a length, a rate) runs `HostileFloats()` (`tests/Common/HostileFloats.h`).
- **The real OS file watch is opt-in.** A case over the native watch backend (FSEvents, inotify, ReadDirectoryChangesW) waits for the platform, and a busy fseventsd drops events and makes it sit out its wait, so it skips itself unless `NativeFileWatchRequested()` (`tests/Common/NativeFileWatch.h`). The ctest entry `BagiNativeFileWatch` (label `native-watch`, in no test preset, not even `<p>-all`) runs them: `ctest --test-dir build/<p> -L native-watch`, after a change of a backend or of those tests, and on request. A new native case starts with the same check.
- **A case of editor-only behaviour** that also compiles without the editor skips under `!kEditorBuilt` (`BECore/Application/RunMode.h`), at the end of `SetUp` at the earliest: `TearDown` runs for a skipped case too, so `SetUp` must first have built what it restores.
- `RUN_SERIAL` and `RESOURCE_LOCK` are for what cannot be made safe by a name or a port. `RESOURCE_LOCK <name>` keeps the tests with the same lock apart and lets everything else run (`BagiStressControlSmoke`: `bagi_control_smoke`); `RUN_SERIAL TRUE` stops the whole run while the test runs, so it is the last resort (a test that needs all the cores, or a machine-wide resource like a fixed port). Both act only inside one ctest run: two checkouts running ctest at once can still clash on a machine-wide resource such as a fixed port. Set them in `set_tests_properties` in the CMakeLists that registers the test. None of the engine's gtest cases needs either; a new one that does gets a line with the reason.
- **A crash on Windows** prints its address, module and stack (`tests/Common/CrashReport.h`). gtest catches one in the body of a case itself and prints no stack: rerun that case with `--gtest_catch_exceptions=0`.
- **Shards.** `be_add_app_tests` registers a gtest executable as `ENGINE_TEST_SHARDS` entries `<Exe>.Shard<k>` (label `unit`); gtest deals the cases out by index (`GTEST_TOTAL_SHARDS` / `GTEST_SHARD_INDEX`), so every shard runs a share of every suite. A failing shard prints its gtest output: the end lists `[  FAILED  ] Suite.Case`; a crash or the shard's timeout ends on the `[ RUN      ]` line of the case that was running. Re-run the case alone from `build/<p>`: `bin/<Exe> --gtest_filter=Suite.Case` (a one-process run starts from `build/<p>` because the data paths of the tests are relative to it; from the repository root about 80 cases fail); the whole shard in its order: `GTEST_TOTAL_SHARDS=<ENGINE_TEST_SHARDS> GTEST_SHARD_INDEX=<k> bin/<Exe>`. A skipped or disabled case does not show in ctest's summary: the full run of `alltests` and `check_test_count.py --junit` count the skips by reason from the output and name what is over `CI/expected_skips.json`, so a skip states its reason (`GTEST_SKIP() << "..."`, one that stays the same between machines up to its end). `-DENGINE_TESTS_PER_CASE=ON` gives back one entry and process per case (`ctest -R Suite.Case` works then), for a case to be run alone under ctest or a suspected leak between cases.
- With `ENGINE_TESTS_PER_CASE=ON` only, do not start several `ctest`s in one build folder at the same moment right after a build: `gtest_discover_tests(... PRE_TEST)` rewrites `<Exe>[1]_tests.cmake` when the executable is newer, and two ctests that start together write it at once and leave it corrupt (`Parse error ... StressTests`). The repair: delete `build/<p>/**/<Exe>*_tests.cmake` and run `ctest -N` once. One `ctest -j8` is not affected; after the first `ctest` (or `ctest -N`) on the new build several can run.
- The tests of the RmlUi host (`tests/RmlUiHost/`) exist only in a build with `-DENGINE_UI_RMLUI=ON`; `src/Modules/RmlUiHost/CLAUDE.md` says how to build and run them without disturbing the default build directory.
- A test loads scene XML through `LoadTestScenes` (`tests/Common/SceneTestSupport.h`): it reads under the diagnostics mode `Error`, so a misspelt or dead attribute fails the case instead of leaving the default. Only a case about bad input, or one that reads the findings or the reader afterwards, makes its own reader and `SceneManager`.
- A test of the keys of the config files of a folder (an app's `config/` too) calls `ExpectConfigFilesClean(folder, readers, byHand)` (`tests/Common/ConfigFilesCheck.h`, header only; a log test uses `tests/Common/LogRecorder.h`): each `<stem>.xml` is read through the reflected type of its `ConfigReader` under the mode `Error`, so an unknown key, a missing `required` field or a value outside `range` fails with `<file>: <path>: <message>`; a file with no reader is listed in `byHand` with the reason (`Config/CLAUDE.md`, "Findings of a config load").
- A test of the content files of a folder (`config/`, an app's too) calls `ExpectContentFilesAtCurrentVersion(folder)` (`tests/Common/ContentFilesCheck.h`, header only): one failure per file whose `contentVersion` is not the engine's (`Config/CLAUDE.md`, "Content version"); the folder is read from the source tree through `__FILE__`.
- A test of `FileSystem` itself builds its own instance on temporary directories (see `tests/BECore/FileSystemTest.cpp`) instead of using the global services.
- A test of the control API makes a `ControlService` of its own and passes a lambda as the reply function, so it needs no transport and no engine services (see `tests/BECore/ControlServiceTest.cpp`). A request is text (a literal or a `JsonWriter`), an answer is read through a tape (`ControlReply` of `Common/ControlTestSupport.h`, `JsonDoc`) and a `JsonView`, or compared as exact text; there is no DOM to build or parse (`BECore/Control/CLAUDE.md`, "JSON rules").
- A control call in a test is `CallControlText` (`Common/ControlTestSupport.h`); a suite of the scene control methods stands on `SceneControlFixture` (`BECore/SceneControlFixture.h`).
- A test of a transport (`tests/BECore/WebSocketServerTest.cpp`, `WebSocketListenerTest.cpp`) starts the server on port 0, talks to it through the raw client of `tests/BECore/WebSocketTestClient.h` (a `Socket` plus hand-written frames; its `WaitPump` is what the waiting test thread does) and plays the main thread itself: it calls `ControlService::Drain()` in the loop that waits for an answer, with a time limit and no fixed `sleep`. The parallel run is safe because every test takes a free port. A test that needs the whole app goes through `be_add_app_control_tests` (`BagiStressControlSmoke`), not into a gtest executable. One that needs only an SDL window and renderer makes a headless pair (`tests/BECore/SDLCaptureTest.cpp`: `SDLMainWindow::SetHeadless(true)`, then `SDLRendererBackend`; it skips itself where SDL has no dummy video driver).
- A test of a Python control tool (`tools/control/tests`) runs against a fake control server and a fake app executable (`fake_control_server.py`, `fake_game.py`), so it needs no built app; a test that does need one skips itself. See `tools/control/CLAUDE.md`.
- A test of the reflection generator (`CI/meta_generator/tests`, pytest, run by hand like the control tools') writes a header into `tmp_path` and parses it with the `parse` fixture of `conftest.py`, or runs `meta_generator.main()` through the `run_cli` fixture (skipped without `jinja2`). A construct the parser cannot handle gets a test that asserts its warning; see `.claude/rules/reflection-module.md`, "Codegen".
- A coroutine that suspends on the thread pool (for example `ResourceManager::LoadAsync`) must be run with `CoreManager::GetTaskManager().Run(...)` and waited on through the returned handle. `Task::GetResult()` resume()s the coroutine in a loop and races with the pool.
- **A case leaves no state for the next one in the same process**: every shard runs many cases in one process, in any order a filter or `--gtest_shuffle` makes. State shared across the process (`PoolString` table, `EventBase<T>` dispatchers, `AbstractFactory<T>`, resource cache, the services of `EngineEnvironment`) is not reset between tests. Tests must clean up after themselves (unsubscribe, clear the cache, give back what they installed in `TearDown`). A case that pins the first `Intern` of a text, or that a refused text was never interned, takes a `FreshText(stem)` (`tests/Common/FreshText.h`); what can happen only once per process (a `StaticPoolString` registration, a queue type's first `Enqueue`) skips itself when it runs again. A leak between cases shows as a case that fails in its shard and passes alone; `bin/<Exe> --gtest_shuffle --gtest_repeat=3` finds one before a shard does.
- Do not wait with a fixed `sleep`; poll a condition with `WaitUntil` (`tests/Common/Wait.h`), never a poll loop of the file's own.

## GPU tests (`tests/Vulkan/`, `tests/SdlGpu/`, `tests/WebGl/`, `tests/WebGpu/`)

`BagiVulkanTests` holds what needs a Vulkan driver, over `VulkanModule` without a window. It is an executable of its own (added by the root `CMakeLists.txt` with `ENGINE_WITH_VULKAN`), so that `BagiEngineTests` needs no Vulkan loader; building `BagiEngineTests` builds it too, and it is one `ctest` entry, `BagiVulkanTests.Shard0`.

- The picture cases (the 2D calls of `IRenderer`, the passes of `IGpuDevice`) draw on a backend started without a window and compare captured pixels with a tolerance (drivers round the sRGB conversion differently): sample well inside a shape (`CaptureFrame()` and `ExpectPixel()` of `tests/Common/FrameCapture.h`, which take any `IRenderer`). A test that builds its own passes takes `QuadData`, `BytesOf` and `DepthPainter` (quads into a depth texture) from `tests/Common/GpuQuads.h`, and `Painter` (flat colours) from `GpuPassCases.h`.
- A case runs on **every** graphics device of the loader (a driver each: two on a Mac with the SDK's MoltenVK and KosmicKrisp) and prints its name and driver (`ctest -V`).
- **Skip rule:** only `VulkanDeviceError::NoDriver` skips, with `GTEST_SKIP() << kNoVulkanDriverMessage` (`VulkanTestSupport.h`); any other failure fails, and so does a `NoDriver` after the process has seen a driver (`tests/Common/DriverPresence.h`). ctest reports the entry Skipped when the output holds that text, whatever the exit code, so nothing else may print it, and every case of the executable needs a driver. `VK_DRIVER_FILES=/nonexistent ctest ... -R BagiVulkanTests` shows the skip.
- The entry runs with the Khronos validation layer (where it is installed; the Vulkan SDK has it) and fails on a `Validation Error` line of the output, so a case needs no check of its own. By hand: `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation bin/BagiVulkanTests` from the build folder, and read the output. After a change of barriers, passes or frame synchronization add `VK_LAYER_VALIDATE_SYNC=true`: the entry does not check hazards.

- **On Windows** a process of GPU cases holds one Vulkan instance to its end (`KeepVulkanDriversLoaded()`, called by the two `ForEach...` helpers): without it the processes died now and then under load on threads of the drivers, most likely because a driver is unloaded or taken down between two cases while its thread still runs. A case that starts a backend without the helpers calls it itself.

`BagiSdlGpuTests` (with `ENGINE_WITH_SDL_GPU`; one entry, `BagiSdlGpuTests.Shard0`; building `BagiEngineTests` builds it) is the same over `SdlGpuModule` (`src/Modules/SdlGpu/CLAUDE.md`).

**Shared cases.** A case every backend must give is listed once, in `tests/Common/GpuCases/<Topic>Test.cpp` as `TEST(BE_GPU_SUITE(<Topic>Test), <Case>)`, and compiled into all four GPU executables, so that no expected pixel differs between them and no executable links two backends. What only the two pages can give (a texture read back, ImGui over a window) is listed the same way in `tests/Common/GpuPageCases/`. A body with one list is written in its `TEST`; the bodies of `tests/Common/Gpu<Topic>Cases.h` stay there. Listed per folder are only a backend's own cases, under the suite name of their topic, and the frame cases.

- What differs between backends comes from a function of `GpuTestBackend.h` (`GpuPageTestBackend.h` for the pages), which each executable's `*GpuTestBackend.cpp` implements; a shared file includes no backend header.
- A backend defect that a case meets loosens no expectation and takes no case off a list: a function of the adapter says what the backend does not do, and the case ends in `GTEST_SKIP()` naming the defect, after what that backend does hold.
- A case that writes a shader at run time starts by skipping with `kNoShaderCompilerMessage` when `CompilesShaders()` is false (the two pages). A page's stand-in for a shader of a case comes from `CookedShader()` (`*CookedShaders.cpp` of its folder), which the case takes instead of its source.
- A single-thread page runs background work only in a frame of the tasks: a case that waits for a request calls `EngineEnvironment::UpdateGame()` in its poll, with a scene manager given to `UseSceneManager()`.

- A case runs on **every** SDL GPU driver the machine offers (macOS: `metal` and `vulkan`; elsewhere `vulkan`) through `ForEachSdlGpuBackend()` (`SdlGpuTestSupport.h`), and the output names each (`ctest -V`).
- **Skip rule:** a driver that answers `SdlGpuError::NoDriver` is passed over, and only a machine where none offers a device skips, with `kNoSdlGpuDeviceMessage`; a driver that answers so after it offered one in the same process fails the case instead; nothing else may print it, and every case needs a device.
- The devices are in SDL's debug mode: Metal's validation layer ends the process on a bad call, SDL's own checks are asserts (`SDL_ASSERT=abort` in the entry and set by the support for a run by hand), and the entry fails on a `Validation Error` line of the Vulkan driver's layer. The allocation case (`SdlGpuFrameAllocTest`, `macos-profile` only) alone runs without it, in a process of its own.

`BagiWebGlTests` (`tests/WebGl/`, over `WebGlModule`) is gtest compiled by Emscripten into a page, so it needs the SDK and a browser and **only the full run runs it**, through `BagiWebGlPageTests`: run it yourself after a change of that module, of `config/shaders/`, of `IGpuDevice` or of the shared cases. From the engine root, with a Python that has Playwright (`tools/web/tests/CLAUDE.md`):

```bash
cmake --build --preset macos-debug --target BagiDemoCook          # the page has no shader tool: a desktop cook gives it the .shaderbin files
cmake --preset web-release-single-thread -B build/web-gl-tests -DENGINE_WEB_GL_TESTS=ON -DENGINE_WEB_SHADER_DIR=$PWD/build/macos-debug/cooked/BagiDemo
cmake --build build/web-gl-tests --target BagiWebGlTests
python tools/web/tests/web_gl_tests.py --build build/web-gl-tests/bin
```

- The page preloads the engine's `config/` and `assets/`, and all cases share one program and one canvas, so one WebGL context object serves them all: a case destroys what it starts (`WithWebGlBackend()` of `WebGlTestSupport.h`).
- The runner also fails on a WebGL warning about an `INVALID_*` call, which a case does not see unless it asks `glGetError()`.
- After a change of `config/shaders/` or of `WebGlModule` the page also runs on a real GPU (`web_gl_tests.py --build build/web-gl-tests/bin --chromium-arg=--use-angle=default`, on Windows Direct3D 11): the runner's default is SwiftShader, which does not show what ANGLE's translation changes (`rendering-module.md`, "GLSL ES 3.00"). On Windows, in Git Bash, the shader folder is `-DENGINE_WEB_SHADER_DIR="$(pwd -W)/build/windows-clang-debug/cooked/BagiDemo"`, and the Python with Playwright is the one `python3 CI/scripts/setup_web_venv.py --python` prints.

`BagiWebGpuTests` (`tests/WebGpu/`, over `WebGpuModule`) is the same page for WebGPU, run by the same script and in the full run alone (`BagiWebGpuPageTests`): run it yourself after a change of that module, of `web/webgpu_device.js`, of `config/shaders/`, of `IGpuDevice` or of the shared cases.

```bash
cmake --preset web-release-single-thread -B build/web-gpu-tests -DENGINE_WEB_GPU_TESTS=ON -DENGINE_WEB_SHADER_DIR=$PWD/build/macos-debug/cooked/BagiDemo
cmake --build build/web-gpu-tests --target BagiWebGpuTests
python tools/web/tests/web_gl_tests.py --build build/web-gpu-tests/bin
```

- It draws on the machine's GPU; a machine whose browser gives no adapter gets exit 77 and nothing is checked.
- The browser answers a read-back from its own loop, so the page is linked with Asyncify and `WaitIdle()` sleeps until the answer; `CaptureFrame()` calls it. A release page cannot wait, and there a capture comes frames later.
- A case runs inside `WithWebGpuBackend()` (`WebGpuTestSupport.h`), which fails it on an error of the device; the runner fails on the page's warning of one too.

## Assertion System

**Macros** (from `BECore/Assert/AssertMacros.h`):
- `ASSERT(expr)` / `ASSERT(expr, "msg")` — Critical check
- `EXPECT(expr)` / `EXPECT(expr, "msg")` — Soft expectation  
- `FATALERROR("msg")` — Unrecoverable error

**Key points:**
- Always use `ASSERT` instead of `std::assert`
- Assertions emit `AssertEvent` through event system
- Handlers configured via `config/AssertHandlersConfig.xml`; the one with the lowest `priority` runs first, equal ones in file order (`AssertHandlerOrderTest`)
- A test that fails an engine assertion on purpose holds an `AssertBridge::Capture` (RAII; the bridge hands the events to its callback instead of failing the test)
- Compiled out when `ENGINE_ENABLE_ASSERTS` / `ENGINE_ENABLE_EXPECTS` is 0 (Release presets)

**Built-in handlers:**
- `DebugBreakHandler` — triggers debugger breakpoint
- `LogHandler` — logs assertion failures
- `StackTraceHandler` — prints a stack trace

## Checklist for New gtest Test
- [ ] `tests/BECore/<Name>Test.cpp` (engine, any module) or `tests/<Name>Test.cpp` of an app's repository (app) with `TEST(<Name>Test, ...)` in `namespace BECore::Tests`
- [ ] gtest macros, not engine `ASSERT` / `EXPECT`
- [ ] `static_assert` checks at file scope + `CompileTimeChecks` case
- [ ] Re-ran `cmake --preset ...` and `ctest --preset ...` is green
- [ ] If the test has reflected data: directory in `reflection_targets.json`
