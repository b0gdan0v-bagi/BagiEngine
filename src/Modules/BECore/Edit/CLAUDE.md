# Edit: undo and redo

The history of an editor's changes, in every build, with no ImGui and no window.

## CommandHistory

`CommandHistory.h`: a stack of `EditStep`s of commands; it knows no scene and no config, so one class serves every edited document.

- **A step is data.** A command names what it changes and never keeps a pointer to it. `Undo`, `Redo` and `JumpTo` take the function that applies one command; it must not call the history back.
- **Push records a change already made.** A step that changes nothing leaves the redo tail alone; any other drops it.
- **Merging** makes one step of a gesture: a step with the open top step's non-empty target joins it. The top step is open until `Seal`, an undo, a redo or a jump; the step at the saved point takes nothing; a joined step that ends where it began is removed.
- **A step number** (`GetStepNumber`) is a position counted with the steps the cap dropped: a place kept across later steps.
- **The saved point** is a position, so undo and redo come back to it. It is unreachable once its step was in a dropped tail, fell off the cap (`kMaxSteps`) or a step failed.
- **A failed command** (what it names is gone) drops its whole step after the others have run (`StepDropped`). A jump goes on, and the document then matches no saved point until the next save.
- **What a step remembers:** a `serial` that no other step of the run has, `kept` (`MarkKept`: it is settled as it is) `mixed` (a person's edit is inside an agent's step) and `savedWhileOpen` (the file holds it although no saved position says so). No push merges into a kept step or into a step of another author. `IsAgentAuthor` is the one rule for who is a program and who the person.
- **`Describe`** is for readers only. A field edit of a component is a `Write` with its changes; a structural command names its `EditAction` and node, and a removed node by name, since no path leads to it. `history` of the control API lists the edits of component fields alone.

## Gestures

An editor makes one step of what one active item of its UI does (a drag, typing): its edits push one merge target, and `EditGesture` says when to seal. It is asked once a frame, ahead of what the frame may edit; an item taken up since the last ask keeps the step open, because it is what made it.

## State as data

A field edit is a state diff, so one mechanism serves whatever writes an object: capture before, diff after (`ReflectedEditState`, `ComponentEditState`).

- **Captured:** every field with both `save` and `load` (hidden and readonly too). `load` replaces a field whole, so pointers come back as new objects. A field whose load reads a scope (a `Value<T>`) needs the caller to open it.
- **A canvas** is captured per element (code-added and `source` ones too) and UI component, and applied in place, so a held element pointer stays good. An element or a UI component added, removed or moved is no field change: only a history list edit is undoable.
- **A removed node or component** is made again from data through the loader (`SceneSnapshot.h`), since a node kept detached would keep its subscriptions and sounds running. A node keeps its place, runtime ids, flags and source references, so later steps resolve. `RemoveNode` sends `SceneNodeRemovingEvent` ahead of taking that data, so a drag in progress gives back its values first; an undo, a redo or a rollback removes without it.
- **Lost by that:** state outside reflected fields, pointers into the removed objects, ids of generated descendants, and canvas elements that code added (those of its `source` come back as the file has them).

## The scene history

`SceneEditHistory` (`CoreManager::GetSceneEditHistory()`) does the edits of a scene and records them, so one undo takes back whatever went through it, whoever made it. It holds **the steps of one scene at a time**; a call for another drops them, and unsaved changes stay with their scene as a change outside.

- **Field edits** go `BeginEdit` on the caller's `SceneEditCapture`, the writes, `CommitEdit`. Edits that overlap in time must not share a capture.
- **A group** (`BeginGroup` / `EndGroup`, `RollbackGroup`; `SceneEditHistory.h`) makes one step of every edit inside. A step addresses what it changed as it was at that edit, so fields are committed ahead of an edit of the same group that moves their component or element.
- A Play ends an open group as `EndGroup`; a `Bind` to another scene and `DropSteps` drop it and mark the scene changed outside.
- The author source is also asked for every edit that joins an agent's group: the person's cannot be refused there, and the step is then `mixed`.
- **While the scenes are edited the scene root takes no component** (`AddComponent`, `InsertComponent` answer false): no file would hold it.
- **A control client's writes** are one step each, never merged; a generated node, or one below it, is written with no step and no mark.
- **A reference** (`Scene/CLAUDE.md`, "Object references") is made inside a field edit: `MakeReference` gives the node ids its text needs and `CommitEdit` puts them into the field's step, so one undo takes back both.
- **Components of a class that allows several** (`IComponent::AllowsSeveral()`) are added beside the others, and each is removed (`RemoveComponent` by the component) and moved (`MoveComponent`) alone.
- **A list element** insert or removal is one step. In a canvas's element tree the step holds saved data and brings back a new object; any other list is a change of the field that holds it.
- **Unsaved** (`IsDirty`): away from the saved point, a group holding a command, or `MarkChangedOutside` (a write that is no step) since the last `MarkSaved`. Ask and save a scene by name (`IsDirty(scene)`, `MarkSaved(scene)`); `IsDirty()` is for whoever leaves or reloads everything. A deleted scene needs `Forget`, or no save ever clears its mark.
- **An edit open under an undo, a redo or a rollback** (a drag) takes its writes back at `SceneEditApplyingEvent` (`SuspendEdit`), and at `SceneEditAppliedEvent` captures anew and writes them again (`RebaseEdit`): only so are its half-made values told from what the steps wrote, while it goes on showing them. Neither that write-back nor the one of an abort (`CancelEdit`) takes what a step recorded since the capture, or another writer, put there.
- **After an undo, a redo or a jump**, `SceneEditAppliedEvent` says what to select and whether kept pointers may be gone. Rects of canvas elements are also saved into node files, hence `CollectUnsavedRects`.

## What a draw writes

A component may set up what it shows while it is drawn (a canvas element's sprite). No edit made such a value, so a save of an edited scene leaves it out. `DrawWriteLedger` watches values, not an API: `Scene::Draw` compares the authored components across its draw systems.

- **Only while edited**, and only in authored nodes. A Play and the Play mode save what the objects hold.
- **Every other write is an edit**, also one a component makes when attached, updated or sent an event: nothing tells it from a tool's, and losing a real edit is worse than keeping an extra value. Canvas elements a draw adds, removes or moves stay too: no field write takes that back.
- **A record** keeps the authored and the drawn value of one field. A draw over the drawn value keeps the authored one; over another value, that one is the authored; a draw that writes the authored value back ends it. Another value seen outside a draw supersedes the record; only an undo, redo or jump that brings the drawn one back revives it.
- **It follows its target** (also to a new object at the same path and name). A component or element gone from its node takes its records, so a removal gives the authored values back (`Release`) ahead of its snapshot, else an undo would restore the drawn ones as authored; a node out of the scene keeps them, and a Play does too; whoever makes nodes anew from authored data calls `Forget`, but not in a Play: those nodes are thrown away at Stop, and the records are of the scenes that come back.
- Whoever saves or copies the live objects holds an `AuthoredView`.

## The edit journal

`SceneEditHistory::GetJournal()` keys every field and structure change that went through the history. A write that is no step (a draw, a component's `Update`, a Play) is not in it: that is what tells an edit from a value the app wrote. It is fed at the commit points, not scanned from `GetSteps()`, which lose steps at the cap and at a swap. The element lists of a canvas are keyed by the component, since an element is renamed after it is added and a name key would miss it. A step's undo takes out the keys it was the first to add, redo puts them back; a step the history does not keep (`Push` answers it) takes them out at once. A key names a component by its class and its place among those of the class, so an insert, a removal or a move renumbers the keys of the others, under a `JournalPause` too. The removal of one of a class that allows several is a record apart (`EditKeyKind::ComponentRemoved`) by its identity (`SeveralIdentityOf`, a script's file), so it names the component of the node file whatever stands beside it, also one the scene already lacked. The removal of a child is a record per removal too, by its name on the parent. Records of one identity or name are counted, not matched by their numbers (`CountRemovals`): taking one back (`ForgetRecord`) drops the last, whichever item asked. A change of the identity, a move and a rename of a child (children pair by name) record removals and additions too, and a rename of a canvas element records its list as changed (elements pair by name): to the node file that is what happened. A revert journals nothing and `ForgetEdit`s its key, which its undo does not bring back: that value may be code's. A key that another item holds stays, after a revert as after an apply (`KeysLeavingWith`). `Bind` to another scene and `Clear` empty it, `DropSteps` keeps it; a trial has its own.

## A changed node file

`NodeFileSync` takes a changed node file (seen by the `FileWatcher`, a changed config, a saved document, a restore) into the instances of the loaded scenes, in every state of the `PlaySession`. A generated instance is left to its maker.

- **Made from, not on disk.** `NodeFileImages` (`BECore/Scene/`) keeps the `<node>` the instances were made from; whatever makes or compares an authored instance reads through it, so a save ahead of the apply writes no old value as an override. A file that no longer loads keeps its image. A file no scene loaded through them has none and nothing follows it; a build without the editor loads its scenes past them.
- **Under a running app** the swap sends the two events a Stop sends (`PlaySession::IsStopping()` tells them apart): an app drops its pointers into the scenes at `ScenesWillRestoreEvent` and looks up again at `ScenesRestoredEvent`. A replaced instance keeps what a save would write, values the app set in reflected fields included, and loses all other state.
- **The images of a Play.** Those that moved during a Play are put back at its Stop (or a restart of the run), ahead of the restore: the restored scenes were made from them, and against newer ones a save would write their old values as overrides. The request of the restore then takes the files into these scenes.
- **The unit** is the first instance on a path from the root with a changed file in its live subtree or in what its node file loads as. Its difference is what a save would write against the images, read with the new files, so an override written with the file's own value follows the file.
- **A unit that cannot take the change keeps all its values**, with one warning: no reference can say its difference and keep every link below, the new files make its reference unusable, a nested instance would be dropped, or a `patch-set` / `patch-add` would be skipped and the node differ. A skipped `patch-remove` or a missing anchor only warns. The images move on all the same, so the unit's next save writes its difference to the new file.
- **The swap** makes every new node before the first old one goes, between `ScenesWillRestoreEvent` and `ScenesRestoredEvent`. A new node takes the runtime id and editor flags of the old one it pairs with by name; the rest is new.
- **History:** a replacement drops the steps (in a Play those of the trial) and keeps the unsaved mark, since a list step addresses by index, which may name another element now. A change that replaces nothing keeps them, as an editor's own save of a value does, unless they hold removed content read from a changed file (`CollectHeldSources`): brought back, its old values would be saved as overrides of the new one.
- **The unsaved mark:** a clean scene gets it when a save would now write its `<scene>` otherwise, an unsaved one when that element loads as something else.

## What an instance overrides

`InstanceOverrides` lists what a node and everything below it differ in from their node files, with the authored values (a drawn one is no item). An instance has none exactly when a save writes its reference bare but for `instanceId`, which is its identity and never an item.

- **Base and prefab.** A node is read against the file of the outermost instance at or above it, expanded without overrides from the images: what a file overrides in an instance it nests is no item, what the scene writes there is. A child pairs with the prefab's by the n-th of a name, its class and its node file; an unpaired one is added, an added instance being a base of its own.
- **A whole component** is one item where a canvas's element lists cannot be read item by item (reordered, or names that do not tell items apart).
- **Components of a class that allows several** pair by class while the node and the file hold at most one each, else by identity too. Among several of one identity those with the same values pair first, in order, so a removal or a move is named as what was done; the rest pair in order. A save's override writer takes the n-th of an identity instead, which loads back the same. So each is an item of its own, labelled with its identity, and another identity is one removed and one added.
- **Revert** is one step of the scene history. Drawn values give way to authored ones first, so an undo brings back no drawn value.
- **Refused** (`InstanceOverride::refusal`): a second component, which only a file can hold, of a class that allows one per node; an own field of a node but name and layer; what was removed while something added holds its type or name, until that is reverted.
- **Apply to prefab** (`ApplyToPrefab`) writes what a person edited into the node file; **its undo** (`UndoApplyToPrefab`) is a record, no scene step. What each takes, skips and refuses: `.claude/rules/edit-prefab-apply.md`.
- **An undo of an apply keeps later work.** An instance changed since stays as it is, applied values as overrides of the old file; a moved one stays put. Other instances of the file, in any loaded scene, keep their own values, but one the apply also changed, if changed since, follows the file back and loses an override equal to what was written. A gone instance of the record refuses the undo: going on drops the steps that bring it back. Both calls mark the scene changed: an earlier save holds other overrides.

## Play session

A Play runs the app on the edited scenes and throws away what it did to them. `PlaySession` (`CoreManager::GetPlaySession()`) does the way both ways; the app is behind `IPlayHost`, since BECore knows no app.

- **States.** A session starts in `Play` with nothing to go back to, so an app that never meets an editor just runs. `BeginEditing()` puts it in `Edit`; `Stop()` ends only a Play that `Play()` began.
- **Play:** sends `ScenesWillCaptureEvent` while the session still says `Edit` (a drag in progress gives its values back there: captured, they would be what Stop restores, with no step to undo them), captures the scenes, opens a trial of the history, says `Play`, sends `ScenesCapturedEvent`, then `StartPlay()`. Which scene runs is the host's choice (`IApp::PlaysOpenScene()`); Stop returns to the one that was active at Play.
- **Saved values.** `Play` and `RequestPlay` say which side of the script store the game reads and writes (`Save/CLAUDE.md`, "The script store"): the control method `play` and a client's `play.play` ask for the test values, the person's Play for the person's. `RestartRun` keeps the side; `Stop` goes back to the person's last (not in a run kept to the test values), so what a script writes while stopping stays on the side it played. A Play on the test values also has its audio levels put back by `Stop`, ahead of `StopPlay()`; the render quality level is put back after every Play, on either side.
- **Stop, in this order:** `ScenesWillRestoreEvent` (every holder of a pointer into a scene drops it; `IsStopping()` holds), `Edit`, the levels of a test Play and the quality level put back, `StopPlay()`; tweens cleared without callbacks, sounds and music stopped, the cursor capture dropped, `UIVars`, `UIChartData` and `UIWindows` cleared, time scale and pause released (the manual clock keeps its own); scenes restored, trial dropped (a partial restore marks the history changed outside), `IPlayHost::ScenesRestored()` (the host may show another scene than the restored active one), the script store back on the person's side, `ScenesRestoredEvent`. Until that event is sent, a handler or the host cannot start or end another Play from inside the Stop. What else the app changed (the language, the theme, its services) stays.
- **A quit ends the Play:** `AppManager::Shutdown` calls `Stop()` before it takes the host away, so an app that saves in `IApp::Stop()` finds what it would after any Stop.
- **A restart of the run** (`RestartRun`, for a host that starts its game over) takes a `SceneStateSnapshot` the host captured as the game started: the events, the draw ledger and everything Stop clears as above, then that snapshot restored, the trial dropped and opened anew. The session stays in `Play` and Stop still returns to the scenes of the Play. `IsRestarting()` tells the two events apart from a Stop's. `RestartRunWith` is the same with the restore given by the caller: a load of a state dump is such a restart (`Dump/CLAUDE.md`).
- **The save** is blocked (`IsSaveBlocked()`) from a Play that an editor started or showed until its Stop is done; `SaveSceneToConfig` refuses then, which covers every caller.

**The snapshot** (`SceneStateSnapshot`) holds every loaded scene as data: the authored top-level nodes, each scene's origin and the active scene's name. `Restore` removes all top-level nodes (generated ones too) and makes the captured ones again. A node that cannot come back is one `LOG_ERROR`, the rest is restored and the call answers false.

- **Comes back:** the authored nodes with their reflected fields, runtime ids, editor flags and source references, and each scene's origin. Every object is new: whoever keeps a pointer drops it before a restore; state outside reflected fields is gone.
- **Not restored:** a generated node no component makes when attached (one that does makes it under a new id); canvas elements code added; **elements of a canvas's `source` file, which come back as the file has them** (an edit made before the capture is lost too); the scene's root node and its own fields.

**One scene from another manager** (`CaptureScene`, `RestoreByName`; `Scene/SceneCatalog.h`): a freshly loaded manager's scene goes over the live scene of its name; release that manager first, since the nodes keep its ids. The Stop's two events bracket it, the ledger forgets the old nodes, and a history bound to that scene drops its steps and counts as saved.

**The trial** of the scene history (`OpenTrial` / `DropTrial`, contract in `SceneEditHistory.h`) keeps the edits of a Play apart. `SceneEditHistory::Version()` never answers a value twice, trials included.
