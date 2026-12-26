# Apps Module Guidelines

## Overview

The contract between the engine and an app. `Apps` provides `IApp` and `AppManager`; each concrete app (`Chess` in the repository BagiEngine-Chess) lives in a repository of its own, derives from `IApp` and registers itself in `AbstractFactory<IApp>` through `BE_CLASS` reflection, with no hand-written registrar. One executable links one app; `AppManager` still handles several registered apps, but no widget exposes it.

## IApp

`IApp.h` is the contract. `AppManager::GetEditorTools()` holds the active app's editor tools: cleared before its `Stop()` (and in `Shutdown()`), registered after the next `Start()` (`.claude/rules/apps-editor-tools.md`). A document the app brings into the editor (a map, a level) is no editor tool and no part of `IApp`: it is found by reflection and works with no app active (`src/Widgets/AppDocuments/CLAUDE.md`).

## Control API (`IControllableApp`, `AppControl`)

A program or a model plays an app through `IControllableApp` (`Apps/IControllableApp.h`), from `IApp::AsControllable()`. `RegisterAppControl()` (from `AppManager::Initialize()`) registers the methods below in `CoreManager::GetControlService()` (`BECore/Control/CLAUDE.md`). They act on the active app, looked up on every call, and write their answer in place with a `JsonWriter` (the structs of `AppControlAnswers.h`, an app's documents as `JsonPayload`). A frame end hook pushes `state_changed` when the state version of the active app moved since the previous frame, whatever moved it; the first frame only records the version.

| Method | Params | Result |
|--------|--------|--------|
| `list_apps` | none | `{"active": name, "apps": [{"name", "scene", "controllable"}]}`; `active` is left out when no app is active |
| `switch_app` | `{"name"}` | `{"active"}` (while editing: the selected app, not started) |
| `reset` | the app's options (e.g. a seed) | `{"app", "version"}`; an app that is not controllable gets a plain `IApp::Reset()` and no version |
| `get_state` | none | `{"app", "version", "state"}` |
| `list_actions` | none | `{"app", "version", "actions": [..]}` |
| `perform_action` | the action object itself, one of `actions` | `{"app", "version", "outcome"}` (`version` is the one after the action) |
| `set_state` | the app's state (Chess: `{"fen"}`) | `{"app", "version"}` |
| `run_until` | `{condition, maxFrames?, dt?}`: a state pointer equals a value, the version moved, or an event arrived | `{met, frames, reason?, app?, version?}` and the clock of `step`; the limit is `met: false` (`.claude/rules/control-qa-api.md`) |

- Error codes of the methods and of an app: `AppControlErrors` in `IControllableApp.h`; a bad parameter is `ControlErrors::kInvalidParams`.
- The control root `app` (`Control/CLAUDE.md`, `ControlRoots`) is the active app by its most derived type, empty when none is active. It keeps `allowInterning` off, so a client cannot grow the `PoolString` pool. An app adds what a client may do beyond the table by marking a method of its `IApp` `BE_FUNCTION` (`call_method`) and a field `BE_REFLECT_FIELD` (`get_property` / `set_property`; `BECore/Reflection/CLAUDE.md`, "Reflection methods"); `BagiStress` is the example. The binding source `app` is the same object (`BECore/Bindings/CLAUDE.md`, "Sources").
- An app's own control methods write a `BE_CLASS` answer with `call.ReplyObject(answer)` and read `call.Params()`.

Writing the adapter of an app (the interface contract is in the header):

- Keep the rules free of JSON: the adapter is a small class next to the app that the `IApp` owns. It may reach a model that lives in a scene component through a provider function, which also lets a test drive it without a scene.
- `GetStateVersion()` must grow on every change a controller has to see and never go back.
- The parameters of `PerformAction`, `Reset` and `SetState` come from a client, untrusted: read them with the checked helpers of `BECore/Control/ControlParams.h`; a bad value is an error, not an assert, and a view is valid for the call only. `illegal_action` means the action is well-formed but not legal now.
- The state and the actions are for a model to read: short, self-explanatory names, a board as strings, no internal ids.
- `switch_app` looks the name up among the apps; do not intern a client's string into `PoolString`.
- `Apps/AppText.h` gives the text forms for the App panel and tests; they never record. The engine-level methods are tested with fake apps (`tests/BECore/AppControlTest.*`), an app's adapter in the app's own tests.

## Record and replay

A recording is JSON lines of the accepted `reset`, `perform_action` and `set_state` calls; an app opts in with `IsReplayable()` and `WriteReplayStart()`, and is replayable only when all its randomness comes from the seed and its delayed tasks follow game time. The file format, the methods, the mismatch kinds and the adoption steps: `.claude/rules/apps-replay.md`.

## State dumps

`state_dump` and `state_load` (`Apps/StateDumpControl.h`, registered by `AppManager::Initialize()`) write the moment of the running app to a file and load it back over it (`BECore/Dump/CLAUDE.md`). A load is a restart of the run: an app that keeps pointers into a scene drops them at `ScenesWillRestoreEvent` and looks them up again at `ScenesRestoredEvent`.

What an app holds outside its nodes, the UI variables and the windows comes back only through its hook, `IApp::SaveRunState()` / `LoadRunState()` (both false by default; a dump of an app without it lists that state as not saved). `LoadRunState()` runs after `ScenesRestoredEvent`, so node pointers are looked up again by then. The data comes from a file a person may have edited: check it as a client's parameters, read it into locals and apply only what was read whole, since an error the reader finds after the return is only reported. A generator goes through `WriteRng()` / `ReadRng()` (`BECore/Dump/RngState.h`).

## Seats (`ISeatedGame`)

For a turn-based game with several people and hidden information, which a server runs for clients in rooms (`src/Modules/Rooms/CLAUDE.md`). No scene and no `BE_CLASS`: the server owns the game object, every client is a seat. `Apps/ISeatedGame.h` is the contract.

- **Hidden information:** what `GetSeatView(seat)` returns holds nothing hidden from that seat, field by field (a count of the others' cards is fine, the cards are not). Write the test per field, not only a text search for hidden ids.
- The seat number, `options` and `action` come from a client, untrusted: the checked helpers of `ControlParams.h`, numbers range-checked as `int64_t` before narrowing, `invalid_params` for a malformed value, `illegal_action` for a move the rules refuse, `not_your_turn`, `invalid_seat`. An error changes nothing.
- **The answers are the game's own `BE_CLASS` structs** derived from the bases of `Apps/SeatedAnswers.h`, so `Rooms` needs no game type; `actions` is a `SeatedActionList<TAction>`, since the wire wants an array. Each element is accepted as is by `PerformSeatAction`.
- The outcome of `PerformSeatAction` may be sent to every seat: public information only. The `message` of an error goes to the one client that sent the action, but keep it free of hidden information too (it may quote what the client sent, never what the other seats hold).
- A computer goes the person's way: `ChooseComputerAction` writes the text a client would send and `PerformSeatAction` applies it. A game that returns true with no complete object is logged and its seat skipped.
- An applied action restarts its seat's turn limit, so it has to be progress.
- **Records** (`Apps/SeatedRecords.h`, `.claude/rules/rooms-records.md`): a game that keeps something about its players writes `WriteMatchResult` (for the rule only) and registers a `SeatedRecordRule` with its factory. The rule runs on the storage's thread, so it is pure.
- A server creates a game by name through `Apps/SeatedGameRegistry.h`, which the caller owns and fills; names come from a client and are never interned.
- Tests: `tests/BECore/Rooms/` (`FakeSeatedGame` with hidden hands, `LeakyFakeSeatedGame` its negative control, `ExpectNoLeak`; scenarios over the whole hub: `RoomsScenarioTest.cpp`).

## A content root

An app whose content is many documents of a few types registers a content root instead of a `CookableConfig` per file: `BECore/Cook/CLAUDE.md`, "Registering a content root".

## AppManager

`Singleton<AppManager>`, driven by `Application`.

- **Selected and active.** `GetSelected()` is the app the program is on, `GetActive()` the one that runs. They differ only while the scenes are edited (`BECore/Edit/CLAUDE.md`, "Play session"): the selected app's scene is the active one, but its `Start()` has not run, it has no editor tools and no app is active. So a component writes a field the scene file holds only while its app is active, or a save keeps it.
- **The scene of a Play.** A Play shows `GetSceneName()` of the selected app, then starts it. An empty name (the default of `IApp::GetSceneName()`, an app with no scene of its own) shows nothing: the open scene stays, `list_apps` writes an empty `scene`, and the export and the scene switcher take no scene from it. An app that says `PlaysOpenScene()` (a data-only one) is started on the scene open in the editor instead. After a `SwitchTo` during a Play, Stop keeps the new app selected and shows its scene, not the one open at Play.
- `Initialize()` creates one instance of every registered `IApp` and selects the default of an optional `AppsConfig.xml` (`Apps/AppsConfig.h`), else the first registered; an app executable has one, so it needs no file.
- `SwitchTo(name)`: see `AppManager.h`; an unknown or already selected name is a no-op.
- The end of a Play stops the app and ends its recording.

## Adding an app

An app is a repository of its own with the engine as the git submodule `engine/`. `python3 tools/newapp/new_app.py <folder>` writes one that builds and runs; [NEW_APP.md](../../../NEW_APP.md) is what a person still does around it. What it writes of the app itself:

```
<repo>/
├── CMakeLists.txt     # be_add_module + be_add_app_reflection + be_add_app_executable, and the tests
├── CMakePresets.json  # includes the engine's, defines none
├── src/<Name>/        # <Name>App.{h,cpp}, Components/ (scene glue); plain C++ rules in a folder of their own, App/
├── config/            # ApplicationConfig.xml (mode="Play"), SceneConfig.xml with the app's scene(s), TextureLibrary.xml, ...
├── assets/
└── tests/             # gtest sources, built as <Name>Tests
```

What holds for an app, however it was made:

1. `CMakeLists.txt`: the standalone block (`if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR) ... include(engine/cmake/BagiEngine.cmake)`), then `be_add_module(<Name> LINK BECoreModule EventsModule AppsModule SDLModule)`, `be_add_app_reflection(<Name>Module)`, `be_add_app_executable(Bagi<Name> APP_ROOT ${CMAKE_CURRENT_SOURCE_DIR} MODULES <Name>Module)` and, under `ENGINE_BUILD_TESTS`, `be_add_app_tests(<Name>Tests SOURCES ... LINK <Name>Module)` (documented in `cmake/BagiEngine.cmake`).
2. Derive `IApp` with `BE_CLASS(<Name>App)`, include `<Generated/<Name>App.gen.hpp>` in the `.cpp`. No entry in `reflection_targets.json` (engine directories only): `be_add_app_reflection` scans the app's own `src/`.
3. A `Scene` with the name `GetSceneName()` returns is in `config/SceneConfig.xml`. It replaces the engine's file, so it holds every scene the app uses.
4. The app's `config/ApplicationConfig.xml` has `mode="Play"`, else the app starts in the editor ("Run mode" in `BECore/CLAUDE.md`). It replaces the engine's, so it keeps `type`, `renderer` and `path`.
5. Re-run `cmake --preset ...` after a new source file.

The engine must stay free of app names: no engine code, CMake or config refers to a concrete app.

## Gotchas

- Scene and input events are global (`BECore/Scene/CLAUDE.md`): an app's components subscribe with `SubscribeInScene`, so they react only while their scene is active. A component that reads the app's shared model must still check that the app is the active one (a model in the `IApp`: `AppManager::GetInstance().GetActive()->Cast<TheGame>()`).
- `IApp` has no per-frame hook: per-frame work belongs in a component on the app's scene.
- In Play mode there is no ImGui context: an app component must not call `ImGui::` without checking `ImGui::GetCurrentContext()`. HUD and menus are UI canvases of the engine (`BECore/UI/CLAUDE.md`), which draw in both run modes and whose `InputEvents::ActionEvent`s a component answers with `SubscribeInScene`.
- An app can open on a menu scene: its buttons switch scenes through `CoreManager::GetSceneManager().SetActiveScene()`.
