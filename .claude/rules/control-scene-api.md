---
paths:
  - "src/Modules/BECore/Scene/SceneControl*"
  - "src/Modules/BECore/Scene/SceneLayoutApply*"
  - "src/Modules/BECore/Scene/SceneNodeControl*"
  - "src/Modules/BECore/Scene/SceneNodePath*"
  - "src/Modules/BECore/Scene/ScenePick*"
  - "src/Modules/BECore/Scene/Spatial/SceneClickControl*"
  - "src/Modules/BECore/Scene/SceneSaveControl*"
  - "src/Modules/BECore/Scene/SceneConfigWriter*"
  - "src/Modules/BECore/Control/ControlProperty*"
  - "tools/control/**/*"
  - "tests/BECore/SceneControl*"
  - "tests/BECore/SceneNodeControl*"
  - "tests/BECore/ScenePickControl*"
  - "tests/BECore/SceneClickControl*"
  - "tests/BECore/SceneSaveControl*"
---

# The scene by name over the control API (`scene_tree`, `scene_find`, `scene_get`, `scene_set`, `scene_set_node`, the node, component and list methods, `scene_snapshot`, `scene_put`, `scene_import_layout`, `undo`, `redo`, `history`, `edit_begin`, `edit_commit`, `edit_rollback`, `scene_pick`, `scene_click`, `scene_save`)

Additive to protocol version 2. `RegisterSceneControl` (`BECore/Scene/SceneControl.h`, registered by `CoreManager`) works on the **active scene**, asked on every request, in both run modes. `scene_find`, `scene_set_node`, the node methods, the component methods, the list methods, `scene_snapshot`, `scene_put`, `scene_import_layout`, `scene_pick`, `scene_click` and `scene_save` have registrations of their own over the same scene (`RegisterSceneFindControl` of `SceneControlFind.h`, `RegisterSceneNodeControl`, `RegisterSceneStructureControl` of `SceneControlStructure.h`, `RegisterSceneComponentsControl` of `SceneControlComponents.h`, `RegisterSceneListsControl` of `SceneControlLists.h`, `RegisterSceneSnapshotControl` of `SceneControlSnapshot.h`, `RegisterScenePutControl` of `SceneControlPut.h`, `RegisterSceneImportControl` of `SceneControlImport.h`, `RegisterSceneUndoControl` of `SceneControlUndo.h`, `RegisterSceneGroupControl` of `SceneControlGroup.h`, `RegisterScenePickControl`, `RegisterSceneClickControl` of `Spatial/SceneClickControl.h`, `RegisterSceneSaveControl`, each in the header of its name). The touch record these methods and apps feed: `control-activity.md`.

## Node paths (`Scene/SceneNodePath.h`)

The names from below the scene root down to the node, joined by `/`: `Board/Cell[2]`.

- Inside a name `\/`, `\[` and `\\` stand for the character; any other `\` is a bad path.
- A segment ending in an unescaped `[n]` is the n-th (from 0) child of that name; without it, the first. Brackets that hold no number are part of the name.
- A node with an empty name is an empty segment.
- Names are compared as text: reading a path interns nothing.
- Over `SceneNodePathLimits` (bytes, segments) a path is bad.
- A path names a place, not an object: after a node was added, removed or renamed it may name another node or none.

## Node ids (`Scene/SceneControlNode.h`)

The param `node` of every method that takes one, and `parent` of the node methods, is a path (a JSON string) or an id (a JSON integer, `SceneNode::GetRuntimeId()`). The JSON type alone tells them apart: `"7"` is the path of a node named `7`.

- An id names one node, not a place: it stays while the scene stays loaded, through adds, removes, moves and renames, and is never given to another node.
- It is not saved: a reloaded or duplicated node has a new one, and an id means nothing in another run of the program, so a scenario file names nodes by path.
- It is looked up below the root of the **active** scene. An id of no node there (a removed node or one under it, even while the program still holds it; a node of another scene; the root) is `node_not_found`.
- A `node` that is neither a string nor an integer of 1 or more that fits `int64` is `invalid_params`.
- A node too deep or long for a path is still reached by its id; the `node` of that answer is its whole path, which no request reads back.

## Authoring mode

While the program is authored, a client's new names may go into the `PoolString` pool, which never frees: new content needs names no file had yet.

- It is the **editor run mode** (a headless `--editor` included), asked on every request, so a switch of the mode takes effect at once. A registration with no `SceneAuthoringProvider` never has it.
- A new name is at most `ReaderLimits::kMaxPoolStringBytes` bytes (the readers refuse a longer one, so it would not load back) and holds no control character (below 0x20, 0x7F, or U+0080 to U+009F: an XML file does not give all of them back); the size of a request bounds how many one call brings. A refused call interns nothing.
- Outside it, and in the Play mode always, a scene method takes only a text the pool holds, else `interning`.
- It does not reach the app roots of `set_property` / `call_method`: their state is an app's, not content, and each root keeps its own `allowInterning`.

## Methods

While a person drags in the editor's viewport, a call that acts sees and writes the scene without the drag's values, so no step of it holds one; a method described `quiet` reads what the drag shows. The drag then goes on, and its next move writes what it drags, over a call's write of that too.

| Method | Params | Result |
|--------|--------|--------|
| `scene_tree` | `{node?, limit?}` | `{nodes: [{components: [type], id, layer, name, path}], origin?: {x, y, z}, scene, truncated, view?: {width, height}}` |
| `scene_find` | `{name?, component?, field?, value?, limit?}` | as `scene_tree`, without `view` |
| `scene_get` | `{node, component, index?, path?}` | with `path`: `{component, id, node, path, value}`; without: `{component, fields, id, live?, node}` |
| `scene_set` | `{node, component, index?, path, value}` | `{component, id, node, path, value}`: what the field holds after the write |
| `scene_set_node` | `{node, layer}` | `{id, layer, node}` |
| `scene_add_node` | `{name, parent?, index?, layer?, components?}` | `{id, node}` |
| `scene_remove_node` | `{node}` | `{id, node}` |
| `scene_move_node` | `{node, parent, index?}` | `{id, node}` |
| `scene_rename_node` | `{node, name}` | `{id, node}` |
| `scene_duplicate_node` | `{node, name?, count?, step?, columns?, rowStep?}` | `{id, node}` of the first copy; with `count` also `copies: [{id, node}]` |
| `scene_add_component` | `{node, type}` | `{component, id, index, node}` |
| `scene_remove_component` | `{node, component, index?}` | `{component, id, node}` |
| `scene_move_component` | `{node, component, index?, to}` | `{component, id, index, node}` |
| `scene_list_insert` | `{node, component, index?, path, at?, type?, value?}` | `{at, component, id, node, path, size}` |
| `scene_list_remove` | `{node, component, index?, path, at}` | `{at, component, id, node, path, size}` |
| `scene_snapshot` | `{node?, depth?}` | `{id, node, scene, snapshot, truncated}` |
| `scene_put` | `{node, snapshot}` | `{added, changed, id, node, removed: [{components, id, path}], removedComponents: [{id, path, type}], scene}` |
| `scene_import_layout` | `{file, parent?, name?}` | `{added, changed, id, kept, node, skipped: [{name, reason}], updated}` |
| `undo` | `{steps?, document?}` | `{applied, canRedo, canUndo, count, dirty, dropped, position, scene}`; of a document `{applied, canRedo, canUndo, count, dirty, document, dropped, position}` |
| `redo` | `{steps?, document?}` | as `undo` |
| `history` | `{limit?, document?}` | `{canRedo, canUndo, count, dirty, group, position, saved, scene, steps: [{applied, author, index, label}], truncated}`; of a document the same with `document` in place of `group` and `scene` |
| `edit_begin` | `{label}` | `{author, label, scene}` |
| `edit_commit` | none | `{canRedo, canUndo, count, dirty, label, position, recorded, scene}` |
| `edit_rollback` | `{force?}` | `{canRedo, canUndo, count, dirty, dropped, label, position, restored, scene}` |
| `scene_pick` | `{x, y, view?}` | `{hit, id, node}` |
| `scene_click` | `{node, button?, which?}` | `{consumed, id, node, outputX, outputY, takenBy}` |
| `scene_save` | none | `{file, notes, persistent, problems?, scene, notesStale?}` (`notesStale`: `project-notes.md`) |

`scene_tree`, `scene_find`, `scene_get`, `scene_snapshot`, `history` and `scene_pick` are quiet (not in the activity journal), the writes (`scene_set`, `scene_set_node`, the node, component and list methods, `scene_put`, `scene_import_layout`, `undo`, `redo`, `scene_save`), the three `edit_*` and `scene_click` are not.

- `scene_tree` lists depth first, a parent before its children; with `node` that node and what is below it. `limit` is 1 to `kMaxTreeNodes` (default `kDefaultTreeNodes`). `truncated` says nodes are left out: the limit, or a node deeper or longer than a path may be (so is a `node` given by id that is one). Every listed `path` and `id` names its node. `view` is the **default** view of the scene in scene units, whatever variant is active; a scene with none has no member. `origin` is there only for a scene whose origin was shifted: every position the API says is counted from it (`Scene/Origin/CLAUDE.md`).
- `scene_find` lists the nodes of the whole active scene that meet **every** criterion given, with the entries, the order, `limit`, `truncated` and `origin` of `scene_tree` (one listing, `SceneTreeListing`); generated nodes are searched too (a read), and a node with no match is no entry while its children are still looked at. `name` is a text the node's name contains (case-sensitive, compared as text, nothing interned); `component` is a type name the node holds (exact, as `scene_get` takes it); `field` with `value` (both, and `component`) is a property path of one component of that type whose value equals `value`: a number equals a number of any width (`3` finds a float `3.0`), a string a string, a bool a bool, with no coercion between kinds, and a component without that path does not match. No criterion, `field` without `value` or `component`, a member that is none of the five, or a `value` that is no scalar is `invalid_params` (the first points at `scene_tree`), a malformed `field` `invalid_path`.
- `component` is a type name (`TransformComponent`); `index` picks among several of that type on one node, from 0.
- `path` of `scene_get` and `scene_set` is a property path as in `get_property` (`color.r`, `viewWidth`; a transform's `rotation` is a quaternion, an object of `x y z w`; `scene_set` also writes it whole in degrees, "Writing") with its rules (`Reflection/CLAUDE.md`, "Reflection methods"); `fields` is every reflected field of the component as saved. The saved form may name a member flat that a path nests: a UI element saves its style as attributes (`width`), and the path goes through `style` (`elements[0].style.width.value`, `.unit`). To `scene_get` the flat name is `not_found`, whose message names the path; `scene_set` takes it ("Writing").
- `live` is what a component has reached at run time where its fields do not say it (`IComponent::WriteLiveMember`). A `RigidBodyComponent` answers `{angularVelocity: {x, y, z}, awake, linearVelocity: {x, y, z}}` while its body exists and is switched on; a component with nothing to add has no member. A snapshot has none, since it goes back through `scene_put`.
- An answer names the node both ways, `id` and the string `node`: the text of a request by path, the node's path now for a request by id.

## Writing (`scene_set`)

- The value rules and refusals are those of `set_property` (`type_mismatch`, `out_of_range` with a field's `range`, `read_only`, `hidden`), and a text with a NUL byte is `out_of_range` (XML would cut it there); a refused write changes nothing and reports nothing. It writes one field, a leaf or a whole value (below); nodes, components and list elements are added and removed by their own methods, and the layer of a node is `scene_set_node`'s.
- **Whole values** (`SceneControlSetPlan.h`): a path that ends at a UI length, a colour (a plain `Color` of a component too) or the corners of a box takes the text a UI file holds (`UI/UIValueText.h`), a length and the corners also a number; a three-component vector (a script's `vector` field too) takes "x,y,z". Its leaves are one step, and `value` answers the canonical text. A value it cannot take is `type_mismatch`, whose message gives the spelling (for a theme token `@name`, `scene_put`). `scene_set` of a whole vector of two or four, `Quatd` or rect is `type_mismatch`, whose message names the members it wants; of another struct `not_a_value`.
- **Reading a struct** (`ReadSceneValue`): `scene_get` of a whole value answers the text above; of a vector, a quaternion or a rect (a field held by value, or an element of a list of them) `value` is an object of its members (`rotation`: `x y z w`). A list, a map and any other struct are `not_a_value`.
- **Turns** (`Control/DegreeTurn.h`): a path that ends at a `Quat`, told by the type, takes a number (degrees about Z) or a text "x,y,z" (the inspector's angles), one step; `value` answers the angles as a text, rounded. `scene_get` answers the quaternion by its members.
- **Flat names:** a member of a canvas element that its path lacks is looked for under `style`, then `box` (`elements[0].width`), and `path` answers the full one. `scene_get` and `doc_set` take the full path only.
- **References:** a path that ends at a node or component reference (a `NodeRef`, a `ComponentRef`, a script's `node` field or an element of its `nodes`) takes a reference text that resolves from the component's node (`Scene/CLAUDE.md`, "Object references"), else a node path; an integer is a node id; `""` clears. `value` answers the reference text. A target that lacks an id is given one in the same step, so an undo takes back both; a write to a generated node's component has neither step nor refusal of the target. Refused with nothing written and no id given: `not_found` (no such node, the scene root, a node without the class a `ComponentRef` names, or no text reaches it from there), and, for a path or an id, `generated_node` (a generated target) and `read_only` (a locked one, as the inspector's picker). A reference text that resolves is written as it is, whatever its target. `doc_set` of the scene takes the reference text only.
- `enabled` is the one hidden field it writes: `true` or `false` (else `type_mismatch`), through `IComponent::SetEnabled`, then as any successful write; `scene_get` reads it (`Scene/CLAUDE.md`, "Component lifecycle"). `false` for a component that cannot be disabled (`IComponent::CanBeDisabled`) is `read_only`, unless it is off already; `scene_put` and a `doc_set` of a scene or node file refuse the same.
- A name field (`PoolString`) takes a text the pool already holds (a known sprite, action or path, or `""`); a new one only in the authoring mode ("Authoring mode"), else `interning`, whose message says why.
- The editor's Locked and Hidden flags do not stop a write (a locked node is only refused as the new target of a reference): they are the human editor's own state, and the method also works in the Play mode.
- A successful write calls `IComponent::OnPropertyWritten(<top-level field>)` and reports a touch of the node with the component and that field (`control-activity.md`). It is **one step** of the scene edit history (`CoreManager::GetSceneEditHistory()`, `Edit/CLAUDE.md`) that joins no other, labelled `Set <field> of <Type>`: an undo takes it back, with the unsaved mark. The value held already is no step; a change the history cannot capture marks the scene unsaved until a save. Like `doc_set` of the scene it sends no `SceneEvents::SceneNodeEditedEvent` for an authored node: the Scene Editor would mark a change no undo clears.
- A node that is generated, or below a generated one (Save leaves it out), is written with no step and no mark, and sends `SceneNodeEditedEvent`, which the Scene Editor ignores for it.
- A component rebuilds what it keeps from a field there: the sprite renderer its texture (`spriteId`, `texturePath`; a `texturePath` written while `spriteId` is set is replaced by the sprite's, which the answer shows), the audio source its clip (`clip`), a canvas its layout (`elements`). A component of an app overrides it for what it caches.
- **Only at the next load** (after a save): a canvas's `source` and `variants` (a list edit of `variants` too), and anything a component reads in `Initialize()` or `OnAttached()` alone.

## Writing what a node holds (`scene_set_node`)

- `layer` is the node's draw layer, an `int32`. It goes through `SceneNode::SetLayer()`, which a write of the reflected field would bypass, leaving the draw order stale.
- The step (labelled `Set the layer of <name>`; an undo puts the draw order right too), the event, the unsaved mark, the generated node and the editor's flags are as for `scene_set`; a layer the node holds already is no step. It reports a touch of the node as a whole.
- A node's name is `scene_rename_node`'s ("Editing the node tree").

## Editing the node tree (`scene_add_node`, `scene_remove_node`, `scene_move_node`, `scene_rename_node`, `scene_duplicate_node`)

- Each change is a step of the scene edit history (`CoreManager::GetSceneEditHistory()`, `Edit/CLAUDE.md`): an undo takes it back with the same ids, and the unsaved mark is its `IsDirty()`. After it comes `SceneEvents::SceneStructureEditedEvent`, never `SceneNodeEditedEvent`: for that one the Scene Editor marks a change outside the history, which no undo clears.
- A refused call changes nothing, records no step, reports no touch, sends no event and interns nothing. A call that changes nothing (the same name, the same place) succeeds with no step and no event.
- The editor's Locked and Hidden flags stop nothing, as for `scene_set`.
- `parent` names a node, or is `null` for the scene root. `scene_add_node` takes the root without it too; `scene_move_node` requires it, so that an omitted member never sends a node to the top level.
- `index` is a place among all children of the parent (generated ones count): an integer of 0 or more, clamped to their number, the last without it. `scene_move_node` counts it after the node left its old place (`Scene::MoveNode`).
- `name` is 1 to `SceneNode::kMaxNameBytes` bytes, not all spaces, with no control character; namesakes are allowed. One the pool lacks goes in only in the authoring mode.
- `generated_node`: the node, the new parent, or a node above one of them is generated (`SceneNode::IsGenerated()`), so a save would leave the edit out.
- `scene_move_node` writes anew, in the same step, the references the move would break; one that cannot be written makes the move `invalid_params`, naming holder and field.
- A move into the node itself or below it, and a change that would make the tree deeper than `SceneNodePathLimits::kMaxSegments`, are `invalid_params`.
- The `node` of the answer is the node's path after the change; for a removal, the one the request named it by (as `scene_get` answers `node`).
- `scene_add_node` with `layer` (an `int32`, else `invalid_params`) and `components` (entries as `scene_snapshot` writes them) makes the node with them as **one step** labelled `Add <name>`. The components are read as `scene_put` reads those of a new node ("Putting a snapshot back"), with its codes (`bad_snapshot`, `unknown_type`, `component_exists`, `read_only`, `hidden`, `interning`; the place in a message starts at `components[n]`); a refused one leaves no node. Only the authoring mode interns the names they bring, after everything else passed.
- `scene_duplicate_node` copies the node with everything below it right after it (`SceneEditHistory::DuplicateNode`, `Scene.h`) and answers the **copy**; one step labelled `Duplicate <name>` that an undo takes back and a redo restores with the same ids. The copy is called `Name (copy)`, `Name (copy 2)` and so on (a name the engine makes from the original's, so it may enter the pool in the Play mode too). With `name` (the rules of `scene_rename_node`) every copy is renamed to it inside the same step. Refused with no trace: the root and a node not found `node_not_found`, a generated node or one below it `generated_node`, a missing `node` `invalid_params`. It is a write of the gate of "Edit groups" and joins the group of its owner.
- `count` (1 to `SceneControlLimits::kMaxCopies`) makes that many copies, which stand after the node in their order, all in the one step, with a touch each. `step` `{x, y, z?}` is added to the `TransformComponent` position of the node for each next copy, so the node is the first of the row; a node without that component is `invalid_params`. `columns` with `step` and `rowStep` (all three or neither of the last two) fill a grid row by row, the node in the first cell. The answer's `id` and `node` are the first copy's, and `copies` (only with `count`) lists all, by the paths they have once all are made. An axis of `step` or `rowStep` outside the range of a `float`, or a row or grid that would give a copy a non-finite position, is `invalid_params` and makes no copy.

## Components (`scene_add_component`, `scene_remove_component`, `scene_move_component`)

- The history, the event, the refusals that leave no trace, the editor's flags and `generated_node` are as in "Editing the node tree".
- `type` is a name of the component factory (`list_types` with `base` `IComponent` and `creatable`), looked up and never interned; else `unknown_type`. The component comes with its default fields, which `scene_set` then writes.
- A node that holds the type already is `component_exists`, unless the type allows several (`IComponent::AllowsSeveral()`: `ScriptComponent`): the history would replace the component, and an add destroys nothing. The answer's `index` is the new component's among its type.
- `component` and `index` name a component as in `scene_get`. A removal and a move take another `index` than 0 only for a type that allows several (`invalid_params`; a file may hold two of another type).
- `scene_move_component` gives the component the place `to` among those of its type (required, from 0, `invalid_params` past the last; 0 for a type that allows one), in one step labelled `Move <type> of <node>`; its place among the other components is that of the one it takes the place of. Scripts of a node run in this order. `index` of the answer is `to`; the place it holds already is no step and no event.

## List elements (`scene_list_insert`, `scene_list_remove`)

- The history, the event, the refusals that leave no trace, the editor's flags and `generated_node` are as in "Editing the node tree".
- `component` and `index` name a component as in `scene_get`. `path` is a property path that **ends at** the list: a sequence of values or of objects (`elements`, `elements[0].children`, `elements[0].components`, `variants`); a map is `not_a_list`.
- `at` is a position from 0. An insert takes one up to the size and the end without it; a removal requires it.
- A list that holds `ReaderLimits::kMaxArrayElements` elements takes no insert (`out_of_range`): the readers refuse a longer one.
- Without `value` the new element has default values, which `scene_set` then fills where a path reaches them (no path reaches into a variant). A list of objects of several classes takes `type`, a class of its factory (a canvas: a UI element, or a UI component for `components`), looked up and never interned; every other list takes none. A UI element holds one component of each class. A canvas list asked without one says so and names the `list_types` base (`type_mismatch`).
- `value` is the new element as `scene_snapshot` shows it, for a list of a canvas's element tree (`elements`, `...children`, `...components`); for another list it is `invalid_params`, which names `scene_put`. It is checked as an element `scene_put` makes anew (`bad_snapshot`, `component_exists`, `interning`) and goes in as one step. Its `type` may stand for `type`; two that differ are `invalid_params`.
- `scene_list_insert` takes no other member (`invalid_params`, which lists them all); a `null` member reads as absent.
- Only a `value` interns, the names its element brings, and only in the authoring mode, after everything the insert can be refused for: the load that fills the pool is last. `scene_list_remove` never does.
- An undo of a removal brings the element back with its fields and what is below it; an element that is an object comes back as a new one.

## Snapshots (`scene_snapshot`)

A node and what is below it as exact JSON: what a save would keep, with runtime ids.

- `node` absent or `null` is the scene root, answered as `id: 0` and `node: ""`.
- Every object has its keys in byte order; numbers and enums are written as the generated `WriteJson` writes them.
- A node entry: `{children?, components, id, instanceId?, layer, name, refId?, sourceRef?, type?}` and the own fields of a `SceneNode` subclass. `type` only for a subclass, `sourceRef`, `refId` and `instanceId` only when not empty. The root's entry is `{children}` alone.
- A component entry: the factory shape of `Reflection/CLAUDE.md`, "JSON shapes of the reflection pair": `type`, `enabled` and every field, without those the component does not save (`IComponent::IsFieldSaved`). A canvas is whole inside its component entry.
- Generated descendants are left out, as a save leaves them out; the node asked for is written even when it is generated.
- `depth` is the node levels below the named node (0: that node alone), all without it; canvas elements are no nodes. A node whose children were cut has no `children` member, one with none has `children: []`; `truncated` says some were cut.
- **Equality:** the snapshot after `scene_save` and a reload equals the one before but for every `id`, for the `sourceRef` of an instance that Save writes inline and, while the scenes are edited, for what only a draw wrote ("Saving").
- **Whatever is answered can be sent back:** `snapshot` is at most `SceneSnapshotLimits::kMaxBytes` and nests at most `SceneSnapshotLimits::kMaxNesting` levels, so a request holds it. Over either the call is `snapshot_too_large`, whose message says to pass `depth` or a deeper node; nothing is cut silently.
- A saved field under a name the entry uses itself (`type` of a component; `id` or `type` of a node subclass) fails the call with `internal_error`, which names it.
- Code writes the same entry with `WriteSceneNodeSnapshot` / `WriteSceneRootSnapshot` (`SceneControlSnapshot.h`), under no limit but the depth of the writer.

## Putting a snapshot back (`scene_put`)

Makes a node and what is below it match an entry of the snapshot shape: read, edit the JSON, put it back.

- `node` is required: a path, an id, or `null` for the scene root. The `id` of the top entry is ignored. The answer names the node as it is afterwards (`id: 0`, `node: ""` for the root); `added` lists the ids of the new nodes, a parent before its children, in the order of the snapshot.
- A member a **node** entry leaves out stays as it is; a list that is there is exact.
- A **component** entry, a canvas element and a UI component are whole objects: each becomes what a load of the entry gives, so a field left out gets its default (the flat styles write only what is not one).
- A `Quat` member of a changed, added or new entry also takes the degrees of `scene_set` ("Turns"): the reader of a put is told to (`JsonDeserializer::SetDegreeTurns`), no other is.
- What the client changed is the difference between two loads, of the live node's own entry and of the given one; an entry that is JSON-equal to the live one is not loaded at all. So a value a file loaded out of range stays until the client writes another, and so does a field the given entry does not save (`IsFieldSaved`).
- **What it took out** is named: `removed` every authored node that leaves, a removed one and what is still below it, parents first, with the types of its components; `removedComponents` those taken off nodes that stay. Both are always there, `[]` for none; a node the snapshot moved is in neither. The paths are those before the write. UI elements and UI components of a canvas are not listed.
- **`children` of a node:** an entry with an `id` is that node, an authored one anywhere below the target, and moves it here if it was elsewhere; an entry without is a new node. An authored node under a list that is there which no entry names is removed with what is still below it. Generated nodes are neither listed nor removed. An id of no authored node below the target is `node_not_found`; an id twice, and the target's own below it, are `bad_snapshot`.
- **A new node** needs a `name`; `type` is a name of the node factory (`unknown_type`), a plain node without; it takes the own fields of its subclass, `components`, `children` (new nodes and existing ones alike) and no `sourceRef` but an empty one.
- **`components` of a node** are matched by type and by their order among those of the type. One that matches none is added at its place, one that no entry matches is removed; those that stay keep their order (`bad_snapshot`, the message names `scene_move_component`). A second of a type that allows one is `component_exists`; where a file gave a node two of such a type, their number cannot change (`bad_snapshot`).
- **A type that allows several** (scripts): an entry is the first unmatched component with the same `script`, looked for from those already matched on; an entry left over takes a free one between its neighbours' places (so a changed `script` is a write of the field), else it is new.
- **The element tree of a canvas** (`elements`, an element's `children` and `components`): a list with as many entries as now, each of the class of the one at its place, is written in place, renames included. Otherwise the entries at both ends that are JSON-equal to the live ones keep their objects and those between are removed and made again from the snapshot: an edited element there is a new object. A map, a list of values, a variant or an optional of any component is a field and written as one.
- **What a put makes anew** (a node, a component, an element, a UI component) is loaded as a file's would be, with no finding of the reader allowed (a `bad_snapshot` names the findings, up to a few per entry and a few faulty entries or node members, each as `place: what is wanted; what was given`, joined by ` | `); every value that differs from a new object of the class is a write under the rules of `scene_set`. A value the XML of the edit history cannot hold and a node taken deeper than `SceneNodePathLimits::kMaxSegments` are `bad_snapshot`. So is what a load of a changed element list would drop or make up without a word: an entry that is no object or says `enabled: false`, a UI component without `type`; a second UI component of a class on an element is `component_exists`.
- **References follow a moved node**, as for `scene_move_node`: those a move would break are written anew in the put's step, so the snapshot after differs in those texts too. A reference field the put writes keeps the client's text. One that cannot be written makes the whole put `invalid_params`, naming holder and field.
- Writes are in place: the nodes, components and elements that stay are the same objects, moved nodes too. A field a component reads only when it is made (a canvas's `source` and `variants`) shows after a reload.
- The rules of `scene_set` hold at any depth of a value: types, `range`, `readonly`, `hidden`; `enabled` is the one hidden field a client writes. Names new to the pool go in only in the authoring mode; node names and `generated_node` (the target or a node above it) are those of the node methods.
- **All or nothing:** the whole put is checked before the first write. A refused call leaves no trace, as in "Editing the node tree"; in the authoring mode, what is refused only once two new names differ (the keys of a map, a protected name field that was empty) may leave them in the pool.
- A write that still fails past those checks (code that answered a written field moved or removed a node) is `internal_error`: what went in stays, as one step, with its touches and its event.
- A put that changes something is **one step** of the scene edit history and sends one `SceneEvents::SceneStructureEditedEvent`. One that changes nothing succeeds with `changed: false`, no step, no event and no touch.

## Importing a layout (`scene_import_layout`)

Makes the nodes of a layout `.glb` in the active scene, for a level laid out in Blender whose pieces are models of their own. What the file may hold, and what of it is refused or skipped: `Model/CLAUDE.md`, "Layouts".

- `file` is a virtual path under `assets/` ending `.glb`, never a path of the machine. `parent` is as `scene_add_node` takes it. `name` (the rules of `scene_rename_node`) names the **layout root**, the file's stem without it.
- The layout root is the child `name` of `parent`, made with an identity `TransformComponent` when absent. The file's nodes go below it with their hierarchy, each with a `TransformComponent` of the file's position, rotation and scale.
- A node's model is `extras.model`, else its name without a suffix `.<3 or more digits>`: the path below `assets/models/` without `.glb`, else a file stem only one model has (`SceneLayoutApply.h`). A path is never built from the file's text. Found, the node gets a `ModelRendererComponent`; not found on a node with a mesh or `extras.model`, a `skipped` line, and the node is made all the same. A node with neither and no model is a group.
- A camera becomes a `Camera3DComponent` (field of view, near plane, far plane when given), a light a `DirectionalLightComponent`, `PointLightComponent` or `SpotLightComponent`: the file's linear colour as sRGB, the intensity as is, the range when given, the spot angles as full cones in degrees, kept above 0 and below 180. No other field is written.
- **Importing again** updates by name. A node of the file is the authored node of its name anywhere below the layout root; of several, the one under the node its file parent matched, else the first depth first; a generated node never. A matched node moves under the file's parent, the components the file gives are added where it lacks them and their given fields written, over an editor's change of those too: the file is the source of the layout.
- **Never removed:** a node, a component. **Never written:** a name, a layer, a field the file does not give (shadows, ambient, `materialPath`, a range or far plane it lacks), the layout root and its transform. A matched node whose model or light type the file no longer gives keeps the component and gets a `skipped` line.
- An unchanged file records no step (`changed: false`, the redo tail stays).
- **References follow a moved node** as for `scene_put`, in the import's step; one that cannot be written makes the import `invalid_params`.
- Every refusal is found before the first change. The import is one step labelled `Import layout <name>`, or part of the caller's open group, with one `SceneStructureEditedEvent`; its touches are those of `scene_put`.
- The answer names the layout root (`id`, `node`) and lists paths as they are after the call: `added` every new node, the root included, parents first; `updated` the matched nodes that were moved or written; `kept` the authored nodes below the root that no node of the file is (deleted in the file, or made in the editor). `skipped.name` is the node's name in the file, empty for what belongs to the whole file.
- The content is not checked: `content_validate` is the caller's step.

## Undo, redo and history (`undo`, `redo`, `history`)

The edit history of the active scene, the one Ctrl+Z of the editor uses (`Edit/CLAUDE.md`, "The scene history"): a step of a client is taken back as one of the inspector. Both run modes, no editor lock, no `generated_node`, no touch report (`SceneEditAppliedEvent` carries the node for whoever shows it). While a Play trial is open the trial's history is the one answered.

- `steps` is an integer from 1 to `CommandHistory::kMaxSteps` (default 1), else `invalid_params`. It applies as many steps as the stack allows in one jump, so one `SceneEditAppliedEvent`. A `scene_snapshot` after an `undo` of what a client wrote equals the one before it, runtime ids included.
- **Nothing to apply is no error**: `applied: 0`. So is a history bound to another scene (the scene was not edited through it: nothing is bound or changed, the answer has no steps). While an edit group is open `undo` and `redo` are `edit_open` ("Edit groups"). No active scene is `no_scene`.
- `applied` counts the steps moved over; `dropped` says one no longer fitted the scene (a node it names is gone) and was skipped while the rest was taken back, with a warning in the log. `dirty` is `SceneEditHistory::IsDirty()` of that scene, what its row in `editor_state` reads, so it is false again after an undo back to the saved point.
- `history` lists the newest `limit` steps (1 to `kMaxSteps`, default 50), oldest first. `index` counts from the oldest step held (0), `applied` is `index < position`, `saved` the saved position or `null` (no step leads back to it), `truncated` that older steps are left out. `group` is `null` or `{author, edits, label, owner}` of the open edit group of the active scene (`edits` the commands held, `owner` the client id). A step of `ComponentEditCommand`s adds `component`, `node` (the path of the first edit's node, absent when no node of the scene has that id now) and `edits: [{path, before, after, truncated?}]` (the values as the file form writes them; the first `kMaxHistoryEdits` of that node and component, `editsOmitted` every other edit of the step; each value cut at `kMaxDescribedValueBytes`, `truncated: true` then); a step of another kind and a document's step have `author`, `index`, `applied` and `label` only. It reads and binds nothing.
- **The author** of a step is the client name of `client_hello` at the time of the write, `client <id>` for a client that never named itself, `editor` for an edit with no call running (the inspector, a gizmo). It is client text: shown as it is, never interned.
- **`document`** (an id of `editor_state` / `doc_list`) points the three methods at a document with a history of its own: a config, the sprite library, a screen or a node file (`control-document-api.md`). Left out, or the id of the active scene's document (`scene:<name>`, another scene's is `unknown_document`), it is the scene as above, in both run modes. A value that is no string is `invalid_params`; any other id needs the Editor run mode and has the codes of the `doc_*` methods (`not_editor`, `unknown_document`, `unsupported_kind`), and a document that keeps no history is `not_editable`.
- **Of a document** `steps` and `limit` are as above and one `undo` / `redo` is one jump of that document's history; nothing to apply is `applied: 0`. `dirty` is the `dirty` of its `doc_list` row after the call, `dropped` that a step no longer fitted. `history` has no `group` (groups are the scene's), and an empty `author` (a step of the editor's own UI) reads `editor`; a step of a client's `doc_set` has the client's name as for the scene. A node file or screen takes in a change of its file on disk first, which drops its steps, so what is answered is what the file left (a file that is gone or does not load: `not_editable`). The config's history is the one that Ctrl+Z in an editor of the config and the History panel use, so a client's undo and the person's take back the same step.

## Edit groups (`edit_begin`, `edit_commit`, `edit_rollback`)

A client's writes between `edit_begin` and `edit_commit` are **one step** of the scene edit history, and `edit_rollback` takes them back so that a `scene_snapshot` after equals the one before, runtime ids included. For a model that tries a change, or a tool that must not leave half of one. Both run modes.

- **One group at a time, owned by a client.** The history keeps the owner (the client id; 0 for code), the `label` and the author, asked when the group opens: the step is the opener's whatever edit comes first. `edit_begin` while any group of the active scene is open is `edit_open`, whose message names the owner and the label (client text, never a format). Groups do not nest for clients.
- **`label`** is required: 1 to `SceneControlLimits::kMaxEditLabelBytes` (128) bytes, no control character, else `invalid_params`. It is what `history` lists, so there is no default. Client text, never interned.
- **Another client's write is refused with `edit_open`** by a call gate (`ControlService::SetCallGate`) that also covers the nested calls of a `batch`: `scene_set`, `scene_set_node`, the node, component and list methods, `scene_put`, `scene_import_layout`, `artgen_accept` and `doc_set`, `doc_put`, `doc_list_insert`, `doc_list_remove` of a document of kind `scene` (the three newer ones are `not_editable` there once past the gate); the same four of any other kind, or with a `document` that is missing or no string (its handler says `invalid_params`), pass. The list sits in `SceneControlGroup.cpp`: a new method that writes the scene, or a document the scenes read, is added there. The owner's writes go in and join the group.
- **Refused to everyone, the owner too:** `project_restore` (`control-editor-api.md`); `scene_save`; `doc_save` of a document of kind `scene`, `nodeFile` or `uiDocument` (a saved node file or screen is taken in by the scenes, which drops the group, for a screen with the steps), shown or not; `files_apply` (it takes such files in); `asset_delete` (it looks for references in saved files only, not in what the group wrote); `undo` and `redo` with no `document` (a non-string reads as none) or a scene's. An undo would take back what the group's commands address, and a save would write a state a rollback then takes away. `undo` / `redo` of another kind of document pass: a group covers the scene's history only, and a client that must take back its writes to the other documents uses `undo {document}`. Reads (`scene_get`, `scene_snapshot`, `history`, `editor_state`, ...) are open to all and show the state in progress.
- **`editor_command` falls under the rule of its row** (`EditorCommand::sceneGroup`): a row that saves, takes back, or may drop the group by taking a content file in or removing one (`scene.save`, `file.saveAll`, `config.save`, `stringTable.save`, `fileChanges.apply`, `assetBrowser.confirm`, `edit.undo`, ...) is refused with `edit_open` to everyone, the owner too; a row that writes the scene or changes which scene is open is refused to every client but the owner. A person's button, menu and hotkey are no control call and are not refused.
- **Code that is no control call joins the group:** the inspector, a gizmo and `InstanceOverrides::Revert` cannot take a refusal, so their edits are in the group and a rollback takes them back too.
- **`edit_commit`** by the owner ends the group: one step with the label, authored by the opener, or none (`recorded: false`, the redo tail stays) when nothing changed. By another client it is `edit_open`.
- **`edit_rollback`** by the owner undoes the group's commands in reverse and drops it: one `SceneEditAppliedEvent`, no step, and the steps, the redo tail and the saved point stay. `restored` says the group held a command. A command that no longer fits is dropped with the history's warning (`dropped: true`) and the rest is taken back. By another client it is `edit_open` unless `force: true`, which takes over an abandoned group (a local client has no disconnect); a bad `force` is `invalid_params`.
- **No group open** is `no_edit` for commit and rollback, also after the group ended on its own (below).
- **Unsaved mark:** while the group holds a command `dirty` is true and `Version()` has moved, so the Save button and `editor_state` follow; after a rollback `dirty` is what it was. A save by the editor's button meanwhile (the gate cannot stop it) makes the group's end mark the scene changed outside the history.
- **A connection that closes inside its group rolls it back** (a client end hook, on the main thread before the requests behind the notice). Requests of that connection that run after the close are ordinary writes, but `edit_begin` among them is `no_client`: the hook has run already, so the group would have no owner (a `batch` stops there). A local client has no disconnect: use `force`.
- **What ends a group on its own:** a Play (and its Stop) ends it as a commit, so a later `edit_commit` is `no_edit`; `edit_begin` is allowed in a Play, whose history is thrown away at Stop. A bind to another scene or a node-file swap drops it whole with one warning, marks the scene changed outside when it held a command, and the owner's next commit or rollback is `no_edit` (its message says why). A group of a scene that is not the active one is stale: the gate lets calls through, the next write drops it, `edit_commit` and `edit_rollback` are `no_edit` and keep it (activate the scene and retry), and `history` shows `group: null`.
- **A failing `batch` does not roll back by itself:** it stops, the group stays open, the client rolls it back or commits.
- Codes: `edit_open`, `no_edit`, `no_scene`, `invalid_params`, `no_client`.

## Who reports a touch

`scene_set` and `scene_set_node` report theirs, `scene_put` each node that is new, removed, moved or whose name or layer changed, each component it added or removed (the node with the component) and each written field of a component (a canvas: `elements` once), `scene_import_layout` as `scene_put`, a node method the node it operated on, whether or not that changed anything (a removal: the removed id, which an undo brings back), a component method the node with the component (changed or not), and a list method the node with the component and the top-level field of `path`. Besides them, a call of a client reports (`control-activity.md`):

| Method | Node | Component, field |
|--------|------|------------------|
| `ui_click` that found its element, `ui_type` its field | the canvas's | the canvas component, no field; also when something above took the press |
| `scene_click` that pressed | the named one | none; also when something else took the press |
| `artgen_accept` with `useOnSelected` that succeeded | the selected one | the sprite renderer's `spriteId`, or the audio source's `clip` |

The Generate panel's own buttons record nothing, `artgen_accept_set` touches no node, and `click_at`, `drag_at`, `wheel_at`, `imgui_input` and an app's `set_property` / `call_method` report none.

## Picking a node on the screen (`scene_pick`)

- `x` and `y` are **fractions of the screen** from 0 to 1, from its left and top: of the render output, so of a `screenshot` at any `maxSize`, the bars of a view size included. A client needs no output size.
- The answer is the node of the topmost thing there by `ScenePick::PickAt` over the scene's last `Draw()` (`Scene::GetDrawOutputSize()`), as a click in the editor's viewport picks; for a canvas element it is the canvas's node. Where no 2D thing is, it is the node of the 3D mesh, model or collider under the point, colliders that draw nothing and sensors included (`Scene/Spatial/CLAUDE.md`, "Picking"). A locked node is picked, a hidden one is not.
- A miss is `hit: false` with `id: 0` and `node: ""` (an empty `node` with `hit: true` is a top-level node with an empty name): nothing under the point, a scene that never drew, or a node no path can name (the root, a node past the limits of a path).
- The screen is the scene only in the **Play** run mode. A program in the Editor mode draws the scene into its viewport's target and its screenshot is the editor window: `not_screen_view`. The mode is asked on every request.
- `view: "viewport"` picks over the last draw in either mode, so `x` and `y` are fractions of the picture `viewport_screenshot` shows; any other `view` is `invalid_params`. The editor's MCP tool always sends it.

## Clicking a 3D node (`scene_click`)

Clicks a node by name through `UIInput`, as `click_at` clicks a point: a point of the screen needs no method of its own, `click_at` reaches the 3D pointer targets too (`Scene/Spatial/CLAUDE.md`, "Pointer targets").

- `button` and `which` are those of `click_at`.
- **The renderers of the node** are the mesh and model renderers on it and below it, but for those a 3D pointer target below it has as its own. Only the shown ones that draw something count.
- **The point** is the first of the projected middles and face middles of their boxes (a model has one per joint, `Scene/Spatial/CLAUDE.md`, "Picking"), then of points drawn in from the corners (further on a rounded box or a sphere, so they lie on it), that is on the output and whose nearest renderer is one of them. A renderer with a solid collider on its node is hit at the collider, so a point the collider misses is none. A node that shows only elsewhere is refused: nothing else is tried.
- `takenBy`: `node` (the 3D pointer target of what is there took the press), `other` (a handler above it: a canvas, a 2D target) or `none` (nobody, so the app got the raw mouse events).
- It reads the camera and the output of the scene's last `Draw()` (`step` a frame first) and needs no GPU device, so it works headless.
- `not_clickable` (the message says why: no mesh or model, hidden, no camera, never drawn, off screen, facing away or outside the near and far planes, covered by which node): nothing is pressed.

## Saving (`scene_save`)

- Writes the **active scene** as the Save of the program's editor writes the scene file (`SaveSceneToConfig`, `SceneConfigWriter.h`): its `<scene>` of the program's own `SceneConfig` is edited and saved by `ConfigManager::SaveConfig`, so a content overlay is honoured. Only what differs from what the element loads as is touched (comments, order, spelling and explicit defaults stay), so an unchanged scene leaves it as it is; the other scenes stay.
- **Not written:** a node file and a `.ui.xml`. An edit of a canvas element of an instance goes into the scene file as an override. Generated nodes are left out.
- **Nested instances** stay references at any depth: a change inside one that a node file nests is a patch of the `<node ref>` around it, and one below an inline node or added to an instance is a `<node ref>` of its own (`Scene/CLAUDE.md`, "Saving").
- A scene whose origin was shifted is not written (`save_failed`, `Scene/Origin/CLAUDE.md`).
- **A reference that did not load** stays as written, with its overrides, also after its node file was repaired, and `notes` names it; loading the scene again brings its node. A save that would lose one (the node that holds it moved or removed, an instance written inline without it, one that a node file writes and that loads by now) is `save_failed`, whose message names the node file.
- **A change made outside is not written over** (`save_failed`). A `SceneConfig` or a scene element that differs on disk refuses until the editor read it again (a scene without unsaved edits by itself, else `sceneEditor.reloadFromDisk`, which drops them) or `sceneEditor.saveOverDisk` wrote over it. A deleted or moved file refuses once, and the next save writes it anew.
- It writes the **live** scene: in the Play mode what gameplay changed in authored nodes is saved too, not only what `scene_set` and `scene_set_node` wrote. The editor's Locked and Hidden flags are never saved.
- **While the scenes are edited** a value that only a draw of the scene wrote (a component that sets up what it shows in `OnDraw`) is left out and the file keeps what was authored; any other write is saved (`Edit/CLAUDE.md`, "What a draw writes"). `scene_get` and `scene_snapshot` still show the live values.
- **A node file that changed** (`doc_save`, the editor's Save, a change on disk) counts for an instance once the scenes took it in: until then the instance is compared with the file it was made from, so no old value becomes an override (`Edit/CLAUDE.md`, "A changed node file").
- `file` is the real file written (the overlay's, when one is set); `notes` are the writer's lines (a node written inline, also a nested instance alone while the one around it stays a reference; a node left out; a `<scene>` that could not be edited and was rewritten whole), also logged as warnings. `persistent` is false in a web page: the file lives in the page's memory and is gone on a reload. `problems` is `{errors, warnings}`: the counts of `content_validate` for the saved scene without `cook` (`control-validate-api.md`; `CountSceneProblems`, handed to the method by `CoreManager` because `Scene/` does not include `Widgets/`); errors never stop the save, and the member is left out where the program has no such check.
- After the write it sends `SceneEvents::SceneSavedEvent`. The Scene Editor then clears its unsaved mark for the active scene, unless canvas edits of its own still wait to go into node files.

## Codes

`no_scene`, `node_not_found`, `component_not_found`, `invalid_params` (a missing or mistyped param, a bad node path or id, `index`, `limit` or `layer` out of range) and for `path` and `value` the codes of the by-name methods (`invalid_path`, `not_found`, `not_a_value`, `interning`, ...). `scene_find` has `invalid_params`, `invalid_path` and `no_scene`; `scene_set` of a reference also has `generated_node`; `scene_set_node` has `no_scene`, `node_not_found` and `invalid_params` alone; the node methods have `invalid_params` (params, the rules of `name`, `index`, the two refusals of the tree), `no_scene`, `node_not_found` (the node or the parent; the root is no `node`), `generated_node` and, for a name, `interning`; the component methods have `invalid_params`, `no_scene`, `node_not_found`, `generated_node`, and `unknown_type` and `component_exists` (an add) or `component_not_found` (a removal or a move); the list methods have `invalid_params` (`at`, `type` and the other members), for a `value` also `bad_snapshot` and `interning`, `no_scene`, `node_not_found`, `component_not_found`, `generated_node` and for the list `not_a_list`, `invalid_path`, `not_found`, `out_of_range` (a position outside the list, a fixed or full one), `read_only`, `hidden`, `type_mismatch` (a `type` given or missing against the kind of the list), `unknown_type` and `component_exists`; `scene_snapshot` has `invalid_params` (`node`, `depth`), `no_scene`, `node_not_found`, `snapshot_too_large` and `internal_error`; `undo` and `redo` have `invalid_params` (`steps`, `document`), `no_scene` and `edit_open`, `history` the same with `limit` and without `edit_open`, and all three of a document `not_editor`, `unknown_document`, `unsupported_kind` and `not_editable`; the three `edit_*` methods have `edit_open`, `no_edit`, `no_scene` and `invalid_params` (`label`, `force`); `scene_put` has `invalid_params` (`node`, `snapshot`, a moved node whose reference cannot follow), `no_scene`, `node_not_found` (the node, or an `id` that names no authored node below it), `generated_node`, `interning`, `read_only` (also a changed `type`, `sourceRef` or own field of a node subclass, and the `sourceRef` of a new node), `hidden`, `unknown_type` (a new node or component), `component_exists` and `bad_snapshot` for everything else, a value the reader or its `range` refuses included, with a message that starts with the place in the snapshot; `scene_import_layout` has `invalid_params` (`file`, `name`, `parent`, a tree too deep below `parent`, what the editor added included, a moved node whose reference cannot follow), `no_scene`, `node_not_found`, `generated_node` (the parent or the layout root), `interning` and `bad_layout` (no such file or one that cannot be read, what the reader refuses, a node name a scene does not take); `scene_pick` has `invalid_params` (`x` or `y` absent, not a finite number or outside 0..1, another `view`), `no_scene` and `not_screen_view`; `scene_click` has `invalid_params` (`node`, `button`, `which`), `no_scene`, `node_not_found` and `not_clickable`; `scene_save` has `no_scene` and `save_failed` (no `SceneConfig`, a cooked one, a shifted origin, a file or a scene changed or deleted on disk, a failed write; no file is written).
