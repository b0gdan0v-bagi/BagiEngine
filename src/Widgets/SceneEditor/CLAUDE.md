# Scene Editor: the component inspector

The rest of the Scene Editor (selection, hierarchy, dialogs, Save, the viewport): `.claude/rules/widgets-module.md`, "Scene Editor Conventions".

## Component cards

`DrawComponentCard` (`ComponentCard.h`) draws one component of the inspected node.

- The enabled checkbox writes the saved flag through `SetEnabled`, not through the inspector, which skips the hidden field: "Reset" leaves it, "Copy" holds it. A click calls `OnPropertyWritten("enabled")`.
- The card changes no node: "Remove", "Move up" / "Move down" and "Apply to prefab" are answers the widget acts on after the loop over the components.
- **A node with several scripts** has a card per script, named by `IComponent::GetInstanceLabel()` (no name of a script class is in `Widgets`). Everything a card does is of its own component: the menu, the body, the undo step, the marks. The move items stand only while the node holds several of the class and move among those (`SceneEditHistory::MoveComponent`). Whether a card is open is keyed by the component's type and its place among that type (`ImGui::SetNextItemStorageID`), not by node or card place: the next node with such a component shows it open, and after a move it stays with the place among the type.
- "Reset" (`ComponentDefaults::ResetAll`) drops every mark of the component and never touches a canvas's elements. "Copy" puts the scene file's `<component>` element on the clipboard; there is no paste.
- `tools/qa/bagi_qa_editor.py` finds a card and its controls by the labels `<glyph> <type name>##card` (`<glyph> <type name> (<instance label>)###card` for a class that allows several), `...##card_enabled` and `...##card_menu`.

## Undo and redo

What the inspector edits is a step of `CoreManager::GetSceneEditHistory()` (`src/Modules/BECore/Edit/CLAUDE.md`), recorded through `SceneEditorEdits`.

- **A card is captured ahead of its draw and committed when it answers `changed`**; each card keeps its capture from frame to frame, so a settled frame allocates nothing. "Remove", the card moves, the name (`RenameNode`) and the layer (`SetNodeLayer`) go through the history; the root takes no name or layer, and while the scenes are edited no component, as no file holds them (`HierarchyModel::ComponentRefusal` says why, and every door that adds a component asks it).
- **A gesture is one step.** Changes with one merge target join the open step until the widget's `Update` finds the gesture over (`Edit/CLAUDE.md`, "Gestures"). A gesture of the inspector that still goes on when the active scene switches (a drag, a typed value) is undone in the scene left, unless a save already holds it; the steps of that scene are then dropped (`SceneEditorEdits::TakeBackGestureOfAnotherScene`).
- **A custom inspector gets undo for free** for what it writes into reflected fields, the "UI elements" rect included. Other state is neither a step nor a mark of an unsaved scene; an element a card adds or removes only marks the scene unsaved.
- **A drag in the viewport** is one step too: `SceneDragRecorder` captures ahead of the first write (`Widgets/Viewport/ViewportEvents.h`). A client's acting call finds the scene without the drag (`HoldBack` / `PutBack`), and an undo that comes under it leaves it going, with what it shows: its step starts from what the call or the undo left, an aborted drag leaves that too, also in a scene left by a switch, and the drag's next move only covers on screen what a client wrote into a captured component: at the release, or a later suspend, a part the drag did not change takes the client's value back (`GiveWayToOthers`, `Edit/CLAUDE.md`, "The scene history").
- A capture holds its component and the elements of a canvas, so the widget releases them with the selection, the scene and the drawn panel.
- **A control client's structural edit** (`.claude/rules/control-scene-api.md`) is a step too, followed by `SceneEvents::SceneStructureEditedEvent`: **whoever keeps a pointer into the tree checks or drops it in that handler**, not at its next frame, where a node made meanwhile may have the dead one's address. The widget also announces the selection and the UI element from the handler (with its window closed too), and ends a gizmo drag or dialog that lost its node.
- **A control client's `doc_set`** of the scene is a step with no event: the cards read the live values.
- **The History panel** (`Widgets/EditorLayout/CLAUDE.md`, "Undo targets") jumps through the history alone; the selection after it comes from the widget's answer to `SceneEditAppliedEvent`, as after an undo.

**A save by a control client** (`SceneSavedEvent`) writes the scene file only. It clears the unsaved mark unless a pending rect has to go into a node file (`UINodeFileSession::PendingFiles`: a node file with one top-level instance), which only the editor's Save writes.

## A change of SceneConfig on disk

A save is refused over somebody else's change (`src/Modules/BECore/Scene/CLAUDE.md`, "Saving"), so the widget keeps the live scenes up with the file.

- **The event is only noted.** `ConfigChangedEvent` may come from inside a save or a panel that holds the scene, and a reload makes its nodes anew: the next `Update` does it, with the window closed too, and waits for a Stop and for the end of a drag or an edit group.
- **A scene with no unsaved edit is loaded again**, with a toast. One with unsaved edits (for the active one a pending rect of a node file counts) keeps them; a scene whose element is gone stays.
- **`scene.changedOnDisk`** shows Reload (`sceneEditor.reloadFromDisk`, drops the edits) and Save over (`sceneEditor.saveOverDisk`). Without the file watch a refused save is what turns it on.
- A save of another writer (`Saved` cause, such as the delete of a scene) marks the scene but reloads nothing.

## Pieces of a streamed world

The card of a `WorldStreamingComponent` has the section "Pieces in the scene" (`WorldPiecesSection`, over `WorldPieceEdit`, no ImGui) while the scenes are edited; what an opened piece is: `src/Modules/BECore/Scene/Streaming/CLAUDE.md`, "Opened pieces".

## Scene switcher

`ScenesPanelModel` (no ImGui; asset `ScenesPanel.xml`) names the open scene and lists, makes, opens and deletes scenes; its commands, questions and guards are in its header.

- **It is a `Bar`, not a panel.** Both top bars draw it through the slot `sceneSwitcher`, so its models run and its questions stand with the list closed. The two modals are beside the dropdown in the asset: one inside it would not be reached while the list is closed. The phone's bar has no room for a name, so in a paged layout the model gives an empty label and the button is its icon.
- **A switch is `SceneManager::SetActiveScene` and nothing more**; the widget follows in its next `Update`, also with its window closed. Only the shown scene is saved, so the model never leaves an unsaved one by itself: it asks, and the answer saves or reloads. A switch by other code leaves the mark with its scene, whose row in `editor_state` is then blocked.
- **Discard is a real discard** (`ReloadSceneFromConfig`); when the file cannot give the scene back nothing changes.
- **New saves at once** (`ISceneEditorHost::SaveActiveScene()`); a failed save or template placement takes the scene out again. The scene to switch to is kept by name, never by pointer.
- **The template** (`templateRef`, a node file ref) is checked before the question and again after its answer, then instanced before the first save, so the file has the `<node ref>`; no history step.
- **Delete writes the file first** (`RemoveSceneFromConfig` cuts one `<scene>`; unlike a save it writes nothing of the loaded scenes) and has no undo: the edit history holds one scene and could not bring one back. The history forgets the scene (`SceneEditHistory::Forget`), as no save could clear its mark.
- **A deleted scene is held for a frame**: the Scene Editor keeps raw pointers into the open scene until its next `Update`.

## New Node File

`sceneEditor.newNodeFile` and `sceneEditor.addNodeFile` run the code of `Scene/NodeFileEdit/CLAUDE.md`. A refusal is one toast and a `LOG_WARNING` of the same sentence, no change; the dialog shows it as a line with OK off. The replacement drops every kept pointer (`SelectReplacement`) and selects the instance.

## Typed names

A typed name is applied when committed (Enter, or the field is left), never per key, so the pool takes no prefixes and a commit is one undo step: the inspector's Name field and every `PoolString` text field of the generic visitor and of a drawer's name field (`InputCommittedText`, `Widgets/ImGuiTextInput.h`). `String` fields stay live. A Save while a name is still typed writes the old one.

- **What is typed belongs to the node it was typed for** and is dropped by another selection. The cards keep their ids from node to node, so a draft is tied to the value's address, and the inspector bar is drawn under the node's ImGui id.
- **A commit ends its undo step** (`GetTextCommitCount`), since another item is already held after Tab or a press on a field above.

## Nodes a save does not write

While the scenes are edited the editor takes no edit of a generated node or of what is below one (`SceneNode::IsGeneratedInTree`): a save writes neither, so the edit would be lost. In a Play the Stop discards every edit, so such a node is edited as any other. The one check of the editor's doors is `HierarchyModel::EditRefusal` (generated, then locked), with the reason the person is shown; `ComponentRefusal` adds the root (`UnsavedComponentRefusal`: the same without the lock), and `IsRefusedAsGenerated` is the generated half alone, for a door that treats a lock its own way. A drag another panel made of a refused node is no step. The history does not refuse generated nodes: app code edits what it made.

## Play and Stop

A Stop of the play session makes every node of the loaded scenes anew while the `Scene` objects stay (`Edit/CLAUDE.md`, "Play session"), so no panel notices by comparing scenes. A replacement of nodes with no Stop (`Edit/CLAUDE.md`, "A changed node file"; also during a Play) comes with the same two events.

- **Whoever keeps a pointer to a node, a component or a canvas element drops it at `ScenesWillRestoreEvent`**, also while its window is closed, and also a pointer it only compares (a new node may take its address). The widget announces an empty selection and element there, so the panels that follow let go too; the Add dialogs close.
- The selection at Play (`ScenesCapturedEvent`) is selected again at `ScenesRestoredEvent` by runtime id (a widget made during the Play takes the one at the Stop), without the canvas element. A replacement with no Stop (`PlaySession::IsStopping()` is false) selects what was selected just before it and leaves the Play's selection to the Stop. The rects waiting for a node file are noted again, as after an undo.
- **Save** is refused while the session blocks it (`IsSaveBlocked`): neither the scene nor a node file is written. The inspector stays editable, and the Stop discards what it changes.

## Defaults and marks

`ComponentDefaults` compares top-level fields only, so a change inside a struct or a list marks and resets the whole field. A reset runs `OnPropertyWritten` and nothing else, so a component that derives one field from another does it there.

With a `ComponentBaseline` (the defaults, or the node file), `RenderComponentInspector` draws a bar and a reset arrow in the indent left of a differing field; they take no room, so no field id moves. A `readonly` field and a locked node have no arrow. A click removes that field's touch mark only.

The marks of what a control client did to a field, the flash, "changed: <client>" and the pending "was <value>", come in through `ComponentTouches` (`src/Widgets/Feedback/CLAUDE.md`, "Touched nodes").

## Prefab overrides

A node at or below an instance of a node file has the section "Prefab overrides" (`PrefabOverridesInspector` over `InstanceOverrides`, `Edit/CLAUDE.md`, "What an instance overrides") before its cards.

- **Marks.** A component the node file has is compared with the prefab instead of its defaults, on a paired node only; an added component keeps the default marks, and the card's "Reset" means the defaults everywhere. A component listed as a whole, a canvas's `elements` and hidden fields have no field mark: the section is their way back.
- **A reset arrow of a prefab field reverts its item** as the row would, not through the card's capture: a draw may show the prefab's value over another authored one, which only the revert takes back.
- **Applied after the cards**, since a revert may remove what is being drawn; after one that changes the tree the widget drops what it keeps of it and selects again by runtime id.
- **Apply to prefab** (a row's `##apply_override<i>`, the card's `##card_apply_prefab`, `##apply_all_overrides`) takes only the items the edit journal names, so what a component writes in code each frame never leaks into a prefab by one click. A row the Apply would refuse says why. It is no scene step: the files change and `NodeFileSync` makes the instances follow.
- **Undo last apply** (`##undo_apply_override`) is therefore a button and no Ctrl+Z. It keeps its records for the editor session and drops those of another scene; a refused undo (the node file changed since) toasts why and drops the record, but one refused for an instance that a `Ctrl+Z` can bring back keeps it.
- **Only while the scenes are edited:** during a Play there is no section, and the marks are the defaults'. A locked node's section is disabled; the remote inspector has none.

## Field tooltips

A top-level field of a component shows one tooltip composed by `FieldTooltips` in place of its `tooltip` attribute, whose text is the description when no help file has one (`src/Modules/BECore/Config/CLAUDE.md`, "Field help"). Nested fields keep the attribute: the table is keyed by component class and field. A custom inspector calls `ShowFieldHelp(field)` after each control it draws itself.

## Field Help panel

The asset `FieldHelpPanel` over `FieldHelpPanelModel` edits the descriptions of a component class's fields.

- The model has a `FieldHelp` of its own, so what is typed reaches no tooltip before Save.
- The files have other writers (an agent through `doc_*`, a person), so `FieldHelp::Save` applies what changed here onto the file as it is now and takes the rest in. An entry changed on both sides is refused once; the next Save writes ours. A file deleted since it was read is refused once too, and the next Save writes every entry.
- A save is refused while another source of `editor_state` holds unsaved edits of the file, as that editor would drop them; the model's own rows are not listed meanwhile.
- Save emits `FieldHelpSavedEvent`: for an app file it has just made, `ConfigChangedEvent` comes only while the files are watched (`fileWatch`), and later than the save.
- The panel's `config` row in `editor_state` has the config editor's id for the same config and the earlier source wins, so its line precedes `ConfigEditorPanel` in `WidgetsConfig.xml` (an app's own file too).

## The transform and the rect

`InspectorNumbers.h` (no ImGui) says which numbers stand in place of the stored fields of a `RectComponent` and a `TransformComponent` (the turn in degrees, in 2D or 3D; the file keeps the quaternion).

- The numbers go through the component's accessors but are drawn as the fields they stand for, so touch and default marks, reset, help and undo work on the stored fields.
- A write of the generic visitor goes past the setters, so after one on a component whose `WantsInspectorWrites()` is true (as for both, which cache a place) the inspector calls `OnPropertyWritten({})`.
- A transform shown in 3D stays so while an item is held, or a drag back to `z` 0 would change the view under the pointer.
- Written angles are shown as written while the stored quaternion is the one they made (a pitch past 90 degrees would otherwise jump), and an angle written as it is shown writes nothing.

## Selection history

`SelectionHistory` (its contract is in the header) keeps the primary selections of the active scene by runtime id; the widget clears it when the scene is replaced. A step is not a new selection, so what is ahead stays.

## Inspector details

- **References** (`ImGuiPropertyVisitor.h`). A node or component reference can be picked only where the card gives a `ReferenceHost`: the pick asks `SceneEditorEdits::MakeReference`, so the ids and the field are one step. A component of a node file window stands in no scene and shows the text.
- **Names on the left.** The component cards, local and of an attached program, are drawn inside `ScopedNamesOnLeft` (`FieldDrawers.h`), so a value keeps the column's width and its name is read at the start width of the panel; no other host of the visitor or of the drawers pushes it. The name comes first (`BeginNamedValue`) and the widget is labelled `##<name>##<id>`: a lookup by `<name>##` still finds it, one by the part before `##` does not. A custom inspector takes its label from `BeginNamedLabel`. A tooltip drawn between the name and its value takes the value's width, so the field's text goes in with the name.
- **Numbers.** A custom inspector draws a number with `DrawNumber` (`NumberField.h`), whose name also drags it. The field keeps the label `##<id>`, which the QA helpers match; the name is a separate item, `<name>##label_<id>`.
- **Custom inspectors** name the fields they draw at `RegisterComponentInspector`, so the generic visitor draws the rest; with no names one stands for the whole component, and a new field is not shown.
- **Sprite pickers.** The sprite renderer's sprite and texture show read-only text (`src/Widgets/FieldDrawers/CLAUDE.md`, "Pickers"): `ReloadTexture` loads at every change, so a typed name would load at every key.
- **Reading the selection.** `ISceneEditorHost::ReadSelection()` returns copies, unlike `SceneSelectionChangedEvent`, whose pointers are valid for that frame only: `editor_selection` asks later and must neither keep a node nor see a dead one.
- **Breadcrumbs** are drawn by the widget, not the inspector bar, so an app without that asset has them. A link's label ends with `##crumb<i>`, so a QA lookup by a node's name does not take it for a row.
