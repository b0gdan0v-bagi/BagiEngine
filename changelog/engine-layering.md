# Engine layering: BECore includes SDL, SDL includes the application, editor-only API in runtime scene classes, start failures without a log line

- Version: 0.45.0
- Entry: engine-layering
- Date: 2026-12-09
- Bump: minor

## Added
- `RegisterComponentInspector` takes the serialized names of the fields a custom inspector draws (`ownedFields`, static storage); the generic inspector then draws every other reflected field under it, so a new `BE_REFLECT_FIELD` of such a component shows by itself. The engine's sprite renderer, clickable and random-color inspectors use it. Adapt: nothing; a game's inspector registered without a list still replaces the whole component.
- The ctest `BagiStressStartFailureSmoke`: a start that fails (a taken control port) exits non-zero after its cleanup. Adapt: nothing.

## Changed
- The SDL event types live in `<Events/SDLEvents.h>` (same namespace and types); `<CoreSDL/SDLEvents.h>` forwards to it for one merge. Adapt: include `<Events/SDLEvents.h>`.
- `ActionsLibrary` is no singleton: the one list is `CoreManager::GetActionsLibrary()`; `ActionsLibrary::GetInstance()` is deprecated for one merge. Adapt: call `CoreManager::GetActionsLibrary()`.
- A failed `Application::Initialize()` shuts down what it started and says why in the log, even before the logger is up. Adapt: do not call `Finish()` after a failed `Initialize()`.
- `windowFlags` parts are trimmed and an unknown one is a warning in the log; a window config without `<window>` logs an error; a failed rename of an unreadable editor JSON file to `.bad` makes the save fail and keeps the old file. Adapt: nothing.
- The comments of `AudioSourceComponent` say what `Play()` does (another voice, the earlier one keeps playing); the behaviour is the same. Adapt: nothing.

## Breaking
- BECore's public include path no longer holds the SDL module's headers, and the SDL module no longer includes `<Application/...>`. Adapt: a target that includes `<CoreSDL/...>` links the SDL module.
- The editor renames a node, and writes a `PoolString` field, only on Enter or when the field is left after an edit, after `HierarchyModel::ValidateName`; one committed edit is one undo step. The inspector's Name field commits through the command `sceneEditor.renameNode`. Adapt: a game with its own `config/panels/SceneInspectorPanel.xml` adds `commitCommand="sceneEditor.renameNode"` to the name input; a caller of `DrawPickedNameField` passes the value's address as the new second argument.
- The sprite renderer's `fit`, `blend`, `flipX`, `flipY` and the clickable's `shape`, `blocksInput` are labelled by their field names in the inspector. Adapt: a test or QA script that finds them by the old labels uses the new ones.
