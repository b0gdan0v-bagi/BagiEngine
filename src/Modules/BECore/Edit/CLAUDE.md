# Edit: undo and redo

The history of an editor's changes. No ImGui, no window: a test records and applies without either. In every build.

## CommandHistory

`CommandHistory.h`: a stack of `EditStep` (a label for a list, a merge target, commands). It knows no scene and no config, so one class serves every edited document.

- **A step is data.** A command names what it changes and never keeps a pointer to it. The history applies nothing by itself: `Undo`, `Redo` and `JumpTo` take a function that applies one command to one `EditSide`, so the owner of the history hands over the object acted on at that moment and casts the command to its own base class. That function must not call the history back.
- **Push records, it does not apply**: the change is already made. A step that changes nothing is ignored and leaves the redo tail alone; any other push below the top drops the tail.
- **Merging** makes one step of a gesture: a step with the same non-empty target as the open top step joins it (`IEditCommand::Absorb`, so the step goes from the earliest `Before` to the latest `After`). The top step is open until `Seal`, an undo, a redo or a jump, and the step at the saved point takes nothing. A joined step that ends where it began is removed, and the step under it stays sealed.
- **The saved point** is a position, so undo and redo come back to it. It is unreachable once its state cannot be reached: its step was in a dropped tail, fell off the cap (`kMaxSteps`, the oldest step goes), or a step failed.
- **A failed command** (what it names is gone) drops its whole step after the step's other commands have run, with one warning, and the call answers `StepDropped`. A jump goes on and ends at the state it was asked for. The document then matches no saved point until the next save.
- `Version()` moves with whatever a list of the steps shows, so a view is rebuilt only then; `Seal` and calls that change nothing leave it.

Tests: `tests/BECore/CommandHistoryTest.cpp`.
