# Games Module Guidelines

## Overview

The contract between the engine and a game. `Games` provides `IGame` and `GameManager`; each concrete game (`Chess` in the repository BagiEngine-Chess) lives outside the engine, in a repository of its own, derives from `IGame` and registers itself in `AbstractFactory<IGame>` through `BE_CLASS` reflection. There is no hand-written registrar. One executable links one game; `GameManager` still handles several registered games (switching, `GetAll()`), but no widget exposes it.

## IGame

`IGame` is a `RefCounted` `FACTORY_BASE`:

| Member | Meaning |
|--------|---------|
| `GetName()` | Unique id, also the display label and the key in `GamesConfig.xml` |
| `GetSceneName()` | Name of the `Scene` in the game's `config/SceneConfig.xml` that the game wants active |
| `Start()` / `Stop()` / `Reset()` | Game became active / is being replaced / restart the session without changing the scene |
| `AsControllable()` | The game's `IControllableGame` for the external control API, or `nullptr` (the default) |
| `RegisterEditorTools(GameEditorTools&)` | Editor builds only: where the game adds its editor commands, debug panels and component categories (default: none) |
| `AgentsEditContent()` | Editor builds only: true when a chat's agent is told the task is this game's open content, to be changed through the editor's tools and never its code (default false; `DemoGame` says true; read by `ChooseTerminalAgentHint`, `Widgets/Terminal/CLAUDE.md`) |

`GameManager::GetEditorTools()` holds the active game's tools: cleared before its `Stop()` (and in `Shutdown()`), registered after the next `Start()`. Contract: `.claude/rules/games-editor-tools.md`.

## Control API (`IControllableGame`, `GameControl`)

A program or a model plays a game through `IControllableGame` (`Games/IControllableGame.h`), which the game hands out from `IGame::AsControllable()`. `GameManager::Initialize()` calls `RegisterGameControl()`, which registers the methods below in `CoreManager::GetControlService()` (protocol and threading: `BECore/Control/CLAUDE.md`). They act on the active game, looked up on every call, and every one writes its answer in place with a `JsonWriter`: the reflected structs of `GameControlAnswers.h`, with a game's document as a `JsonPayload` (streamed from `WriteState` / `WriteActions`; the `outcome` and the pushed state as written text). `RegisterGameControl()` also installs a frame end hook that pushes the event `state_changed` (`game`, `version`, `state`) when the state version of the active game moved since the previous frame, whatever moved it; the first frame only records the version (`Control/CLAUDE.md`).

`RegisterGameControl` also registers the control root `game` (`Control/CLAUDE.md`, `ControlRoots`): the active game, resolved on every request to its most derived type, empty when no game is active. It keeps `allowInterning` off, so a client cannot grow the `PoolString` pool through it. A game adds what a client may do beyond the table below by marking a method of its `IGame` `BE_FUNCTION` (`call_method` with the root `game`) and a field `BE_REFLECT_FIELD` (`get_property` / `set_property`); `BagiStress` is the engine's example (`tools/stress/CLAUDE.md`), Mahjong the next user. Parameters, codes and limits: `BECore/Reflection/CLAUDE.md`, "Reflection methods". `GameManager::Initialize()` also registers the binding source `game` (`BECore/Bindings/CLAUDE.md`, "Sources"): the same object, dropped by `Shutdown()`.

| Method | Params | Result |
|--------|--------|--------|
| `list_games` | none | `{"active": name, "games": [{"name", "scene", "controllable"}]}`; `active` is left out when no game is active |
| `switch_game` | `{"name"}` | `{"active"}` (while editing: the selected game, not started) |
| `reset` | the game's options (e.g. a seed) | `{"game", "version"}`; a game that is not controllable gets a plain `IGame::Reset()` and no version |
| `get_state` | none | `{"game", "version", "state"}` |
| `list_actions` | none | `{"game", "version", "actions": [..]}` |
| `perform_action` | the action object itself, one of `actions` | `{"game", "version", "outcome"}` (`version` is the one after the action) |
| `set_state` | the game's state (Chess: `{"fen"}`, in BagiEngine-Chess) | `{"game", "version"}` |
| `run_until` | `{condition, maxFrames?, dt?}`: a state pointer equals a value, the version moved, or an event arrived | `{met, frames, reason?, game?, version?}` and the clock of `step`; the limit is `met: false` (`.claude/rules/control-qa-api.md`) |

`IControllableGame`: `WriteState()` and `WriteActions()` (a JSON array; every element is accepted by `PerformAction` as is; what `get_state`, `list_actions` and the push call), `PerformAction(JsonView action, JsonWriter& outcome)`, `Reset(JsonView options)`, `SetState(JsonView state)` (default: `unsupported`), `WriteReplayStart(JsonWriter&)` (default `{}`), `GetStateVersion()`. Every writing method writes **exactly one value** (`outcome.Null()` for "nothing to say") and returns success, or returns an error and what it wrote is dropped; a `PerformAction` that succeeds without one complete value is an `internal_error`, nothing is recorded or sent. Errors are `std::expected<.., ControlError>`: `GameControlErrors` (codes in `IControllableGame.h`), a bad parameter is `ControlErrors::kInvalidParams`. `Games/GameText.h` gives the text forms (`StateText`, `ActionsText`, ...) to code with no writer or view at hand: the Game panel and tests; they never record.

The engine writes the clock, window, status and every plain answer through reflected structs, and a game writes its state, actions and outcome into the writer it is given. A game that wants the same for its own control methods writes a `BE_CLASS` answer and `call.ReplyObject(answer)`, reading `call.Params()`; `ISeatedGame` answers with reflected structs too (Seats).

Writing the adapter of a game:

- Keep the rules free of JSON: the adapter is a small class next to the game that the `IGame` owns and returns from `AsControllable()`. It may reach a model that lives in a scene component through a provider function, which is also what lets a test drive it without a scene; a model that the game owns itself is handed over by reference (Chess, BagiEngine-Chess).
- `GetStateVersion()` must grow on every change a controller has to see (a new game, every committed action) and never go back; `GameControl` compares it at the end of every frame to publish `state_changed`.
- The parameters of `PerformAction`, `Reset` and `SetState` come from a client. Read the `JsonView` with the checked helpers of `BECore/Control/ControlParams.h` (`GetParamString` decodes an escape, `GetParamInt` refuses a non-integer and a value past `int64_t`, `FindParam` tells absent from wrong); a bad value is an error, not an assert, and a view is valid for the call only. `illegal_action` means the action is well-formed but not legal now.
- The state and the actions are for a model to read: short, self-explanatory names, a board as strings, no internal ids.
- `switch_game` looks the name up among the games; do not intern a client's string into `PoolString`.
- Tests: the engine-level methods are covered with fake games in `tests/BECore/GameControlTest.*` (`FakeControllableGame`, `FakePlainGame`); the adapter of a game is tested in the game's own tests.

## Record and replay

A recording is JSON lines of the accepted `reset`, `perform_action` and `set_state` calls; a game opts in with `IsReplayable()` and `WriteReplayStart()`, and is replayable only when all its randomness comes from the seed and its delayed tasks follow game time. The answers are the reflected structs of `ReplayAnswers.h`. The file format, the methods, the mismatch kinds and the adoption steps: `.claude/rules/games-replay.md`.

## Moving a game to the view interface

A game written against the old DOM interface (`Json`) changes only this: `GetState()` and `GetActions()` go (`WriteState` / `WriteActions` are pure virtual); `PerformAction(JsonView action, JsonWriter& outcome)`, `Reset(JsonView options)` and `SetState(JsonView state)` read with `<BECore/Control/ControlParams.h>` instead of `GetJson*`, and an action writes one value (`outcome.Null()` when there is nothing to say); `GetReplayStart()` is `WriteReplayStart(JsonWriter&)`; a game's own control methods read `call.Params()`. A seated game moves the same way (`ChooseComputerAction(seat, JsonWriter&)` writes one object and returns true); its tests drive the calls with a text (`tests/Common/JsonDoc.h`, `<Games/GameText.h>`, `EXPECT_REPLAY_FINAL_STATE(game, path, expectedStateJson)`).

## Seats (`ISeatedGame`)

For a turn-based game with several people and hidden information (cards, tile racks) that a server runs for clients in rooms. `Games/ISeatedGame.h` is the contract, `Games/SeatedGameRegistry.h` how a server creates a game by name. Not a `BE_CLASS` and no scene: the server owns the game object, every client is a seat.

How it differs from `IControllableGame`:

| `IControllableGame` | `ISeatedGame` |
|---------------------|---------------|
| one controller sees and does everything, in the process of the game | every call names a **seat**; the game checks the seat (`invalid_seat`) and whose turn it is (`not_your_turn`) |
| `WriteState()` is the whole state | `GetSeatView(seat)` is what that seat may see, a `UniquePtr<SeatedView>`; **free of hidden information** of the other seats, field by field (a count of the cards of the others is fine, the cards are not) |
| `WriteActions()` | `GetSeatActions(seat)`: what the seat may send now, a `UniquePtr<SeatedActions>`, empty when it cannot act; not empty starts a room's turn limit |
| `PerformAction()`, `Reset()` (a view and a writer) | `PerformSeatAction(seat, JsonView action)` (answers a `UniquePtr<SeatedOutcome>`), `Start(seed, JsonView options)`: the seed makes the deal reproducible; a view is valid for the call, copy what is kept |
| nothing for a computer | `ChooseComputerAction(seat, JsonWriter& action)`: writes the action a computer plays for an empty or abandoned seat, or once for a person out of time, whose seat stays theirs (exactly one object, true; false: the seat cannot act, nothing counts). The room tapes that text and hands the view to `PerformSeatAction` like a person's, and that one way in is why a computer cannot do what a seat may not; a game that returns true with no complete object is logged and its seat skipped |

Rules of the adapter:

- The seat number, `options` and `action` come from a client: untrusted. Read them with `GetParamString` / `GetParamInt` / `FindParam` of `BECore/Control/ControlParams.h` (an absent key, a wrong type or an integer past `int64_t` reads as nothing), range-check numbers as `int64_t` before narrowing, answer `invalid_params` for a malformed value, `illegal_action` (`GameControlErrors`) for a well-formed move the rules refuse, `not_your_turn` and `invalid_seat` (`SeatedGameErrors`) as above. An error changes nothing.
- **The answers are the game's own `BE_CLASS` structs** derived from the bases of `Games/SeatedAnswers.h` (`SeatedView`, `SeatedAction`, `SeatedOutcome`; reflected there, no field), returned as `UniquePtr<Base>` with `MakeUnique`. The room writes the base pointer through the virtual generated `WriteJson` (no game type in `Rooms`); a derived struct writes its keys merged with the base's, sorted. Fields are plain `Vector` / `String`, never the arena types: the answer crosses calls, from the game to the hub. The wire `actions` is an array and a reflected struct writes an object, so a game returns a `SeatedActionList<TAction>` (a `Vector<TAction>`, `TAction` derived from `SeatedAction`), which writes `[]` for no action.
- The elements of `actions` are what a client sends back: once written as JSON, each is accepted as is by `PerformSeatAction`, and its keys are the ones that function reads with the checked helpers. The seat rule holds per field of the view: write the test per field, not only a text search for hidden ids.
- `GetStateVersion()` grows with every committed action and with `Start()` and never goes back; the server compares `action.version` with it to refuse a stale action. An applied action restarts its seat's turn limit, so it has to be progress.
- The outcome of `PerformSeatAction` may be sent to every seat: public information only. The `message` of an error goes back to the one client that sent the action, but keep it free of hidden information too (it may quote what the client itself sent, never what the other seats hold).
- **Records** (`Games/SeatedRecords.h`, `.claude/rules/rooms-records.md`). A game that keeps something about its players between matches writes `ISeatedGame::WriteMatchResult` (for the rule only) and registers a `SeatedRecordRule` with its factory; a game without a rule keeps nothing. The rule turns the facts of a match and the old records into the new ones; it runs on the storage's thread, so it is pure.
- The module that runs rooms of seated games is `Rooms` (`src/Modules/Rooms/CLAUDE.md`: protocol, room logic, hub).
- `SeatedGameRegistry` is a plain class that the caller owns and fills (no singleton, no static initializer); names are looked up in a `HashMap` of `String` and never interned into `PoolString`, because they come from a client. `SeatedGameInfo::publicOptions` names the keys of `create_room`'s options every member may see in the lobby before the start (booleans and integers only; the rest stays the game's). `listsStartedRooms` (default false) makes `list_rooms` also list the game's started public rooms that still have a free seat (nobody can join them: `game_started`); a finished room is never listed.
- Tests: `tests/BECore/Rooms/` (`FakeSeatedGame` is a four-seat card game with hidden hands (the `DemoCardGame` of `RoomServer`), `LeakyFakeSeatedGame` its negative control, `ExpectNoLeak` the check that a text does not name a hidden card; `SeatedGameTest.cpp`); the scenario tests over the whole hub are `RoomsScenarioTest.cpp`.

## A content root

A game whose content is many documents of a few types (`assets/content/gems/ruby.asset.xml`) registers a **content root** instead of a `CookableConfig` per file (`CookableConfig` stays for a file in `config/`): a namespace-scope `CookableContentRoot` in a `.cpp` of its module, beside the types, with the mount, the folder and the folder-to-type map (`ContentRootFolderOf<T>("gems")`). A document is `<asset><sim><Type .../></sim></asset>`: the folder gives the type, the path below it without the suffix is the id. One registration drives:

- `--cook` writes the document to `layer<k>/<mount>/...asset.bin` and `--cook-verify` reads it back against the XML; a release ships `layer<k>/<mount>` in the place of the folder.
- The loader's two calls, `ListContentRootDocuments` and `OpenContentRootDocument`, read XML in a dev tree and the stamped `.bin` in a cooked one, with no code of the game for the choice; `OpenContentXml` is the pure-text read for a game that reads a document it holds in memory.
- The Config Editor lists the documents and edits their object as typed fields, saving the changed fields only.

The rules and the findings: `BECore/Cook/CLAUDE.md`, "Registering a content root".

## GameManager

`Singleton<GameManager>`, driven by `Application`: `Initialize()` runs in `Application::Initialize()`, `Shutdown()` on exit.

- **Selected and active.** `GetSelected()` is the game the program is on, `GetActive()` the one that runs. They differ only while the scenes are edited (the manager is the `IPlayHost` of the `PlaySession`, `BECore/Edit/CLAUDE.md`, "Play session"): the selected game's scene is the active one, but its `Start()` has not run, it has no editor tools and no game is active. So a component writes a field the scene file holds only while its game is active, or a save keeps it.
- `Initialize()` creates one instance of every registered `IGame`, reads an optional `GamesConfig.xml` (`<defaultGame name="Chess"/>`) through the reflected `GamesConfig` (`Games/GamesConfig.h`; errors of the file are logged as `Config 'GamesConfig': ...`) and selects the default, or the first registered game when none is configured; then a Play asked for at start-up begins. A game executable has exactly one registered game, so no `GamesConfig.xml` is needed.
- `SwitchTo(name)`: `Stop()` on the old game → `SceneManager::SetActiveScene(GetSceneName())` → `Start()` on the new one; while editing only the selection and the scene change. Unknown or already-selected names are a no-op.
- The end of a Play stops the game and ends its recording.
- `ResetActive()` calls `IGame::Reset()`; `GetAll()` lists the games.

## Adding a game

A game is a repository of its own with the engine as the git submodule `engine/`; model it on BagiEngine-Chess (`CMakePresets.json` that includes the engine's). The repository around a game (the git identity of the commits, the submodule, the per-PC branches, the linked skills, the rules files, the todo area) is set up by [NEW_GAME.md](../../../NEW_GAME.md) in the engine root (each PC works on its branch `<user>/<pc>` in the engine and the game; `main` is where the PCs meet, moved by the owner's `/sync`):

```
<repo>/
├── CMakeLists.txt   # be_add_module + be_add_game_reflection + be_add_game_executable + be_add_game_tests
├── CLAUDE.md
├── src/<Name>/      # Game/ (plain C++ rules), Components/ (scene glue), <Name>Game.{h,cpp}
├── config/          # ApplicationConfig.xml (mode="Game"), SceneConfig.xml with the game's scene(s), TextureLibrary.xml, ...
├── assets/
└── tests/           # gtest sources, built as <Name>Tests
```

1. `CMakeLists.txt`: start with the standalone block (`if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR) ... include(engine/cmake/BagiEngine.cmake)`), then `be_add_module(<Name> LINK BECoreModule EventsModule GamesModule SDLModule)`, `be_add_game_reflection(<Name>Module)`, `be_add_game_executable(Bagi<Name> GAME_ROOT ${CMAKE_CURRENT_SOURCE_DIR} MODULES <Name>Module)` and, under `ENGINE_BUILD_TESTS`, `be_add_game_tests(<Name>Tests SOURCES ... LINK <Name>Module)`. The functions are documented in `cmake/BagiEngine.cmake`.
2. Derive `IGame` with `BE_CLASS(<Name>Game)`, include `<Generated/<Name>Game.gen.hpp>` in the `.cpp`. The game's reflection needs no entry in `reflection_targets.json` (that file lists engine directories only): `be_add_game_reflection` scans the game's own `src/` and treats the engine's reflected headers as reference.
3. Put a `Scene` with the name returned by `GetSceneName()` into `config/SceneConfig.xml`. It replaces the engine's `SceneConfig.xml`, so it must contain every scene the game uses.
4. Copy the engine's `config/ApplicationConfig.xml` into the game's `config/` and set `mode="Game"`: the executable then starts without the editor (see "Run mode" in `BECore/CLAUDE.md`). Without the file the game starts in Editor mode. The game's file replaces the engine's, so it keeps `type`, `renderer` and `path`.
5. Re-run `cmake --preset ...`.

The engine must stay free of game names: no engine code, CMake or config refers to a concrete game.

## Gotchas

- Scene and input events are global (see `BECore/Scene/CLAUDE.md`): a game's components subscribe with `SubscribeInScene`, so they react only while their scene is active. A component that reads the game's shared model must still check that the game is the active one. A game that keeps its model in the `IGame` (Chess does) does it with `GameManager::GetInstance().GetActive()->Cast<TheGame>()`.
- `IGame` has no per-frame hook: per-frame work belongs in a component on the game's scene.
- In Game mode there is no ImGui context. A game component must not call `ImGui::` without checking `ImGui::GetCurrentContext()`. A game's HUD and menus are UI canvases of the engine (`BECore/UI/CLAUDE.md`): they draw in both run modes, take input through `UIInput` and emit `InputEvents::ActionEvent`s that a component of the game answers with `SubscribeInScene`.
- A game can open on a menu scene: `GetSceneName()` is the scene the game wants active when it starts, and a button of the menu switches scenes through `CoreManager::GetSceneManager().SetActiveScene()` (a component of the menu scene).
