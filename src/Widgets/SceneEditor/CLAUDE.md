# Scene Editor: the component inspector

The rest of the Scene Editor (selection, hierarchy, dialogs, Save, the viewport): `.claude/rules/widgets-module.md`, "Scene Editor Conventions".

## Component cards

`DrawComponentCard` (`ComponentCard.h`) draws one component of the inspected node: the frame, the header with the category stripe, the class icon and name, the touch flash, the enabled checkbox and the "..." menu, and the body `SceneEditorWidget` gives it (the "UI elements" section of a canvas, then `RenderComponentInspector`).

- The checkbox (a component that `CanBeDisabled()`) writes the saved flag through `SetEnabled`, not through the inspector, which skips the hidden field; so "Reset" leaves it and "Copy" holds it. A click calls `OnPropertyWritten("enabled")` and drops that mark. The header text of a disabled component is dimmed.
- The card changes no node: "Remove" and "Apply to prefab" are answers, which the widget acts on after the loop over the components. "Apply to prefab" (`##card_apply_prefab`) is in the menu of a component of a paired instance (`PrefabOverridesInspector::OffersApply`), enabled while the edit journal names an item of it that its row could apply (`ComponentApplyOffer`).
- "Reset" is `ComponentDefaults::ResetAll`; it drops every mark of the component and never touches a canvas's elements.
- "Copy" puts the `<component>` element of a scene file on the engine's clipboard (`AppendComponentElement` with `skipDefaults`, the writer Save uses). There is no paste.
- The header's item label is `<glyph> <type name>##card`, the checkbox's ends with `##card_enabled`, the menu button's with `##card_menu`: `tools/qa/bagi_qa_editor.py` finds a card and its controls by them.

## Undo and redo

What the inspector edits is a step of `CoreManager::GetSceneEditHistory()` (`src/Modules/BECore/Edit/CLAUDE.md`), recorded through `SceneEditorEdits`.

- **A card is captured ahead of its draw and committed when it answers `changed`**, each card with a capture of its own that is kept from frame to frame, so a settled frame allocates nothing. "Remove" goes through the history; the name and the layer through `RenameNode` and `SetNodeLayer`. The root takes neither of those two: no file holds them.
- **A gesture is one step.** Changes with one merge target (the node and the component, or the node and the property) join the open step until the widget's `Update` finds the gesture over (`EditGesture`, `src/Modules/BECore/Edit/CLAUDE.md`, "Gestures").
- **A custom inspector gets undo for free** for whatever it writes into reflected fields, the "UI elements" rect included (a field of the canvas's elements). State outside reflected fields is not seen: it is neither a step nor a mark of an unsaved scene. An element a card adds or removes only marks the scene unsaved.
- **A drag in the viewport** (a node gizmo, a canvas element, a collider handle) is one step too: the widget answers the drag's events (`Widgets/Viewport/ViewportEvents.h`) with a capture for each kind of drag, begun ahead of the first write, so the drag needs no merge target.
- A capture holds its component and the elements of a canvas, so the widget releases them with the selection, the scene and the drawn panel.
- **A control client's structural edit** (`scene_add_node` and the like, `.claude/rules/control-scene-api.md`) is a step too, so `edit.undo` takes it back and the unsaved mark needs no event. After it comes `SceneEvents::SceneStructureEditedEvent`: **whoever keeps a pointer into the tree checks or drops it in that handler**, not at its next frame, where a node made meanwhile may have the dead one's address. The widget keeps the nodes that are left selected, drops the rename, the pending edit, the UI element and the card captures, and announces the selection and the element from the handler (also while the window is closed); a gizmo drag that lost a node and a dialog that lost its target end there as well.
- **A control client's `doc_set`** of the scene is a step as well, with no event: the cards read the live values (`.claude/rules/control-document-api.md`).
- **The History panel** (`Widgets/EditorLayout/CLAUDE.md`, "Undo targets") jumps among the scene's steps through the history alone; what is selected after a jump comes from `SceneEditorWidget`'s answer to `SceneEditAppliedEvent`, as after an undo.

## Scenes panel

`ScenesPanelModel` (no ImGui; asset `ScenesPanel.xml`) lists, makes and opens scenes; commands, question and guards are in its header.

- **A switch is `SceneManager::SetActiveScene` and nothing more.** The widget follows in its next `Update`, also with its window closed: it drops the selection and the card captures, announces the empty selection and the history binds to the new scene. The unsaved mark would follow to the new scene (`SceneEditHistory::Bind`), so the model never switches an unsaved scene: it asks, and the answer saves or reloads.
- **Discard is a real discard** (`ReloadSceneFromConfig`, a Stop's restore of one scene). When the file cannot give the scene back nothing changes.
- **New saves at once** through `ISceneEditorHost::SaveActiveScene()` (the Save button's path, answering whether the file was written); a failed save takes the scene out again. The scene to switch to is kept by name, never by pointer.

## New Node File

`sceneEditor.newNodeFile` and `sceneEditor.addNodeFile` run `Scene/NodeFileEdit/CLAUDE.md`'s code. A refusal (remote mode, a play session, no scene or selection, a node the check refuses, a bad or taken ref) is one toast and a `LOG_WARNING` of the same sentence, no change; the dialog shows it as a line with OK off. The replacement drops every kept pointer (`SelectReplacement`) and selects the instance.

## Typed names

A name typed in the editor is applied when it is committed (Enter, or the field is left), never per key, so the pool takes no prefixes and a commit is one undo step: the inspector's Name field (the `commitCommand` of its `PanelInput`) and every `PoolString` text field of the generic visitor and of a drawer's name field (`InputCommittedText`, `Widgets/ImGuiTextInput.h`). `String` fields stay live. The hierarchy rename, the Name field and the Add Node dialog take what `HierarchyModel::ValidateName` takes. A Save while a name is still typed writes the old one.

- **What is typed belongs to the node it was typed for** and is dropped by another selection. The cards keep their ids from node to node, so a draft is tied to the value's address; the inspector bar is drawn under the node's ImGui id.
- **A commit ends its undo step** (`GetTextCommitCount`): after Tab, or a press on a field above, another item is held by then.

## Play and Stop

A Stop of the play session makes every node of the loaded scenes anew (`src/Modules/BECore/Edit/CLAUDE.md`, "Play session"), while the `Scene` objects stay, so no panel notices by comparing scenes.

- **Whoever keeps a pointer to a node, a component or a canvas element drops it at `ScenesWillRestoreEvent`**, also while its window is closed, and also a pointer it only compares (a new node may take its address). The widget announces an empty selection and element there, so the panels that follow the selection let go too; the Add dialogs close.
- **The selection** of the moment of the Play (`ScenesCapturedEvent`) is selected again at `ScenesRestoredEvent` by runtime id; a widget made during the Play takes the one it has at the Stop. A node the game made is gone; the selected canvas element is not brought back.
- **The node files:** the rects waiting for a Save are noted again from the restored history, as after an undo.
- **Save** is refused while the session blocks it (`IsSaveBlocked`): the Save button is disabled, and `scene.save` (Ctrl+S) writes neither the scene nor a node file and says to Stop first. The inspector stays editable; what it changes is gone at the Stop.

## Defaults

`ComponentDefaults` (`ComponentDefaults.h`) says what differs from a fresh component and restores it field by field; the contract is in the header. It is a member of `SceneEditorWidget`, so the prototypes die with the widget. Only top-level fields are compared: a change inside a struct or a list marks the whole field, and a reset replaces it whole. A reset runs `OnPropertyWritten` and nothing else, so a component that derives one field from another does it there.

## Marks and reset arrows

`RenderComponentInspector` with a `ComponentBaseline` (`ComponentBaseline.h`: `ComponentDefaults`, or the node file as `PrefabOverridesInspector`) marks each differing top-level field (`DrawDefaultMark`): a bar and the reset arrow stand in the indent left of the field and take no room, so a field that does not differ draws exactly as without a baseline and no field id moves. The colour of the bar and the arrow's tooltip say which baseline it is.

- A `readonly` field and a disabled scope (a locked node) have the bar and no arrow. A field whose visitor draws nothing has neither; the card's "Reset" still covers it.
- A custom inspector cannot mark its own controls, so the card lists one line per differing field of its own above it; a game's inspector gets the arrows with no code.
- A click is applied after the inspector has run and removes that field's touch mark only.

## Prefab overrides

For a node at or below an instance of a node file the component list starts with the section "Prefab overrides" (`PrefabOverridesInspector` over `InstanceOverrides`, `src/Modules/BECore/Edit/CLAUDE.md`, "What an instance overrides"): the node file, a row with a Revert button and an Apply button per item of the node and below, "Revert all", "Apply all" and "Undo last apply". A node under no instance and a generated one have none.

- **Marks.** A component the node file has is compared with the prefab in place of its defaults, on a paired node only: the mark then means "differs from the node file", whatever the default is. An added component keeps the default marks; the card's "Reset" menu item means the defaults everywhere. A component listed as a whole, a canvas's `elements` and hidden fields have no field mark; their way back is the section.
- **A reset arrow of a prefab field reverts its item** as the row would, not through the card's capture: a draw may show the prefab's value over another authored one, which only the revert takes back.
- **Applied after the cards.** A click is noted while the frame draws and applied after the last card, since a revert may remove what is being drawn. After one that changes the tree the widget lets go of what it keeps of it, selects again by runtime id what is left and announces the selection.
- **Apply to prefab** writes what a person edited into the node file (`InstanceOverrides::ApplyToPrefab`, "What an instance overrides"), of every kind of item: a field, a component, a child, a canvas element. Three scopes, a row's `##apply_override<i>`, the card's menu item and "Apply all" (`##apply_all_overrides`, the node and below), all take only the items the edit journal names, so what a component writes in code each frame (Chess's piece position) never leaks into a prefab by one click; each is disabled when nothing of its scope is named (a row's tooltip then says "written by code, not edited"), and a row the Apply would refuse says why. The card's item is offered on every card of the node, also of a component the file lacks (its insertion is what it applies). The result is no scene step: the files change and `NodeFileSync` makes the instances follow, so the widget treats it as a change of the tree. The widget's `SetNodeFileTargets` replaces the program's `ContentDocuments` and `NodeFileSync` for a test.
- **Undo last apply** (`##undo_apply_override`, next to "Apply all", also with no overrides) takes the last apply back (`UndoApplyToPrefab`: the node files return, the instances are made again with the overrides they had, the journal keys come back). It is a button and no Ctrl+Z: the apply is no scene step. The inspector keeps the last 8 records of the editor session and drops those of another scene; a refused undo (the node file changed since) toasts why and drops the record. The widget treats it as it treats an apply.
- **Only while the scenes are edited:** during a Play the objects hold what the game does with them, so there is no section and the marks are the defaults'. A locked node's section is disabled; the remote inspector has none.
- A settled frame allocates nothing: the texts of the rows are made when the list is.

## Field tooltips

Hovering a top-level field of a component (its control or its name) shows one tooltip composed by `FieldTooltips` (`FieldTooltips.h`): the description `FieldHelp` answers (the two help files and their precedence: `src/Modules/BECore/Config/CLAUDE.md`, "Field help"), the type in words, the range, and the default for every field `ComponentDefaults` compares, whether it differs or not. It stands in place of the field's `tooltip` attribute, whose text is the description when no file has one. Nested fields keep their attribute tooltips: the table is keyed by component class and field.

- `SceneEditorWidget` owns the table and reads it again on a `ConfigChangedEvent` of either help file and on a `FieldHelpSavedEvent`.
- `RenderComponentInspector` shows them only when it gets the `FieldTooltips`. A custom inspector calls `ShowFieldHelp(field)` after each control it draws itself; the call answers for the component being inspected.
- A text is composed once per field and table version, so a settled frame allocates nothing.

## Field Help panel

The asset `FieldHelpPanel` (hidden until `view.fieldHelp`) over `FieldHelpPanelModel` shows the fields of a component class and edits their descriptions; the rules of an edit and the commands are in the model's header.

- The model has a `FieldHelp` and a `ComponentDefaults` of its own, so what is typed reaches no tooltip before Save.
- Save writes only the files that differ from what was read, then emits `FieldHelpSavedEvent`: a game file it has just made is no config of `ConfigManager`, so no `ConfigChangedEvent` would tell.
- `editor_state` has a `config` row per unsaved help file. Its id is the Config Editor's for the same config and the earlier source wins, which is why the panel's line precedes `ConfigEditorPanel` in `WidgetsConfig.xml` (a game's own file too).

## The transform and the rect

`InspectorNumbers.h` (no ImGui) says which numbers stand in place of the stored fields: a `RectComponent`'s size and pivot, and for a `TransformComponent` the position, the turn in degrees and the scale, of 2D or of 3D. The 3D view is for a node with a spatial component (`IComponent::IsSpatial()`) and for a transform with a depth, a depth scale or a turn off the Z axis; its angles are Euler angles (`Math/Quat.h`), the file keeps the quaternion.

- The numbers are read and written through the component's accessors and drawn by the generic visitor as the fields they stand for (the three angles together as `rotation`), so touch marks, default marks, reset, help and undo work on the stored fields. The mark of a field no number stands for has a line of its own.
- A write of the generic visitor goes past the setters, so after one on a component whose `IComponent::WantsInspectorWrites()` is true (the transform and the rect, which cache a place) the inspector calls `OnPropertyWritten({})`.
- A transform shown in 3D stays so while an item is held, or a drag back to `z` 0 would change the view under the pointer.
- Written angles are shown as written while the stored quaternion is the one they made (a pitch past 90 degrees would otherwise jump), and an angle written as it is shown writes nothing.

## Numbers

A number of the generic inspector and of the sprite's source rect is drawn by `DrawNumber` (`NumberField.h`), which another custom inspector may call; the UI element section (`UIRectInspector`) draws its own fields. The decisions are in `FieldPresentation`, which needs no ImGui.

- A press on the name and a horizontal drag change the number: the value at the press plus the whole drag times the presentation's speed, through `Constrain`, so nothing drifts and a value clamped at an end comes back with the pointer. A click that never moved is no edit. A 64-bit integer is dragged in whole numbers (`ConstrainValue`, `DraggedValue`), never through `double`.
- A drag is an edit like any other (a step of the history, and the touch mark goes); a disabled field does not drag.
- The name is an item of its own, `<name>##label_<id>`, over the text and without room in the layout. The field keeps `##<id>`, which the QA helpers match, so the name's label never holds it.
- A field named exactly `x`, `y` or `z`, at any depth (a transform, a `Vec2`, a `Rect`), has its frame mixed with the axis colour of the palette.

## Custom inspectors

A custom inspector should name the fields it draws (`RegisterComponentInspector`, `ComponentInspectors.h`): the generic visitor then draws every other reflected field under it, so a new field of the component shows by itself. One registered with no names stands for the whole component, and a new field is not shown until it draws it.

## Field drawers

A field of the generic inspector may be drawn by a drawer registered for its type or named by its `drawer` attribute (`src/Widgets/FieldDrawers/CLAUDE.md`).

## The sprite renderer's pickers

Its custom inspector draws the sprite, the texture and the source rect; the other fields are the generic ones. Its sprite and its texture are the shared pickers (`src/Widgets/FieldDrawers/CLAUDE.md`, "Pickers"), each with the value as read-only text: `ReloadTexture` loads at every change of the value, so a typed name would load at every key. The texture also takes a drop; its picker and the drop are off while a sprite id gives the texture.

## Selection history

`SelectionHistory` (`SelectionHistory.h`, no ImGui) keeps the primary selections of the active scene by runtime id; the contract is in the header. `SceneEditorWidget` records the primary node once per drawn frame and clears the history when the scene is replaced.

- A step (`sceneEditor.selectionBack`, `sceneEditor.selectionForward`) finds the node with `FindNodeByRuntimeId`, makes it the whole selection, reveals it and brings the window to the front like a select request. It is not a new selection, so what is ahead stays.
- The chords are ordinary rows; while a text field has the keyboard ImGui keeps the arrows for it, so the widget needs no guard (`SelectionChordTest`).

## Reading the selection

`ISceneEditorHost::ReadSelection()` returns the selection as copies (`SceneSelectionRead`: the scene name, the nodes in selection order with id, name, `scene_tree` path and component types, the primary last, and the selected canvas element), pruned against the active scene at the call and empty in remote mode. It is a read and not `SceneSelectionChangedEvent` because that event's pointers are valid for the frame of the event, and a caller that asks later (`editor_selection`, the Chat panel's Attach button) must neither keep a node nor see a dead one. A model asks `SceneEditorHostRegistry` per call, as for the inspected node. The method is `editor_selection` (`.claude/rules/control-editor-api.md`), registered by the widget in `Initialize`, as is the field help lookup of `describe_type` (`FieldHelpControl`: the two help files only, the `tooltip` attribute is in the answer already).

## Breadcrumbs

`DrawBreadcrumbs` (`Breadcrumbs.h`) is the path of the primary node, from the scene's root, at the top of `##inspector`. The widget draws it itself, above the inspector bar, so a game without that asset has it too; nothing without a selection.

- An ancestor is a link that selects and reveals it. The widget applies the click after the row and announces the selection in the same frame, like a click in the hierarchy.
- A link's item label ends with `##crumb<i>`, so a QA lookup by a node's name does not take it for a row.
