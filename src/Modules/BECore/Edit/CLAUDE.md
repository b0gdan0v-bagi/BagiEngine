# Edit: undo and redo

The history of an editor's changes. No ImGui, no window: a test records and applies without either. In every build.

## CommandHistory

`CommandHistory.h`: a stack of `EditStep` (a label, a merge target, commands); it knows no scene and no config, so one class serves every edited document.

- **A step is data.** A command names what it changes and never keeps a pointer to it. The history applies nothing itself: `Undo`, `Redo` and `JumpTo` take a function that applies one command to one `EditSide`; it must not call the history back.
- **Push records, it does not apply**: the change is already made. A step that changes nothing is ignored and leaves the redo tail alone; any other push below the top drops the tail.
- **Merging** makes one step of a gesture: a step with the same non-empty target as the open top step joins it (`IEditCommand::Absorb`: the earliest `Before` to the latest `After`). The top step is open until `Seal`, an undo, a redo or a jump, and the step at the saved point takes nothing. A joined step that ends where it began is removed.
- **The saved point** is a position, so undo and redo come back to it. It is unreachable once its step was in a dropped tail, fell off the cap (`kMaxSteps`, the oldest step goes), or a step failed.
- **A failed command** (what it names is gone) drops its whole step after the others have run, with one warning; the call answers `StepDropped`. A jump goes on and ends at the state it was asked for; the document then matches no saved point until the next save.
- `Version()` moves with whatever a list of the steps shows; `Seal` and calls that change nothing leave it.

## Gestures

An editor makes one step of what one active item of its UI does (a drag, typing into a field): its edits push one merge target, and `EditGesture` (the id of the active item) says when to seal, asked once a frame ahead of what the frame may edit.

## The state of an object

A field edit is a state diff, so one mechanism serves whatever writes an object (an inspector, a gizmo, game code): capture before, diff after, make a command of the answer. `ReflectedEditState` does it for any reflected object, `LoadReflectedField` writes one side of a field back.

- **What is captured:** every field with both `save` and `load`, hidden and readonly ones too, as the XML its `save` writes. `load` replaces a field whole, so an emptied list or `Optional` comes back and object pointers come back as new objects. State outside reflected fields is not seen. A field whose load reads a scope (a `Value<T>` and its context) needs the caller to open it.
- **Cost:** only a field whose hash moved is serialized (`Reflection/HashSerializer.h`): an unchanged object allocates nothing.

## The state of a component

`ComponentEditState::Capture` before something may write a component, `Diff` after, and a `ComponentEditCommand` of the answer.

- **A canvas** is captured per element under `GetRoot()` (loaded from its `source` and added by code too) and per UI component, in place of its `elements` field. An edit is applied in place, so a held element pointer stays good. An element or a UI component added, removed or moved is no field change (`ComponentEdit::elementTreeChanged`): only one made through the history's list edits is undoable.
- **A command is data:** the component by `ComponentAddress`, an element by its child-index path and name. Its owner finds the component and calls `Apply` (the order of values and hooks: the header).

## What was removed

An undo makes a removed node or component again from data (`SceneSnapshot.h`), through the loader (deserialize, then wire: the lifecycle of a scene load); a node kept alive detached would keep its subscriptions and sounds running. A node comes back under its parent, at its index, with its runtime ids, editor and generated flags and source references, so a later step that names it resolves.

- **Lost:** state outside reflected fields, pointers into the removed objects, and generated descendants, which their components make anew (under new ids). A canvas comes back as a file would load it: without the elements code added, with those of its `source` file as that file has them.

## The scene history

`SceneEditHistory` (`CoreManager::GetSceneEditHistory()`) does the edits of a scene and records them, so one undo takes back whatever went through it, whoever made it.

- **One scene at a time**, named by the runtime id of its root. A call for another one drops the steps; unsaved changes stay as the mark of a change outside.
- **A step names, it never points:** a node by runtime id, a component by node, index and type, an element by path and name.
- **An edit of fields** is `BeginEdit` on a `SceneEditCapture` of the caller's, the writes (by anything), then `CommitEdit`; several components make one step. Each user keeps its own capture: edits that overlap in time (a drag, a panel that captures every frame) must not share one.
- **Other edits:** the history makes them (`AddNode`, `RemoveNode`, ...) or, for a node other code added or moved, records what was done.
- **A group** (`BeginGroup(scene, label, owner)` / `EndGroup`) makes one step of every edit between the two; one that recorded nothing leaves no step. The commands wait in `GetOpenGroup()` (label, author, owner, edit count) until the end. A step addresses what it changed as it was at that edit, so fields are committed ahead of an edit of the same group that moves their component or element. A `BeginGroup` inside a group of the scene joins it (a depth count: the inner `EndGroup` only says whether it added a command, the outermost ends it), so code that groups its own edits, `InstanceOverrides::Revert` among it, runs inside a client's group.
- **A group rolls back** (`RollbackGroup`): its commands are undone in reverse as a step of a throwaway history (an undo's apply function, drop-and-warn rule and one `SceneEditAppliedEvent`); no step, and the steps, the redo tail and the saved point stay. While it holds a command the scene is dirty; a `MarkSaved` meanwhile makes its end a change outside. Undo, redo and jump do nothing while one is open.
- **What ends a group on its own:** a Play (`OpenTrial`, `DropTrial`) ends it as `EndGroup`; a `Bind` to another scene and `DropSteps` (a node file swap) drop it with one warning and mark the scene changed outside. None of these asserts: a control client reaches them. The end hook of `RegisterSceneGroupControl` rolls back a closed connection's group (`DiscardGroup` if its scene is no longer bound).
- **A control client's steps:** each call of `scene_set`, `scene_set_node`, the node, component and list methods, `scene_put` and each `doc_set` of the scene, with no merge target. A generated node or one below it is written with no step and no mark. `undo`, `redo` and `history` (`SceneControlUndo`) take them back and list them, one jump for `steps`.
- **The author** of a step (`EditStep::author`, empty for none) is what the source of `SetAuthorSource` answers when it is pushed (`RegisterSceneUndoControl`: the control client, `editor` outside a call); a group's step has that of whoever opened it, a merged one keeps the older.
- **A list element** (`InsertListElement`, `RemoveListElement`, a property path of a component) is one step. In the element tree of a canvas (`elements`, an element's `children` and `components`) the step holds the element as saved data and brings back a new object, a default one or made of data (`InsertLoadedListElement`). Any other list is a change of the field that holds it.
- **Unsaved** (`IsDirty`): away from the saved point, or `MarkChangedOutside` since the last `MarkSaved` (a write that is no step). No editor lock here: whoever starts an edit asks it; undo and redo ignore it.
- **After an undo, a redo or a jump**, `SceneEditAppliedEvent` says what to select and whether kept pointers may be gone.

Tests: `tests/BECore/CommandHistoryTest.cpp`, `ComponentEditStateTest.cpp`, `SceneNodeSnapshotTest.cpp`, `SceneEditHistoryTest.cpp`.

## What a draw writes

A component may set up what it shows while it is drawn (the sprite of a canvas element). No edit made such a value, so a save of an edited scene leaves it out. `DrawWriteLedger` (`CoreManager::GetDrawWriteLedger()`) watches values, not an API: `Scene::Draw` compares the authored components across its draw systems (`ComponentEditState`).

- **Only while edited**, and only in authored nodes. A Play and the Game mode save what the objects hold.
- **Every other write is an edit**, also one a component makes when attached, updated or sent an event: nothing tells it from a tool's, and losing a real edit is worse than keeping an extra value. (Apply to prefab tells them by the journal.)
- **A record** holds the authored and the drawn saved text of one field of a component, a canvas element or a UI component. A draw over the drawn value keeps the authored one; over another value, that one is the authored; a draw that writes the authored value back ends the record. It applies while the field holds the drawn value: another value seen outside a draw supersedes it (a person who sets the drawn value is obeyed); only an undo, redo or jump that brings it back turns it on again.
- **It follows its target:** an element a list edit moved, a new object at the same path and name. A component or element gone from its node takes its records; a node out of the scene keeps them, a Play too; whoever makes nodes anew from authored data calls `Forget`.
- **Reading the authored values:** whoever saves or copies the live objects holds an `AuthoredView` of the scene, which writes them in through the components' hooks and puts the drawn ones back; a reader that must not write asks the ledger (`FindAuthoredText`, `FindAuthoredName`). A control client reads the live values.

Tests: `tests/BECore/DrawWriteLedgerTest.cpp`.

## The edit journal

`SceneEditHistory::GetJournal()` (`EditJournal`) keeps the key of every field that went through the history as an edit: node, component class and place among those of the class, canvas element names, UI component, serialized field; a node's `layer` has no component. `CommitEdit` records the fields of each committed `ComponentEdit` and `SetNodeLayer` the layer. A write that is no step (a draw, a component's code in `Update`, a Play) is not in it: that tells an edit from a value the game wrote. It is fed at the commit points, not scanned from `GetSteps()`, which go at the cap and at a node file swap. Undo and redo leave it, but a revert forgets the keys of the fields it puts back: its commit journals them, and its undo would bring back a code-written value that "Apply" then takes. `Bind` to another scene and `Clear` empty it, `DropSteps` keeps it (`NodeFileSync` keeps the runtime ids it pairs); a trial has its own. An element renamed later is another one to a node file: its old keys are never asked for.

Tests: `tests/BECore/EditJournalTest.cpp`.

## A changed node file

`NodeFileSync` takes a node file that changed on disk into the instances of the loaded scenes while those are edited. A running game holds their objects, so a request waits for the edit state: a Play takes the change after its Stop, the Game mode never. A generated instance is left to what made it.

- **Asked for** (`Request()`) by a change below the `config` mount point that the `FileWatcher` sees, a changed config, a save of a node file document and a restore of the scenes. `CoreManager` applies it in a frame after the commands and the Play requests, and in an idle cycle of the manual clock; the editor's Save and Apply to prefab apply at once.
- **Made from, not on disk.** `NodeFileImages` (`BECore/Scene/`) keeps per node file the `<node>` the instances were made from, and whatever makes or compares an authored instance reads through it, so a save ahead of the apply writes no old value as an override. A file that no longer loads keeps its image and counts as unchanged.
- **The unit** is the first instance on a path from the root, concerned when a changed file is in its live subtree or in what its node file loads as. Its difference is the reference a save would write against the images, read with the new files; so an override written with the file's own value follows the file.
- **A unit that cannot take the change keeps all its values**, with one warning: no reference can say its difference and keep every link below, the new files make that reference unusable (an override of a component the file lost), an instance nested in it would be dropped, or a `patch-set` or `patch-add` of it would be skipped (its target is gone, or the list holds the key already) and the node made anew would differ. Its next save writes its difference to the new file. A skipped `patch-remove` and a missing anchor only warn, as at a load.
- **The swap:** every new node is made before the first old one goes, between `ScenesWillRestoreEvent` and `ScenesRestoredEvent`. A new node takes the runtime id and editor flags of the old one it pairs with by name; the rest is new, as after an undo, and what draws wrote into the old nodes is forgotten.
- **History:** a replacement drops the steps and keeps the unsaved mark, since a step of a list addresses by index, which may name another element now. A change that gives every unit the data it has replaces nothing and keeps the steps, which is what an editor's own save of a value into a node file does.

Tests: `tests/BECore/NodeFileSyncTest.cpp`.

## What an instance overrides

`InstanceOverrides` lists, for a node of a scene, what it and everything below it differ in from their node files, item by item, with the authored values: what only a draw wrote (`DrawWriteLedger`) is no item. An instance has none exactly when a save writes its reference bare. It reads and never writes the scene.

- **Base and prefab.** A node is read against the node file of the outermost instance at or above it, expanded without overrides from the images ("A changed node file"): what a file overrides in an instance it nests is therefore no item, what the scene writes there is. A child pairs with the prefab's by the n-th of a name, its class and its node file; one without a pair is added, and an added instance is a base of its own. A node under no instance and a generated one have none.
- **Items** (`InstanceOverrideKind`): an own field of a node; a saved field of a paired component, of a canvas element or of a UI component of one; a UI component, element, component or child node added or removed (one that moved ahead of a kept one is a removal and an addition).
- **The whole component** is one item where the element lists of a canvas cannot be read item by item: kept ones changed their order, or something differs in a list whose names do not tell its items apart.
- **Cost:** the prefabs are kept until an image changes; asking again about an unchanged node allocates nothing. They are objects of the game's types: the list is a member of whoever shows it.
- **Revert** (`Revert`, `RevertAll`) is one step of the scene edit history, of an item the node still has. A field takes the prefab's value; what was removed is made again from the prefab, a nested instance as an instance. What draws wrote into the component gives way to the authored values first (`DrawWriteLedger::Release`), so an undo brings back the override and no drawn value.
- **Refused** (`InstanceOverride::refusal`): a second component of one type, which the history cannot address; an own field of a node but name and layer; what was removed while something added holds its type or name, until that is reverted. `RevertAll` orders the items so it gets there and leaves the name of the node it is asked about.
- **Apply to prefab** (`ApplyToPrefab`, a `PrefabApplyRequest` of one item, one component or a node and below) writes the live values of **field** items into the node file of the item's base, the outermost instance (below a nested one it is an override of its `<node ref>`): through the open `NodeFileDocument` of `ContentDocuments`, one `SetMany` per node and component, one save per file (unsaved edits of a node file window go with it; the result's `notes` say so), then `NodeFileSync::Apply()` at once, so every instance follows and keeps its other overrides. Every scope, a row's too, takes only items the journal has and lists the rest as `skipped` "written by code, not edited" (the row's button is disabled for it). A value no leaf can say refuses its component's whole group, naming the field. Structural items are skipped, a Play refuses, no scene step is recorded.

Tests: `tests/BECore/InstanceOverridesTest.cpp`, `PrefabApplyTest.cpp`.

## Play session

A Play runs the game on the edited scenes and throws away what it did to them. `PlaySession` (`CoreManager::GetPlaySession()`) holds the state and does the way both ways; the game is behind `IPlayHost`, since BECore knows no game.

- **States.** A session starts in `Play` with nothing to go back to, so a game that never meets an editor just runs. `BeginEditing()` puts it in `Edit`; `Play()` goes from `Edit`, `Stop()` ends only a Play that `Play()` began.
- **When.** `Play` and `Stop` replace scene objects, so they run between the parts of a frame. A widget only asks (`RequestPlay` / `RequestStop`), and `ApplyRequests(runMode)` does it at the safe point of `CoreManager::OnGameCycle` (and `GameManager::Initialize` for a Play asked for at start-up). In the Game run mode it plays whatever is edited.
- **Play:** captures the scenes, opens a trial of the history, says `Play`, sends `ScenesCapturedEvent` (a panel notes what it is to show again after the Stop), then `StartPlay()`.
- **Stop, in this order:** `ScenesWillRestoreEvent` (every holder of a pointer into a scene drops it), `Edit`, `StopPlay()`; the tweens are cleared without callbacks, sounds and music stop, `UIVars` are cleared, the time scale goes back to normal and the pause is released unless the manual clock holds it; the scenes are restored, the trial is dropped (an incomplete restore marks the history changed outside), `ScenesRestoredEvent`. A handler cannot start or end a Play from inside it. What else a game changed (the language, the theme, its services) stays.
- **The save** is blocked (`IsSaveBlocked()`) while a Play that an editor started or `ApplyRequests(Editor)` saw runs, until its Stop is done; `SaveSceneToConfig` refuses then, which covers every caller.
- **Input** of the window stays away from the game while `DropsGameInput()` (editing or paused).

**The snapshot** (`SceneStateSnapshot`) holds every loaded scene as data: a `NodeSnapshot` of each authored top-level node, and the active scene's name. `Restore` removes all top-level nodes of those scenes, the generated ones too, makes the captured ones again in their order and activates that scene. A node that cannot come back is one `LOG_ERROR`, the rest is restored and the call answers false.

- **Comes back:** the authored nodes with their reflected fields, runtime ids, editor flags and source references (a step recorded before the capture still resolves). Every object is new: whoever keeps a pointer into the scenes drops it before a restore; state outside reflected fields is gone.
- **Not restored:** a generated node that no component makes when it is attached (one that does makes it under a new id); canvas elements that code added; **elements of a canvas's `source` file, which come back as the file has them** (an edit of one made before the capture is lost too); the root node of a scene and the fields of the scene itself.

**The trial** of the scene history (`OpenTrial` / `DropTrial`) keeps edits made during a Play apart. It starts empty; the steps, binding, saved point, unsaved mark and journal are set aside and come back whole. Meanwhile `IsDirty()` answers what it did when the trial opened, and `Version()` never repeats. A save in a trial wrote a state about to be thrown away, so the history comes back changed outside.
