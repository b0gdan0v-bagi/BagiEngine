# Board

Items on a board, assembled from data. Namespace `BECore`.

## The board and its view

An app keeps the rules and publishes a `BoardView` (`BoardView.h`); `ItemBoardComponent` makes the scene look like it. The class comments hold the contracts.

- **The view is the whole picture**, applied at once by `Show()`: no add or remove call, nothing remembered by the game about the nodes. What a player must not see is not in the view: the engine hides nothing.
- **A key names an item** from view to view and keeps its instance; a handle, a node or a placement is read by the key.
- **Zones are authored, items generated.** A zone is a node anywhere below the board node, named by the view; an item is a direct child of the board node and never moves in the tree, so a change of zone is a change of its transform only.
- **The zones are found by a walk** of the nodes below the board (`BoardZones.h`), never registered: a board added above zones, a zone moved in or taken out and a board between them need no notice, and the board holds no node. The walk passes over the instances and over a nested board.
- **The place** is composed from the local transforms between the board node and the zone, so the board's own transform rewrites no item. 2D composition: the types are 3D, a turn off the Z axis of those nodes counts by its heading and a shear is dropped.
- **The board owns an item's root transform and draw key** (and its visibility, `SceneNode::SetVisible`): what the file says there is overwritten. It is a draw group, so a negative layer in a prefab is a pass under every item (shadows), and what is authored below the board is under the items of its layer.
- A problem of a view (key zero or twice, unknown zone, unusable prefab) is one `LOG_ERROR` per distinct problem and board; the rest is shown.
- A `Show()` that changes nothing writes nothing; with a warm pool it allocates nothing, and so does a frame of a running move.

### Moves

A move is data: the board's `moves` are rules (`ItemMoves.h`) of two zones, and a view that gives an item another slot makes it travel by the first rule that matches. A row closing up is a rule of a zone to itself; no rule means the item is simply there.

- **Only a view moves an item** (and the end of a grab). What the scene changed (a zone dragged, resized, flipped or written, a woken board, another prefab of the board) places a resting item at once and moves the target of a moving one, which keeps its time. So `Show()` first catches up with the scene: a layout the app writes right before it flies nothing.
- **Moves are the board's own run-time state**, not tweens: stepped by the scene's update (so a pause holds them), retargeted in place, asking the loop for frames while any runs. `SetDurationScale()` is the speed of these and of the transitions of the states.
- **`SetMotionHeld()` is an app's pause of the board alone** (a menu over the table): a huge duration scale would keep the board asking for frames, and falling asleep lands everything.
- **A new item may come from somewhere** (`BoardViewItem::from`, `fromIndex`): a draw from a wall, a tile out of a hidden hand, where the former key is gone.
- **An item in the air** has `flightLayer` added to the layers of all its nodes, so its parts keep their order; its shadow falls over the resting items only as far as the lift takes it above their layer.
- **A key that is gone leaves late** when its view begins moves: the instance stays in its place of the draw order, so a captured piece waits under the one that takes it. Its key is free at once.
- **`itemArrived` reports landings only**, never a snap, a move that another slot cut off or one of an instance that is leaving: an app that waits asks `IsMoving()` after `Show()` and waits only then. `Show()` emits nothing; the reports come from the update, `FinishMoves()` and a board falling asleep (which has no update to move in), after the board is consistent.

### Grab

`GrabItem()`, `CarryItem()` and `ReleaseItem()` let code hold an item out of its slot: what a drag is made of. The contract is on the methods.

- **The view stays the only truth.** A view that gives a held item another slot takes it back, and moves it from where it was carried; so an app that answers a drop by publishing at once gets the flight from the drop point, and one that answers later gets the item back first. A released item that no rule moves is simply on its slot.
- **Another slot means another zone or index**, not another place: a row that shifts as items come and go does not tear an item out of the hand.
- A grab is run-time state of the board like a move: not reflected, and never stepped, so a pause or `FinishMoves()` has nothing to do with it.

### Gestures

`ItemGesturesComponent`, on the board node, turns the pointer into what an app reacts to. Its `rules` (`ItemGestureRule`, `ItemGesture.h`) say where a tap, a drag and a hover are taken; the class comment holds the contract of each.

- **The whole board is one pointer target**, with one place in the draw order and one place for the capture, shaped by the hit test and the rules: a point no rule covers goes through. A pointer target authored below the board node is therefore asked before the board.
- **Out go member events** (`tapped`, `lifted`, `dropped`, `cancelled`, each with an `ItemGesture`) for bindings, which filter by `event.action`; a tap and a drop also emit the action of the rule, so that sounds and tutorials hear it. Keys travel as numbers: a text made of a key would grow the string pool without end.
- **The app answers a drop by publishing** the view ("Grab"); the component moves no item itself beyond carrying it.
- **A press can be lost without a release** (`UIInput` forgets it when a target re-registers because the draw order moved), so every update asks whether it is still held.

### View states

A state is a name the view gives an item (`BoardViewItem::states`) or code marks it with (`SetItemState()`, for what the view does not know, such as the pointer); what it looks like is data on the item prefab (`ItemStatesComponent`, whose class comment holds the rules of blending and order).

- **The built-in change of the placement is the board's** (`offset*`, `scale`), composed after the zone and the move, so a lifted item stays lifted on its way. Everything else is an override of a property by its reflection path, or of a node's visibility. The sprite of a face (`spriteId`, `texturePath`, `srcRect` beside an `ItemFaceComponent`) is the board's, so an override of it is left out.
- **Hidden at rest is declared** (`hidden`): node visibility is run-time state that no file holds, so a mark that only a state shows needs the list.
- **The face and the states have a say in a node's visibility together**: either one hides it.
- **Resolved once per prefab, remembered per instance** (`ItemStateRun.h`): an instance's authored values are read when it is new and written back before the pool gets it, so a state never leaks into another item. A write somebody else makes into a property that states own is overwritten by the next transition.
- **Only what changed is written**, each write followed by `OnPropertyWritten()`. A transition of numbers and colors allocates nothing; a switched text may.
- A new instance is in its states at once, as is every item of a sleeping board.

### Faces

A face is data: `ItemFaceComponent` on a node of the item prefab turns the `face` of the view into a sprite of the library. An item with an empty face keeps no picture in the scene, not even a hidden one: a client can read the components.

### Refresh and life

- **At every update of its scene** the board compares what its items were placed from (the zones: which, in what order, name, layout version, area, place against the board) with what is there, and places them again on a difference. So a drag in the editor, a `scene_set` and a view variant need no call from the app. Only writes that come with `OnPropertyWritten()` or a setter are seen in a layout's own fields.
- **The size of an item** is read when it is placed; a later write of the root's box alone places nothing again.
- **An instance taken away** (a client removed or moved its node) is forgotten and, the view still naming it, made anew. A Play Stop replaces the board with it: the app publishes again.
- **A sleeping board** hides its items, keeps taking views and moves nothing; it places them anew when woken.
- **A removed board component** leaves its items behind (the class comment): there is no hook at a removal.

## Hit testing

`ItemBoardComponent::HitTest` says which item, slot or zone area is under a ray in scene space (the types are in `BoardHit.h`). Its comment holds the order of the answers, the class comment of the board what is passed over.

- **A ray, a list and a filter**, not a point and one winner: a 3D camera gives scene rays, and a layer that takes no gesture must not shield what is under it.
- **A pure read**: it walks the zones as they are now and places nothing, so it may be asked from inside a pointer dispatch. Items answer where they were last placed.
- **The slot geometry is one place** (`BoardSlots.h`): a slot is asked of its layout with the count and the item size the board itself would place an item there with, so the free slot a pointer finds is where an item put there stands.
- **How many slots there are is the layout's** (`CountSlots()`), held within `kMaxZoneSlots`. A slot needs a size: the zone's slot size, else that of an item standing in it, else of the item the caller names; with none the zone has its area only.
- **A hidden zone node does not hide its items** (they are children of the board node): it only takes away the zone's slots and area.

## Data wiring

A bindings document (`Bindings/CLAUDE.md`) is all that stands between a model and its board: the model holds the `BoardView` in a reflected field and has an event member that says it changed, the document calls `board.Show` with the field on that event and in the `enter` of a machine for the first view.

- The board's `itemArrived` and the events of the gestures are sources; `SetItemState`, `SetDurationScale`, `SetMotionHeld` and `FinishMoves` can be called. A key is of a type no formula computes, so its argument is a whole field, such as `event.key`.
- The model keeps the view out of the files (`IComponent::IsFieldSaved`): it is what the model publishes, not what a scene is authored with.

## Seeing the state

The control method `board_state` (`BoardControl.h`; the shape is in `BoardControlAnswers.h`) tells for every board of the active scene its zones and the items it shows, placed in scene units, so a client taps one with `click_at` in `space: scene`. It reads what the board was shown, so what an app keeps out of its view is nowhere in it. A drag is `drag_at` between two such places.

## Edit-mode preview

While scenes are edited a board can show fake items where its zones ask for them (`BoardPreview.h`; the class comment of the board says what a preview is to code).

- **Driven from outside:** no scene updates run while scenes are edited, and a draw must not change the tree, so whoever shows edited scenes calls `SyncBoardPreviews()` outside both, and once more with `editing` false when editing ends.
- **Made as a view is** (the same `Apply`), so places, faces and the draw order are what an app would get; the items are generated nodes, so no file, copy or undo holds one.
- **It is not a view of the app.** A Play runs the very board that stands in a preview, so a model must find nothing there: the reads answer nothing, and the first `Show()` or scene update takes the items away at once.
- **The data is the zone's** (`previewCount`, `previewFace`, `previewPrefab`): authored for the editor and ignored by an app.
- **A pick of a preview item means its zone** (`FindPreviewZoneNode()`): an edit of the item itself, a generated node, would be lost.
- **The gizmos only draw:** which quads stand for a selected board or zone node is `AppendBoardOutlines()` (`BoardSlots.h`), the geometry a hit test uses, so it is tested without an editor; the viewport (`ViewportZoneGizmos`) gives them their look.

## Zones

A zone is a component of a node that answers where the item of a slot stands: `ItemZoneComponent`, with `RowZoneComponent`, `GridZoneComponent`, `StackZoneComponent` and `RingZoneComponent`. An app derives its own layout from the base (one with run-time state of its own: `tests/BECore/GuideBoardExampleZone.h`, which `docs/guide/board.md` excerpts); each layout's contract is on its class.

- **The answer is an `ItemPlacement`** in the box space of the zone's node: the centre of the item's box (+z above the plane), a turn, a scale and a place in the zone's draw order (empty: the slot's index). It is never a rectangle, so a turned and, later, a three-dimensional item fit it.
- **A zone knows only its query** (`ItemSlotQuery`: index, count, area, item size), its fields and its own run-time state. It sees no board, no item and no transform: where the zone's node stands, turned and scaled, is composed by whoever places the item.
- **The layout version** is how a caller learns that old answers no longer hold. The setters and `OnPropertyWritten()` move it; a layout that follows run-time state of its own calls `Invalidate()`. The area is the zone node's `RectComponent`, which the caller compares itself.
- **`PlaceSlot()` allocates nothing and takes any input**: files and clients write the fields unchecked, so a layout goes through `Sanitized()` and `FiniteOrZero()`, and no bad value is an assert.
- The common fields (slot size, gap) belong to the base; a layout without neighbours side by side ignores the gap.

## Storage

`ItemStore<TRecord>` (`ItemStore.h`) keeps run-time records dense, to be walked every frame, and names them by `ItemHandle` (slot and generation).

- **Hold a handle, never a pointer:** every `Add` or `Remove` may move a record. A handle of a removed record finds nothing, also once its slot is taken again; so does a default one.
- **The position in the dense array means nothing** (a removal moves the last record into the gap). An order that matters, a draw order above all, is a key in the record.

## Prefab pool

`ItemPrefabPool` (`ItemPrefabPool.h`) makes the instances of node files that stand for items, and uses them again.

- **One read per reference**, through a `NodeFileLoader` (the engine's file system by default, so a cooked `.bin` works); the instances are copies of the kept document. A failure is kept too: one error per reference, and a file fixed on disk needs a new pool.
- **Released is hidden, not removed:** a node that `RemoveChild()` took out never returns to a tree, so the instance stays under its parent with `SetVisible(false)`. Its components still update.
- **It comes back as it was left**, visibility apart: what an item wrote into it, the next item overwrites or somebody restores before the release.
- An instance that left its parent or its scene (a Play Stop, a client's removal) is forgotten. The pool tells by `SceneNode::TryGetScene()`, which is safe where the scene may be gone.
