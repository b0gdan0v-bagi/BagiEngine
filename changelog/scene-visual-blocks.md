# The item board: zones, moves, view states and gestures of board-game items as data

- Version: 0.37.4
- Entry: scene-visual-blocks
- Date: 2026-12-05
- Bump: patch

## Added
- `src/Modules/BECore/Board/`: an item board for board games (`Board/CLAUDE.md`, the guide page `docs/guide/board.md`). `ItemBoardComponent` places the items of a view the game publishes (item key, zone, index, face, flags) into zones (`RowZoneComponent`, `GridZoneComponent`, `StackZoneComponent`, `RingZoneComponent`) that give an item a transform; items are pooled prefab instances, their face, moves between zones (duration, easing, arc) and view states (`ItemStatesComponent`: property overrides with a transition) are data. Adapt: a game moves its hand-written table onto it when it chooses; `docs/guide/board.md` says what a game keeps (the rules, hidden information) and what moves to data.
- Gestures and picking of items as data (`ItemGesturesComponent`: tap, grab, drag to a zone), a board hit test behind an interface, and the board in data bindings and in the control API (`board_state`). Adapt: nothing.
- The editor shows zone gizmos in the viewport and previews a board with fake items in edit mode. Adapt: nothing.
- `SortingGroupComponent` makes a subtree one block of the draw order; `SceneNode::SetDrawKey()` orders the children of a draw group, and `SceneNode::SetVisible()` hides a node and its subtree at run time (no draw, no pointer, not picked) apart from the editor's Hidden flag. Adapt: nothing; a game that hid nodes by moving them away can use `SetVisible(false)`.
- `BagiDemo --board`: a board scene wired by data and played by the pointer, and an item-board benchmark in the perf set. Adapt: nothing.
