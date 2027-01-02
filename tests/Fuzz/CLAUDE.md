# tests/Fuzz: fuzz targets for input nobody trusts

Library `BagiFuzzTargets`: one plain function per kind of untrusted input, `void Fuzz<Name>(const uint8_t* data, size_t size)` in `BECore::Fuzz` (`FuzzTargets.h`), the deterministic mutator and the writer of the generated seeds. The remote MCP gateway's Python target lives with its tool (`tools/agentremote/CLAUDE.md`, "Fuzzing"). Two ways run the same functions (commands: `.claude/rules/build-project.md`, "Fuzzing"):

- **`FuzzCorpusTest`** (part of `BagiEngineTests`, so of every `ctest`) replays every corpus file through its target; the `extended` entry `BagiFuzzMutations` also mutates the seeds (`BAGI_FUZZ_ITERATIONS` over the target's cost weight). An engine `ASSERT` reached by input is a gtest failure, a `FUZZ_CHECK` or a sanitizer report kills the process.
- **libFuzzer**, for long runs: preset `macos-fuzz` (ASan + UBSan, asserts and expects ON; `cmake/CLAUDE.md`, "Sanitizers and fuzzing") and `macos-fuzz-shipped` (Release, both OFF), one executable `BagiFuzz<Name>` per target over the same function. A libFuzzer process has no gtest, so `InstallAssertAbort()` makes a reached engine assertion abort.
- **Why the corpus also runs with asserts off** (`macos-release`, `macos-fuzz-shipped`): an `ASSERT` or `EXPECT` that compiles out leaves the code after it to run on the bad input, so a check that only an assertion held is a hole in a shipped build. The properties of a target are `FUZZ_CHECK`s for that reason.

## The targets

| Target (`Fuzz<Name>`) | Guards |
|-----------------------|--------|
| `BinaryDeserializer` | `BinaryDeserializer::LoadFromBuffer` |
| `BinaryContent` | `LoadContentBytes`, the one loader that trusts a file's hashes, and `LoadFromContent` |
| `XmlDeserializer` | `XmlDeserializer`, lenient and strict |
| `JsonDeserializer` | `JsonTape`, `JsonDeserializer`, the JSON writers, `CallMethod` |
| `SaveEnvelope` | `SaveGameService::Peek` / `Load`, the reader of `ScriptStore` |
| `SceneNode` | node references and component deserialization |
| `WebSocketFrame` | `WebSocketFrameParser`, both peers |
| `Handshake` | the WebSocket opening handshake and URL |
| `RoomProtocol` | the room messages and `SanitizePlayerName` |
| `RoomHub` | `RoomHub` over the demo game |
| `ControlRequest` | `ControlService::Post` |
| `McpRequest` | the editor's MCP server without its socket, and the page server's reader and paths |
| `HttpResponse` | the HTTP client's reader of an answer |
| `WebUi` | `UIWebCompiler::Compile` and the XML it writes |
| `UiTables` | the loaders of `UIStrings` and `UIThemes` |
| `PanelAsset` | the reader and validator of a panel file |
| `ClipFile` | the clip readers, `CheckClip` and a few steps of a play |
| `UiGeometry` | the numbers of a content file in the UI layout and meshes, and those of a chart |
| `AudioWav` | `DecodeWav` |
| `AudioFlac` | `DecodeFlac`, its stream, `EncodeWav` |
| `AudioOgg` | `DecodeOgg` (scratch and heap) and the Ogg stream, the vendored `stb_vorbis` behind them |
| `FontFile` | `CheckFontData` and every query of `Font` over what it accepts, the vendored `stb_truetype` behind it |
| `Glb` | `ImportGlb` and the sampling of its clips; over a model that imports, its boxes, its counts and what it places node by node, and `MakeModelLods`: the result imports and its levels come off |
| `JpegSides` | `ReadJpegSides` |
| `Skeleton` | `ReadSkeletonData` and the animator over what passes |
| `ShaderBinary` | `ReadShaderBinary` and its write-back |
| `ScriptSource` | a script file run by `LuauVm` with its hooks, and its declared fields read |
| `ScriptCall` | `ScriptHost`, what a script reaches the engine through |
| `XmlText` | `XmlTextDocument` of the content migration |
| `CookedTexture` | `CookedTexture::Open` and the reads of what opens |
| `EnvironmentFile` | the reader of a cooked `.env` sky |
| `RadianceImage` | the reader of a Radiance `.hdr` source |
| `GltfLayout` | `ReadGlbLayout`, the reader of a level layout |
| `StateDump` | `ParseStateDump` and the detached read of a dump's scenes |
| `ScenarioFile` | the reader of a scenario file of a project, and the judge of its expectations |
| `TerminalOutput` | `TerminalScreen` over libvterm: what a program prints into a chat's terminal |
| `SheetReport` | the placeholders of a report template and `ParseSymbol` |
| `FieldFormula` | `CompileField`, its unit check and a run of what compiles |

Not covered: the sockets and threads of the transports (`tools/rooms/hostile.py` over real sockets), `LoadFromFile` of both readers (a path is not a byte input), image assets (vendored decoders), the editor's user files, the other control methods (`ui_*`, `screenshot`, the profiler: they need a scene, renderer or profiler), and the pool of interned strings, which never frees.

## A target

- Feeds the bytes to the real code and checks properties inside (`FUZZ_CHECK`, which holds in every build; not the engine `ASSERT`). Exception free like the engine: a malformed input is a refusal or undefined behaviour, and the second is the finding.
- Reads no file and no clock, uses no service that needs the repository directory, and never sizes an allocation by a number read from the input unless the code under test checked it. State is local to the call.
- Bounded work: the cost of one input is limited by a budget in the target, because a reader that finds a name by scanning its scope costs scope-size per read. Cost weights follow the time of one input; a new target keeps its share of `BAGI_FUZZ_ITERATIONS` near 2 s in Debug.
- To add one: `Fuzz<Name>.cpp` (picked up by the glob), the declaration and a row in `FuzzTargetList()` (`FuzzTargets.h/.cpp`), a folder `corpus/<folder>/` with seeds, and a `be_add_fuzz_executable` line in `CMakeLists.txt`. `run_fuzzers.py` reads the rows of `FuzzTargets.cpp` with a regex: keep one row per line in the shape `{"Name", &FuzzName, "folder", weight}`.
- **Reflected probe** (`tests/BECore/FuzzProbe.h`): `ProbeState` has a field of every kind a content file or a save has. Its `.gen.hpp` holds non-inline definitions, so `FuzzProbeAccess.cpp` alone includes it; every other file goes through `FuzzProbeAccess.h`.

## Before changing a reader or its seeds

- **Input layouts** are contracts with the committed seeds. Those in `Fuzz*Input.h` are shared with the code that writes the seeds; an operation or a name is its place in a list, so those lists grow **at the end only**. `SceneNode` takes `scene text, NUL, node file[, NUL, inner node file]` and `WebUi` `html, NUL, css`; `McpRequest` takes an input that opens with `{` as the body of an admitted request, so mutations reach the protocol. `TerminalOutput` takes rows, columns, then what a program prints, with `0xFF, operation` for what the person does (its `.cpp`), and in a build without the editor compiles `TerminalScreen` and libvterm itself (`CMakeLists.txt`).
- **Judges restate the format** and change with it: the panel format (`FuzzPanelAsset`), `ClipLimits` (`FuzzClipFile`), the grammar of strict integers and booleans (`FuzzXmlDeserializer`), what a room client may be told (`WireJudge.h`).
- **Checksums, digests and stamps hide mutations.** The binary targets feed the bytes again under a true header (and pool checksum), `CookedTexture` and `EnvironmentFile` seal them again. A `state_dump` seed holds tokens for the engine and content versions, which a release or a content bump would otherwise make stale; `StateDump` feeds the bytes again with the build's own. Texture levels are read only of a file as it is: the transcoder asserts on damaged blocks.
- `FuzzBinaryDeserializer` reads every name with every overload: only the overload of the entry's own type may succeed, except that a `String` and a `PoolString` read either text tag (`FuzzBinaryWalk.h`).
- `FuzzSkeleton`, **finite only when tame:** the validator bounds sizes, not magnitudes, so world maps and vertices are judged finite only for tame locals and attachments.
- `FuzzScriptSource` runs with **the time limits off** (a verdict must not depend on the machine), so the native work of one step is bounded by the memory cap alone: an input that runs long points at a builtin to bound (`LuauHost/CLAUDE.md`, "The sandbox"). The chunk that shows the VM still serves allocates nothing, because the input may hold the whole cap.
- **What the targets cannot show.** `PoolString` interns the text of an input (a `PoolString` field) and never frees it, so a long run keeps growing, and `FuzzBinaryContent` adopts every accepted input as a block. An array of more than `kMaxArrayElements` needs a seed over `kMaxFuzzInputSize`: its test is in `ReaderLimitsTest`, not in the corpus.

## The corpus

- `corpus/<folder>/`, small files (one over `kMaxFuzzInputSize` fails the replay), real inputs where a real one exists, no hand-typed hex. Real ones come from `tests/BECore/ModelData/make_sample_glb.py` and, for levels with their record, `MakeModelLods` (`Glb`), `tools/artgen/tests/fixtures/jpeg` (`JpegSides`) and `tests/WebGl/CookedSample` (`CookedTexture`).
- Generated seeds come from `MakeGeneratedSeeds()` (`FuzzSeeds.cpp`), made with the engine's own writers. After a format changes, `FuzzCorpusTest.GeneratedSeedsAreTheCommittedFiles` fails: write them again with `BAGI_FUZZ_WRITE_SEEDS=<repo>/tests/Fuzz/corpus build/<preset>/bin/BagiEngineTests --gtest_filter=FuzzCorpusTest.WriteSeeds` and commit the files.
- `.gitattributes` marks `corpus/**` binary: a seed is raw bytes, and `text=auto eol=lf` would rewrite it in the repository and break that test on a fresh checkout.
- A finding becomes a regression seed `fix-<what>` in the folder of its target, committed with the fix and a test next to the fixed code. Seeds are never deleted to make a run pass.

## The mutator

`Mutate` / `ApplyMutation` (`FuzzMutator.h`) use their own generator only: the `<random>` distributions and `std::random_device` differ between platforms.
