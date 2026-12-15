---
paths:
  - "src/Modules/BECore/Control/**/*"
  - "src/Modules/BECore/Widgets/**/*"
  - "src/Widgets/**/*"
  - "tools/control/**/*"
---

# `editor_state`: the unsaved changes of the editor panels

`RegisterEditorStateControl` (`BECore/Widgets/EditorStateControl.h`, registered by `CoreManager`) answers

```json
{"anyDirty": false, "documents": [{"id": "scene:Main", "kind": "scene", "name": "Main", "dirty": false, "path": "config/SceneConfig.xml", "file": "/abs/config/SceneConfig.xml"}]}
```

sorted by `id`. It is a method of its own and not a field of `status`: `status` is built in BECore and knows no widget. In the Game run mode (`status.runMode`) it fails with `not_editor`; the Editor mode with no panel open and no unsaved `doc_*` document answers an empty list.

- **Documents.** A panel registers a source with `CoreManager::GetEditorDocuments().Add(...)` and keeps the returned handle as a member, so the source ends with the widget (a mode switch destroys the panels). A source reports the panel's own flags, not drawn state: a closed panel keeps reporting. Two sources with the same `id` give one row (the earlier source wins). Main thread only.
- **`kind`** is `scene` (the active scene, `SceneConfig`; `id` `scene:<name>`), `nodeFile` (one per node file the pending UI rect edits would patch, `UINodeFileSession`, or a `doc_*` document with unsaved edits, `control-document-api.md`, which needs no panel; always dirty), `config` (from `ConfigEditorPanelModel`, `config:<name>`: the selected config of the Config Editor, and every other config with unsaved edits, whether a `doc_open` holds it (`control-document-api.md`), the window of its asset shows it or a closed window left it; dirty = unsaved edits), `library` (the Sprite Library, from `SpriteLibraryPanelModel`, `library:sprites`), `uiDocument` (a `.ui.xml` screen a `doc_*` document holds with unsaved edits, `uiDocument:<virtual path>`; needs no panel), `material` (a `.material.xml` file a `doc_*` document holds with unsaved edits, `material:<virtual path>`; needs no panel). `dirty` is the flag the panel's own Save button uses; the scene's follows the scene edit history (`src/Modules/BECore/Edit/CLAUDE.md`), so an undo back to the saved state clears it, one made over the API (`undo`, `control-scene-api.md`) too, and a write of the API (`scene_set` included) sets it, also while an open edit group (`control-scene-api.md`, "Edit groups") holds it. A config's is by content, so an undo back to the saved values clears it too (a client's `undo {document}` of any document moves its `dirty` the same way) (a save that failed keeps it set until one succeeds). The Field Help panel adds a `config` row per help file with unsaved changes (`config:FieldHelpConfig`, `config:GameFieldHelpConfig`, from `FieldHelpPanelModel`; none while clean, and for a game file not yet made `path` and `file` name the one a save makes). The String Table panel adds `config:UIStrings` while it has unsaved edits (`StringTablePanelModel`), and its Save is refused while another source lists that file as dirty and does not rewrite the references in a file listed here as dirty.
- **`path` against `file`.** `path` is the virtual path (`config/SceneConfig.xml`); `file` is the real absolute file a save writes: `FileSystem::WriteTarget` of the resolved file, so even before the first save it is the overlay's file with `--content-overlay=<dir>`, the project's with `--project=<dir>`, and the checkout's otherwise.
- **`--content-overlay`** (`FileSystem/CLAUDE.md`, "Content overlay"; `control-startup.md`) makes every write of these panels go into a copy. QA starts the editor with it, so a session that saves never changes a tracked content file, and compares `file` with the checkout's.

## `asset_open`, `asset_inspectors`: the asset inspector windows

Registered by `AssetInspectorWidget` (`src/Widgets/AssetInspector/AssetInspectorControl.{h,cpp}`) for as long as it lives, so in the Game run mode, and in an editor whose `WidgetsConfig.xml` has no such widget, both are `unknown_method`. The windows: that folder's `CLAUDE.md`.

- **`asset_open {path}`** to `{inspector, kind, path, window}`: opens the window of the asset, or raises the open one, by the call a double click in the Asset Browser makes. `kind` is the `AssetKind` name, `inspector` the id of the type that took the file (empty: the common part alone), `window` the full ImGui window name (`imgui_find {window}` finds it and what it holds). A scene file gets no window: the Scene Editor is shown, `window` is `Scene Editor` and `inspector` is empty. The window is drawn from the next frame on.
- **Errors:** `invalid_params` for a missing `path` or one that is no string; `asset_not_found`, with a sentence, for a text that is exactly neither a path the Asset Browser lists nor that of an open window whose file is gone.
- **`asset_inspectors {}`** to `{inspectors: [{dirty, inspector, kind, path, window}]}`, the open windows sorted by `path`; `dirty` is true while the window's inspector has unsaved edits. A read: described as quiet.

## `editor_selection`: what the person has selected

Registered by `SceneEditorWidget` (`src/Widgets/SceneEditor/EditorSelectionControl.{h,cpp}`) for as long as it lives, so in the Game run mode, and in an editor whose `WidgetsConfig.xml` has no Scene Editor, it is `unknown_method` (like `asset_open`). A read, described as quiet; the same read (`ISceneEditorHost::ReadSelection`) feeds the Chat panel's Attach selection.

- **`editor_selection {}`** to `{count, nodes: [{components, id, name, path?}], primary?, scene, truncated, uiElement?}`. `nodes` are in selection order, the primary last, at most `kMaxReadSelectedNodes` (32; over it the last ones, so the primary stays, and `truncated` is true); `count` is every selected node. `path` is the one `scene_tree` lists (`control-scene-api.md`, "Node paths"), absent for a node no path names (the scene root, a node past the limits of a path: its `id` is all there is); `primary` is the primary's path, absent without one. `uiElement` is `{name, node}` of the canvas element selected in "UI elements", on the primary node, absent when none.
- **Nothing selected is no error:** with no host, no active scene, a selection of another scene or in remote mode (`RemoteSessionRegistry::GetRemote()`: the local selection is dropped) the answer is `count: 0` and `nodes: []`; `scene` is empty without an active scene or in remote mode. The selection is pruned against the active scene at the call, so a node a control call just removed is not listed.

## `editor_context`: what the Todo tab would attach

Registered by `TodoPanelModel` (`src/Widgets/Todo/TodoContextControl.{h,cpp}`) for as long as it lives, so in the Game run mode, and in an editor whose `WidgetsConfig.xml` has no Todo panel, it is `unknown_method`; the panel need not be open, and no sign-in is needed. A read of local state, described as quiet, no parameters.

- **`editor_context {}`** to the object `BuildTodoContext` writes (`src/Widgets/Todo/CLAUDE.md`, "The context"): `{asset?, branch?, commit?, game?, log?: [..], node?, scene?, screenshot?}`, sorted keys, a key with no value left out, within the same caps. It is the file `todo.py add --context-file` takes, so an agent writes the answer to a file as it is. The form and the method read one `TodoContextSource`, so they cannot differ; the selection and the branch are read at the call. Nothing selected or no Scene Editor is no error: the keys are absent. No token or picture is in it, only the capture's path.
- **MCP:** the editor's own server lists it as the tool of the same name (`assets/mcp/editor.json`, `APP_TOOLS` of `tools/agentchat/`); the remote gateway does not (the log and the path are this machine's).

## `viewport_screenshot`: the Viewport's picture

Registered by `ViewportWidget` (`src/Widgets/Viewport/ViewportControl.{h,cpp}`) for as long as it lives: `unknown_method` in the Game run mode and in an editor with no Viewport. **Not `screenshot`**: that is the whole window (`not_screen_view` of `scene_pick` is about the same difference); this is the render target the scene pass draws into, so it holds what the game draws and none of the editor's drawing over it (no gizmos, no outlines, no physics debug draw), and it works in a windowed editor on every backend that can read a target back and in the headless one.

- **`viewport_screenshot {maxSize?}`** to `{width, height, png_base64}` as `screenshot` answers (`maxSize` 16..4096, default 1024, never scaled up), the target as the next scene pass leaves it, opaque (the alpha a target collects from blending is dropped, as in the hotkey's file). A deferred call: it waits for the end of the frame whose pass took the request, which is the frame being run or, between frames or on the manual clock, the next one.
- **One capture waits at a time**, the hotkey's `viewport.capture` (which saves a file) or a call's, in the widget's `ViewportCaptureSlot`; no `Update` ends with a request still held.
- **Errors:** `invalid_params` (`maxSize`); `viewport_not_shown` (the message says why: closed, showing an attached program, collapsed or off the screen; no toast); `capture_failed` (the renderer's own text, or a frame that took no pass); `capture_busy` while another capture waits.
