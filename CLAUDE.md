# CLAUDE.md

BagiEngine: a C++23 engine for apps and games on a scene graph of `SceneNode` + `IComponent`, with dense lists per subsystem derived from the components (`src/Modules/BECore/Scene/CLAUDE.md`, "Object model"). Code, comments, docs and commits are in English; explanations to the user in Russian when the user writes in Russian.

## Build and test

Presets of `CMakePresets.json` build into `build/<preset>/` (`bin`, `lib`); the `build` skill reads `.claude/rules/build-project.md`; presets and `BE_WITH_EDITOR`: `cmake/CLAUDE.md`.

```bash
cmake --preset macos-debug           # configure, regenerates reflection code
cmake --build --preset macos-debug   # BagiStress, BagiDemo, BagiPlayer and the test executables
ctest --preset macos-debug           # each gtest executable in shards, 8 at a time, without label extended
ctest --preset macos-debug-all       # every test (build-project.md, "Tests")
```

- Exceptions are disabled. Re-run `cmake --preset` after changing `BE_CLASS` / `BE_REFLECT_FIELD` or adding files (sources are globbed).
- Tests: `BagiEngineTests` (`tests/`), `BagiVulkanTests`, `BagiSdlGpuTests` (both skipped without a driver), `StressTests`, `DemoTests`, `PlayerTests`, `BagiStressControlSmoke`, `BagiDemoControlSmoke`, `BagiPlayerControlSmoke`, `BagiStressScenario.*`, `<Exe>ModelCheck` over the `.glb` files of its content (77 without their executable). **They run 8 at a time**: temp names from `tests/Common/TempPath.h`, port 0, polls with a time limit, never read `engine.log` (`.claude/rules/tests-module.md`). Runtime `ITest`s run at app start-up (`config/TestsConfig.xml`).
- Untrusted input (save and content readers, WebSocket, rooms, control API) has fuzz targets: `FuzzCorpusTest` in every `ctest`, libFuzzer in `macos-fuzz` (`tests/Fuzz/CLAUDE.md`). Python tools: `tools/CLAUDE.md`.
- **Licence:** Beerware; every vendored library or font has a row in `THIRD_PARTY_NOTICES.md` (ctest `BagiThirdPartyNotices`), added in the same commit.

## Architecture

**Engine and apps:** the engine knows no concrete app. An app is its own repository carrying this one as `engine/` (`NEW_APP.md`), uses only `cmake/BagiEngine.cmake` (`be_add_*`) and registers an `IApp` (`src/Modules/Apps/CLAUDE.md`). One executable is one app; `src/main.cpp` is compiled into each.

**Module order** (bottom → top; every module links `BECoreModule`, which provides the PCH):
```
BECore → Events → TaskSystem → Physics → RemoteControl → SDL → Vulkan / SdlGpu / WebGl / WebGpu → Apps → Rooms → RoomClient → RoomStore → RoomServer → Runtime (src/Application, src/Widgets) → app → executable
```
`BECore` includes headers of Events, TaskSystem and the SDL3 **library** (input types, files), never of the SDL module or of any module above it. `LuauHost` (the Luau binding of `BECore/Scripting` and `ScriptComponent`) stands on `BECore` and Events; `be_link_engine` links it into every executable. `TextureCook` (the texture cook) stands on the SDL module; desktop only, no game executable links it.

**Stack:** CMake 3.31+ / Ninja, SDL3, ImGui, EASTL, pugixml, stb, dr_flac, fmt, Box2D, Jolt, Luau, GoogleTest.

```
src/Application/  the application loop (RuntimeModule)
src/Widgets/      editor panels and frame widgets, no app UI (.claude/rules/widgets-module.md)
src/Modules/      engine modules (Physics/: Box2D's and Jolt's hooks and task bridges); RoomStore, RoomServer only with ENGINE_WITH_REMOTE_CONTROL,
                  RmlUiHost only with ENGINE_UI_RMLUI; LuauHost: scripts over BECore/Scripting
                  vendored, never edited, left out of searches: EABase, box2d, JoltPhysics, Luau, fmt, imgui, pugixml, RmlUi, stb, dr_libs, tracy, basisu
config/, assets/  engine content; an app's file of the same name wins (FileSystem/CLAUDE.md)
tools/            Python and helper tools (tools/CLAUDE.md)
```

**BECore subsystems** (most have a `CLAUDE.md`, some only in a subfolder): `GameManager/CoreManager` (service locator), `Scene/`, `Board/`, `Edit/` (undo and redo), `UI/`, `Text/`, `Animation/`, `Model/`, `Skeleton2D/`, `Particles/`, `Control/`, `Save/`, `Dump/` (state dumps), `Scripting/`, `Scenario/` (play scenarios), `Config/`, `Cook/` (XML content to `.bin`), `File/`, `FileSystem/`, `Resource/`, `Renderer/`, `Audio/`, `Bindings/`, `Reflection/`, `Logger/`, `Profiler/`, `Memory/` (arenas, pools), `Telemetry/`.

**Serialization:** split `ISerializer` / `IDeserializer`, never archive-style. Reflection code is generated from `BE_CLASS` / `BE_REFLECT_FIELD` (`.claude/rules/reflection-module.md`).

## Code style

`.clang-format` rules (`clang-format` skill). `PascalCase` types, methods, namespaces, enum values; `camelCase` locals; `_camelCase` private members; `T` / `TName` template parameters; `"Key"_intern` for `PoolString` literals.

**DO:**
- `BECore` type names (`String`, `StringView`, `Vector`, `HashMap`, `Optional`, `UniquePtr`, ...); `eastl::` / `std::` only in `BECore/Types/` and reflection traits (`Types/CLAUDE.md`). `PoolString` for identifiers and keys: a code constant is `"text"_intern` (named in a structure per file, `PoolString/CLAUDE.md`), `Intern(text)` only for names from data; `Intern("literal")` does not compile; ctest `BagiPoolStrings` holds the rest.
- `IntrusivePtr<T>` (no raw `new` / `delete`), `Singleton<T>` for global services, `PassKey<T>` for access control.
- `CORE_ENUM` instead of `enum class`, `EnumUtils<E>` to convert.
- `ASSERT()` / `EXPECT()` / `FATALERROR()` compile out in Release: no side effects inside. `std::expected<T, E>` for recoverable errors.
- `BECore/Threading/` primitives, each lock with `BE_LOCK_SITE("name")` (`Threading/CLAUDE.md`).
- Callbacks: `MoveOnlyFunction` stored, `FunctionRef` as a parameter, `FixedFunction<Bytes>` where it must never allocate (`Utils/CLAUDE.md`); no `std::function`.
- `Format("... {}", args)` / `"... {}"_format(args)` (`Format/CLAUDE.md`); log with `LOG_X("... {}", args)`, never `LOG_X(Format(...))`.
- `override`, `#pragma once`, namespace closing comments, inline member initialisers.
- **Comments** say *why* or state a contract, invariant or trap; never restate code, tell history, repeat a constant's value or retell a test; cite a `CLAUDE.md` section only if that heading exists. `CI/scripts/check_comment_only.py` proves a comment-only diff.
- New code goes in the matching module, after looking at similar code; widely used headers go into `BECore/pch.h`; a new module: `.claude/rules/cmake-rules.md`.
- `#include "..."` only for a source including its own header; every other include is `<...>` from an include root. A header compiles alone. Ctests `BagiIncludeStyle`, `BagiHeadersStandalone`.
- **Zero allocations in a steady frame:** rebuild only when a key moved, keep lists as members. Check in `macos-profile` (`Profiler/CLAUDE.md`); for scripts the line is drawn in `LuauHost/CLAUDE.md`.

**DON'T:** bring back a `game` name of the product that is now `app` (ctest `BagiRemovedNames`, `CI/scripts/check_removed_names.py --table`); `std::string` / `std::string_view` / `fmt::` where the engine types fit (a real boundary says `//-NoStd: <why>`; ctest `BagiTypesCheck`); names like an alias (`Span`, `Map`); `enum class`; C-style casts; `+` string concatenation; unnamed magic numbers; globals; circular module dependencies; abstractions the task does not need.

## After making changes

- `clang-format` changed files; after include changes `strip-pch-includes` (`.cpp` only).
- A change of what a content file may say adds a C++ step to `BECore/Migrate/Steps/` (`BECore/Migrate/CLAUDE.md`) and bumps `kContentVersion`; an app's content is changed through the control API (skill `content-edit`) or `tools/migrate`, never by hand (`tools/migrate/CLAUDE.md`).
- A config with the header `GENERATED by tools/tables` is never edited by hand: its table is, and `tools/tables/tables.py import` writes it again (a hook denies the edit; `tools/tables/CLAUDE.md`).
- A change of the public C++ API keeps the old name as `[[deprecated("use X")]]` (until the next MAJOR, which removes what `CI/scripts/check_deprecated.py` lists), and the entry says how an app follows. Levels: `docs/guide/compatibility.md`; an experimental break is not `Breaking`. `todo-merge` writes the changelog fragment, a developer never does (`tools/changelog/CLAUDE.md`).
- A new capability says how a data-only project uses it: `.claude/rules/todo-project.md`, "Checks of a change".
- Plans live in the todo store, never in git (`tools/todo/todo.py plan put NAME.md`). Status `review` is set only by `todo-loop`; `/todo-merge` merges, closes and deletes the branch.

## Docs, rules and skills

- **Docs budget:** this file loads into every session: under 12k characters; a nested `CLAUDE.md` under 20k. Put a fact in the nested file of its folder; write contracts and reasons, not what a test checks, constant values, measurements or history. `python3 CI/scripts/check_doc_budget.py --root .` (ctest `BagiDocBudget`)
- `docs/guide/` is the guide for people, in its own rules (`.claude/rules/guide-docs.md`): no `CLAUDE.md`, outside this budget, checked by ctest `BagiGuideCheck`.
- `.claude/rules/`: path-scoped guidance; `build-project.md`, `todo-project.md`, `perf-project.md`, `qa-project.md` are read by the skills.
- `.claude/skills/` and `.claude/agents/` are shared with apps by symlink; the per-repository part is in those four rules files. `sync` is the owner's command only and never pushes.
