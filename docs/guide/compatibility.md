# What you can rely on

**The promise holds from release 1.0.0 on.** Below 1.0.0 any minor release may break: a break of something stable is listed under `Breaking` in the [changelog](../../CHANGELOG.md), with `Adapt:` and how to follow. A patch breaks nothing stable.

Before you build on a part of the engine, find it in a table below. What this page does not list is internal.

## Levels

From 1.0.0:

| Level | Patch release | Minor release | Major release | A change that breaks you is listed |
|-------|---------------|---------------|---------------|------------------------------------|
| stable | fixes, may add, breaks nothing | adds, breaks nothing | may break | under `Breaking`, with `Adapt:` |
| experimental | may change | may change | may change | under `Changed`, starting `Experimental:` |
| internal | may change | may change | may change | nowhere, not even as a line |

## Versions

- The promise is between releases, the tags `vX.Y.Z` of the branch `main`. A commit between two tags promises nothing.
- From 1.0.0, code, content and saves that work on 1.a work on every later 1.b. Never the reverse: there is no downgrade.
- Version numbers have gaps, because several branches share one counter ([what a version means](../../tools/changelog/CLAUDE.md#what-a-version-means)).
- No fix is backported to an older release. To get a fix, move to the newest one.

## What counts as breaking

This is about what is stable. These are breaking:

- your code stops compiling;
- documented behaviour changes;
- a file or a message that this page calls stable is no longer read;
- a name is removed, or renamed without keeping the old one ([Deprecated names](#deprecated-names));
- a supported platform is dropped.

These are not:

- a bug fix or a security fix, also one that now refuses hostile input it took before;
- a new overload, field or enum value;
- a new member of an answer or a message, because a client ignores what it does not know. So compare the members you care about, not a whole answer;
- a deprecation warning.

## The C++ API

The promise is about source code: rebuild, and it compiles. There is no binary compatibility, because the engine is built from source with your app.

The folders of `src/Modules/BECore/`:

| Folder | Level |
|--------|-------|
| `Animation/` | stable |
| `Application/` | stable |
| `Assert/` | stable |
| `Audio/` | stable |
| `Bindings/` | experimental |
| `Board/` | experimental |
| `Clipboard/` | stable |
| `Clips/` | experimental |
| `Config/` | stable |
| `Control/` | stable |
| `Cook/` | experimental |
| `Device/` | stable |
| `Dump/` | experimental |
| `Edit/` | experimental |
| `File/` | stable |
| `FileSystem/` | stable |
| `Format/` | stable |
| `GameManager/` | stable |
| `Input/` | stable |
| `Lifecycle/` | stable |
| `Logger/` | stable |
| `MainWindow/` | internal |
| `Math/` | stable |
| `Mcp/` | internal |
| `Memory/` | experimental |
| `Migrate/` | experimental |
| `Model/` | experimental |
| `Particles/` | stable |
| `PoolString/` | stable |
| `Profiler/` | experimental |
| `Random/` | stable |
| `RefCounted/` | stable |
| `Reflection/` | stable |
| `Renderer/` | experimental |
| `Resource/` | stable |
| `Rules/` | experimental |
| `Save/` | stable |
| `Scene/` | stable |
| `Scripting/` | experimental |
| `Skeleton2D/` | experimental |
| `Tests/` | internal |
| `Text/` | stable |
| `Threading/` | stable |
| `Time/` | stable |
| `Tutorial/` | experimental |
| `Types/` | stable |
| `UI/` | stable |
| `Utils/` | stable |
| `Values/` | experimental |
| `Widgets/` | internal |

The other modules and code:

| Code | Level |
|------|-------|
| `src/Modules/Apps/` | stable |
| `src/Modules/Events/` | stable |
| `src/Modules/LuauHost/` | experimental |
| `src/Modules/Physics/` | experimental |
| `src/Modules/RemoteControl/` | internal |
| `src/Modules/RmlUiHost/` | experimental |
| `src/Modules/RoomClient/` | stable |
| `src/Modules/RoomServer/` | internal |
| `src/Modules/RoomStore/` | internal |
| `src/Modules/Rooms/` | stable |
| `src/Modules/SDL/` | internal |
| `src/Modules/SdlGpu/` | internal |
| `src/Modules/TaskSystem/` | stable |
| `src/Modules/TextureCook/` | internal |
| `src/Modules/Vulkan/` | internal |
| `src/Modules/WebGl/` | internal |
| `src/Modules/WebGpu/` | internal |
| `src/Application/` and `src/Widgets/` | internal |
| The own APIs of the vendored libraries (the engine's type names are in `Types` above) | internal |

## CMake

| Surface | Level |
|---------|-------|
| `be_add_module` | stable |
| `be_add_app_reflection` | stable |
| `be_add_app_executable` | stable |
| `be_add_app_tests` | stable |
| `be_add_app_control_tests` | stable |
| `be_add_app_cook_test` | stable |
| `be_add_app_scenario_tests` | stable |
| `be_add_headless_executable` | stable |
| `be_link_engine` | stable |
| `be_force_include_pch` | stable |
| `be_deploy_runtime_libs` | stable |
| `be_web_preload_args` | stable |
| `be_add_app_tables_check` | experimental |
| `be_add_native_programs` | experimental |
| Every other `be_*` function | internal |
| The preset names of `CMakePresets.json` | stable |
| `BE_WITH_EDITOR` | stable |
| `ENGINE_BUILD_TESTS` | stable |
| `ENGINE_ENABLE_ASSERTS`, `ENGINE_ENABLE_EXPECTS` | stable |
| `ENGINE_WITH_VULKAN`, `ENGINE_WITH_SDL_GPU` | stable |
| `ENGINE_WITH_REMOTE_CONTROL` | stable |
| `ENGINE_STATIC_SDL` | stable |
| `ENGINE_SINGLE_THREAD` | stable |
| `ENGINE_UI_RMLUI` | experimental |
| Every other `ENGINE_*` option of the [options table](../../.claude/rules/cmake-rules.md) (sanitizers, coverage, the profiler, ccache and the like) | internal |

The oldest version of a tool the build takes (CMake, the compiler, the Vulkan SDK) may rise in a minor release. It is then listed under `Changed`.

## The control API, MCP and Python

| Surface | Level |
|---------|-------|
| The request, response and push envelope, its error codes and the protocol number that `ping` reports (`kProtocolVersion`) | stable |
| `ping` | stable |
| The [methods of an app](../../src/Modules/Apps/CLAUDE.md#control-api-icontrollableapp-appcontrol): `list_apps`, `switch_app`, `reset`, `get_state`, `list_actions`, `perform_action`, `set_state`, `run_until` | stable |
| `record_start`, `record_stop`, `replay` | stable |
| `get_property`, `set_property`, `call_method`, `schema` | stable |
| `step`, `status` | stable |
| `play`, `stop`, `pause`, `resume`, `quit` | stable |
| `set_window`, `screenshot` | stable |
| `ui_tree`, `ui_click`, `ui_type`, `click_at`, `wheel_at` | stable |
| Every other method: the editor, documents, scene editing, validation, art generation, ImGui input, jobs, activity, events, logs, the web link, `batch` and the rest | experimental |
| MCP tool names, their parameters and guide topics (a model reads the list in each session) | experimental |
| Python: `bagi_control_client` | stable |
| Python: `AppSession` of `bagi_session` | stable |
| Scenario files (`"scenario": 1`) and `bagi_play` | stable |
| The other Python modules of `tools/control/` | experimental |

Control paths and scripts use the reflected names of C++ classes. So a rename of a reflected field or method of a stable class breaks your C++, your control paths and your scripts alike.

## Content files

| Surface | Level |
|---------|-------|
| Scene files and node files | stable |
| Bindings documents, panel assets and the engine's configs | stable |
| Screens (`.ui.xml`, `.ui.html` and their styles) | stable |
| Animation clips | stable |
| The other XML files the engine reads from `config/` and `assets/` | stable |
| Luau scripts | experimental |
| 3D models, 2D skeletons, shaders and materials | experimental |

How content of an older release keeps opening:

- A later release opens stable content of every earlier one, down to a file with no `contentVersion`, which counts as version 1.
- Scene files and node files carry that version. A project is migrated when you open it. An app repository runs [`tools/migrate/migrate.py`](../../tools/migrate/CLAUDE.md) after an engine update.
- A migration step is never removed, also in a major release.
- A file newer than the engine is refused.
- A new content version may come in a minor release, when its step brings every valid file over with no hand work. A step that refuses a valid file, or leaves you work by hand, is breaking.
- The steps rewrite scene files, node files and the documents listed in `src/Modules/BECore/Migrate/MigrationRun.cpp`. For every other stable file, a change of meaning that makes you edit it is breaking.
- The migration steps of your own app are yours to keep.

## Saves

| Surface | Level |
|---------|-------|
| The save file and `SaveGameService` | stable |
| The place of saves and user files: on a desktop, in an exported app and in the browser | stable |

- A later release loads what an earlier one of the same major release saved. A major release may stop loading older saves; the changelog then says so under `Breaking`.
- An older release may refuse a newer save.
- The content migration does not touch saves. So a rename of an engine field that your app can save is breaking, and waits for a major release.
- The version of your own state (`SaveSchema`) is yours. Raise it when your data changes its meaning.

## Replays and rooms

| Surface | Level |
|---------|-------|
| Replay files (`"replay": 1`) | stable |
| The numbers `Rng` draws from a seed | stable |
| The room protocol (`kRoomProtocolVersion`) | stable |
| `ISeatedGame` | stable |
| Stored player records, which the schema steps of the store carry forward | stable |
| The record rules of a game | experimental |
| Account tickets (`bt1`) | experimental |

A room client and a room server of one major release work together, whichever of the two is newer. A new feature needs both.

That an old recording gives the same outcome on a newer release is **not** promised: the rules of the game and the engine under it may change between releases.

## Projects and exported packages

| Surface | Level |
|---------|-------|
| The project folder (`project.xml`); an older one is migrated when you open it | stable |
| The command line of `tools/export/export.py` | stable |
| Its `== export ...` result lines | stable |
| The layout of the files inside a package | internal |
| The cooked `.bin` and `.shaderbin` files, which fit one exact executable | internal |
| Packing an APK | experimental |

## Not promised

None of these is promised in any release:

- binary compatibility;
- the text of log lines;
- the look of the editor, its hotkeys and its window layout;
- exact rendered pixels and the default theme;
- performance;
- the tools under `tools/` that this page does not name;
- the agent skills and rules, and the todo store.

## Deprecated names

Below 1.0.0 an old name stays only until the next merge into the engine, so read `Breaking` at every update.

From 1.0.0 a deprecated name of a stable surface stays until the next major release, and at least one tagged release carries the warning before the name is removed:

| Surface | How the old name stays |
|---------|------------------------|
| C++ | `[[deprecated("use X")]]` |
| CMake | `message(DEPRECATION)` |
| Control methods and Python names | an alias |

A change that cannot keep the old name waits for a major release.

Before a major release, `python3 CI/scripts/check_deprecated.py --root .` lists the C++ and CMake names that the last release already marked as old. Those are the ones that can go.

## Platforms of 1.0

| Platform | Support |
|----------|---------|
| macOS on Apple Silicon | supported and tested |
| Windows x64, built with Clang | supported and tested |
| Web (Emscripten, WebGPU or WebGL 2) | supported; the test suite does not run in a browser |
| Android, API 26 and up (arm64) | experimental until it is checked on real phones |
| Linux | the room server only |
| iOS | not supported, there is no build yet |
| Linux desktop apps | not supported |
| Consoles | not supported |
| Windows with the MSVC presets | a fallback, no promise |
| macOS on an Intel Mac | untested |

## Marking something experimental

This part is for those who change the engine.

- This page names what is experimental.
- Something experimental inside a stable area (a class, a function, a control method) also gets a comment that starts `Experimental:` on its declaration, in C++, CMake or Python. The description of a control method starts with the same word.
- A change that breaks it goes into the changelog under `Changed`, starts `Experimental:` and ends with `Adapt:`. It never goes under `Breaking`, so it forces no major release. `changelog.py breaking --since <version> --all` shows these lines.
- Experimental may become stable in any minor release. Stable never becomes experimental without a major release.
