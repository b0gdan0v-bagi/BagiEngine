# Board

Items on a board, assembled from data. Namespace `BECore`.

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
