# Board

Items on a board, assembled from data. Namespace `BECore`.

## The board and its view

A game keeps the rules and publishes a `BoardView` (`BoardView.h`); `ItemBoardComponent` makes the scene look like it. The class comments hold the contracts.

- **The view is the whole picture**, applied at once by `Show()`: no add or remove call, nothing remembered by the game about the nodes. What a player must not see is not in the view: the engine hides nothing.
- **A key names an item** from view to view and keeps its instance; a handle, a node or a placement is read by the key.
- **Zones are authored, items generated.** A zone is a node anywhere below the board node, named by the view; an item is a direct child of the board node and never moves in the tree, so a change of zone is a change of its transform only.
- **The zones are found by a walk** of the nodes below the board (`BoardZones.h`), never registered: a board added above zones, a zone moved in or taken out and a board between them need no notice, and the board holds no node. The walk passes over the instances and over a nested board.
- **The place** is composed from the local transforms between the board node and the zone, so the board's own transform rewrites no item. 2D composition: the types are 3D, a turn off the Z axis of those nodes counts by its heading and a shear is dropped.
- **The board owns an item's root transform and draw key** (and its visibility, `SceneNode::SetVisible`): what the file says there is overwritten. It is a draw group, so a negative layer in a prefab is a pass under every item (shadows), and what is authored below the board is under the items of its layer.
- A problem of a view (key zero or twice, unknown zone, unusable prefab) is one `LOG_ERROR` per distinct problem and board; the rest is shown.
- A `Show()` that changes nothing writes nothing; with a warm pool it allocates nothing.

### Faces

A face is data: `ItemFaceComponent` on a node of the item prefab turns the `face` of the view into a sprite of the library. An item with an empty face keeps no picture in the scene, not even a hidden one: a client can read the components.

### Refresh and life

- **At every update of its scene** the board compares what its items were placed from (the zones: which, in what order, name, layout version, area, place against the board) with what is there, and places them again on a difference. So a drag in the editor, a `scene_set` and a view variant need no call from the game. Only writes that come with `OnPropertyWritten()` or a setter are seen in a layout's own fields.
- **The size of an item** is read when it is placed; a later write of the root's box alone places nothing again.
- **An instance taken away** (a client removed or moved its node) is forgotten and, the view still naming it, made anew. A Play Stop replaces the board with it: the game publishes again.
- **A sleeping board** hides its items and keeps taking views; it places them anew when woken.
- **A removed board component** leaves its items behind (the class comment): there is no hook at a removal.

## Zones

A zone is a component of a node that answers where the item of a slot stands: `ItemZoneComponent`, with `RowZoneComponent`, `GridZoneComponent`, `StackZoneComponent` and `RingZoneComponent`. A game derives its own layout from the base; each layout's contract is on its class.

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
