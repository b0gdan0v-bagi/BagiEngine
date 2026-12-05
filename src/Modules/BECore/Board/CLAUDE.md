# Board

Items on a board, assembled from data. Namespace `BECore`.

## Zones

A zone is a component of a node that answers where the item of a slot stands: `ItemZoneComponent`, with `RowZoneComponent`, `GridZoneComponent`, `StackZoneComponent` and `RingZoneComponent`. A game derives its own layout from the base; each layout's contract is on its class.

- **The answer is an `ItemPlacement`** in the box space of the zone's node: the centre of the item's box (+z above the plane), a turn, a scale and a place in the zone's draw order (empty: the slot's index). It is never a rectangle, so a turned and, later, a three-dimensional item fit it.
- **A zone knows only its query** (`ItemSlotQuery`: index, count, area, item size), its fields and its own run-time state. It sees no board, no item and no transform: where the zone's node stands, turned and scaled, is composed by whoever places the item.
- **The layout version** is how a caller learns that old answers no longer hold. The setters and `OnPropertyWritten()` move it; a layout that follows run-time state of its own calls `Invalidate()`. The area is the zone node's `RectComponent`, which the caller compares itself.
- **`PlaceSlot()` allocates nothing and takes any input**: files and clients write the fields unchecked, so a layout goes through `Sanitized()` and `FiniteOrZero()`, and no bad value is an assert.
- The common fields (slot size, gap) belong to the base; a layout without neighbours side by side ignores the gap.
