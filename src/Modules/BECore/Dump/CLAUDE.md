# State dump

A dump is a file of one moment of a running app, for a person or an agent to return to it. It is not a save (`Save/CLAUDE.md`): a save is the app's own schema and outlives versions, a dump holds engine internals and dies with the build.

## Files

| File | Holds |
|------|-------|
| `StateDump.h` | `StateDump` (app, unsaved rows, `body` with one element per part), `StateDumpError` and its kinds, the format version, the caps, the extension |
| `StateDumpFile.{h,cpp}` | the writer and the reader: the envelope, the only code that knows the file |
| `SceneDump.{h,cpp}` | the `<scenes>` part: capture and the detached read (`SceneDump`) with its apply over the live scenes |
| `RunDump.{h,cpp}` | the `<clock>`, `<uiVars>` and `<uiWindows>` parts, the same way (`RunDump`) |
| `AppDump.{h,cpp}` | `CaptureStateDump()` and `LoadStateDump()`: all parts together, the `<app>` part and the rows of what is not saved |
| `RngState.{h,cpp}` | `WriteRng()` / `ReadRng()`: a generator in a run state |

Tests: `tests/BECore/StateDumpFileTest.cpp`, `tests/BECore/StateDumpSceneTest.{h,cpp}`, `tests/BECore/StateDumpStateTest.cpp`, `tests/BECore/StateDumpPlaybackTest.cpp`, `tests/BECore/StateDumpScriptTest.cpp`, `tests/BECore/StateDumpControlTest.{h,cpp}`, `tests/BECore/Physics/StateDumpPhysicsTest.cpp`; fuzz target `StateDump` (`tests/Fuzz/CLAUDE.md`).

## Control methods

`state_dump {path}` to `{app, path, unsaved: [{what, why}]}` and `state_load {path}` to `{app, unsaved}` (`Apps/StateDumpControl.h`, the module above this one that knows the active app). After a load the app goes on from the dumped moment. The answer of `state_load` adds a row to the file's when a node could not be made or the app did not take its state. A linked browser page answers both `unsupported` (`.claude/rules/control-web-link.md`). The path is any path of the host, as for `record_start` (`.claude/rules/apps-replay.md`): the API is a loopback tool of the person at the machine.

| Code | When |
|------|------|
| `invalid_params` | no `path`, or one that names no dump file; `state_load` while a session or a scenario is recorded, whose entries follow from each other |
| `not_playing` | the scenes are edited: a dump is of a running app |
| `no_active_app` | no app is active |
| `dump_version` | `VersionMismatch` ("One build reads it") |
| `dump_invalid` | any other file the reader or the load refuses; the app is untouched |
| `dump_failed` | the disk: the file cannot be read or written |

On the real clock a request is served inside a frame, after the clock has moved and before the scenes have, so `state_dump` answers when that frame has ended and the two agree. On the manual clock no frame is in progress and the answer is immediate.

The editor's `play.saveState` and `play.loadState` (App menu, `editor_command`) post these two methods (`Widgets/EditorLayout/EditorPlayCommands.h`). A page and a phone do not offer them.

## The file

XML, so that a person and an agent can read it: `<stateDump version app engineVersion contentVersion>`, then `<unsaved>` with a `<row what why>` for each thing the dump does not hold, then the parts of the state. Both directions take only a name ending in `.state.xml`, so no dump is written over another file of the machine.

## One build reads it

The reader takes a dump of the same format, engine version (exact), content version and app, and answers `VersionMismatch` for any other. The state is component fields as the classes are today: nothing migrates it.

## What a reader trusts

Nothing: the file may be edited or damaged. The size is checked before the file is read and the nesting before anything recurses over it; the envelope is exact (no unknown element or attribute, none twice); a refusal returns no part of the dump. A new part is added to the reader's list, and its own reader checks what is inside before the live app is touched.

## Scenes

Every loaded scene from its root node down, generated nodes included and those pending removal left out: each node in the form of a scene file, with every component field (the ones a file does not keep too) and, as `run-*` attributes, what no file holds (generated, spawned by a script, visible, draw key, editor flags). What a component holds outside its fields is its run state. A `<scene>` whose origin was shifted has it as `origin="x,y,z"`, set before its nodes are made (`Scene/Origin/CLAUDE.md`).

**A load** reads every part first, every node detached, and refuses the whole dump, the live app untouched, on any reader error (an attribute or element nothing reads is one; a value outside a field's `range` or a missing `required` field is not, since a live app may hold it), an unknown type, a second component on a node of a class that allows one (`IComponent::AllowsSeveral()`) or a scene that is not loaded. A bare `IComponent` is not an unknown type: it is what a content load makes of one, so it is in the dumps of a running app. Then it is a restart of the run (`Edit/CLAUDE.md`, "Play session"):

- The top-level nodes of the dumped scenes go and the authored ones come from the dump, so components are attached and make their own nodes as at a start.
- A generated node is **matched**, among the children of one parent, by name, class and ordinal: the node a component has just made takes the dumped values in place, so the pointer its maker holds stays good. One with no match is removed, a dumped one with no match is inserted, and siblings end in the order of the dump.
- Matching is a work list: each matched node takes its values and components and its components **start** (`StartRunState()`), then what a start made is matched, and only when nothing new appears are the missing nodes inserted, which repeats it for them. The dumped values are then written once more, since a start may write over them.
- On a matched node a component is written only where its text differs, field by field, with `OnPropertyWritten`; the n-th live component of a class stands for the dumped n-th, and components are added, removed and moved until the node has the dumped ones in their order.
- Taking over a run state may write fields (a seek of a clip writes its targets), so after the run states the dumped values of the matched nodes are written once more: where the two differ, the field of the dump wins, and a node a script spawned meanwhile that the dump does not hold is removed.

**What does not come back:** runtime ids (a load gives new ones), the own fields of a `Scene` (its origin does), state outside reflected fields that its component has no run state for, pointers into the removed objects, and canvas elements that code made or a `source` file holds. A node a C++ component makes after it is attached (in an update, in a handler) is made a second time unless its run state takes it back: the live component has made none when it is matched, so the dumped one is inserted. A field whose `load` of an empty value keeps what is there (an `Optional`) is not cleared on a matched node. A loaded scene the dump does not have is left as it is.

## Run state

A component writes it in `SaveRunState()`; the file has it as `<runState><component type=".." index=".."/></runState>` under the `<node>`, so the `<components>` elements stay the content form; `index` says which of the node's components of that type, from 0, and is left out for the first. The contract of the four virtuals is in `Scene/IComponent.h`.

- **Written after every node**, so what a component does while it writes shows in no element of another.
- **Read on the detached component** (`ReadRunState()`), strictly as a node is, before the live app changes: a run state of a component the node does not have (its `type` and `index`), two of one component, or one the component does not take whole refuses the dump.
- **Applied on the live one** (`ApplyRunState()`) once every node of every dumped scene stands, so it finds the nodes it made among those of the dump and can take them back.
- What a component cannot write it names in `RunStateNotes`: a row of `<unsaved>` with the scene, the node path and the type.
- **Animation player:** each layer's name, weight and time. The layers are started again, then sought, so no clip event, sound or callback before the time fires; a looping clip resumes to the precision of a `float` time. A weight fade is not held (a row).
- **Bindings:** the state and counts of each started machine, resumed with no enter action (`Bindings/CLAUDE.md`, "The component").
- **Skeleton and 3D animator:** the time of each track or layer, applied when the player exists (the first update at the latest); a `Play()` or `Stop()` before that wins over it. A cross-fade in progress is not held (a row): the layer goes on in its new clip alone.
- **Scripts:** whether the instance runs or an error stopped it, what `save` gave (`LuauHost`, `src/LuauHost/CLAUDE.md`, "State as data") and the state of `math.random`. A load calls `start` as the nodes are matched and `restore` in `ApplyRunState()`, outside the budgets of a frame, so what `start` does happens again: sounds, tweens, writes to `bagi.store`, the nodes it spawns (which take the dumped ones). Several scripts of a node get each its own state back, and start and update in their order on it. Rows name by script and node: no `save` and `restore`, a `save` that failed, a value left out, a script an error stopped.
- **World streaming:** which pieces are shown; a load makes them again at once (`Scene/Streaming/CLAUDE.md`, "State dumps").
- **Canvas with a `source`:** no run state, only a row: the elements come from the file again.
- **Physics bodies and characters:** their velocities (`Physics/CLAUDE.md`, "State dump"). The solver state is not held, and the pose is the transform's: free flight in a world of one unit a metre goes on bit for bit, while resting contacts, a spinning 2D body (Box2D's conversion of a turn is approximate) and other units are close, not bit equal.

## Clock, variables and windows

- **Clock** (`Time::State`): total time, frame count, the fixed-step remainder and step, the time scale. It is set **before** the scenes are applied, so a component that reads the time when attached reads that of the dump, and the frame in progress reads no delta and no fixed step. The frame count goes back with the rest: its readers (the control API's clock, the gaps of a recording) only report it or take differences, and nothing needs it to only grow. The reader bounds the step, so an edited file cannot make a frame run without end.
- **`UIVars` and `UIWindows`** are cleared and set **after** the restart, so what was written on the way (a component that is attached, a `ScenesRestoredEvent` handler) does not stay. Variables set by `UIVars::Publish` are content (`sheet.*`), not the run's: they are not in the dump and survive the load. No window events: the layers read the model.
- **The pause** is not in the dump: a load leaves it, pending steps included, as it was.

## The app's own state

`<app>` holds what `IApp::SaveRunState()` writes; an app without the hook has no such part and is a row instead (`Apps/CLAUDE.md`, "State dumps"). The load calls `IApp::LoadRunState()` last, through a strict reader. It reads into the live app, which has no detached form to try it on, so what is wrong there is a row and not a refusal.

## What is not saved

`CaptureStateDump()` names it in `<unsaved>`: a row with a count for what runs now (tweens that no run state starts again, sounds and music, delayed tasks) and a standing row for each kind of state no dump holds (`kStandingUnsaved` in `AppDump.cpp`), whether or not the app has any. A new part that saves one of them removes or narrows its row.
