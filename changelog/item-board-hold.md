# The item board can hold its motion

- Version: 1.132.0
- Entry: item-board-hold
- Date: 2027-01-02
- Bump: minor

## Added
- `ItemBoardComponent::SetMotionHeld(true)` holds the moves and the state transitions of a board where they are, as under a menu over the table, and the board asks for no frames meanwhile; `SetMotionHeld(false)` lets them go on from there. A binding calls it as `board.SetMotionHeld`, a script as `board:SetMotionHeld(true)`; C++ reads it back with `IsMotionHeld()`. An app that held its board with a huge `SetDurationScale()` can call this instead, so that its loop can sleep.
