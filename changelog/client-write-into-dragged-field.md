# A control client's write under a drag in the viewport is no longer mixed with the drag

- Version: 1.111.0
- Entry: client-write-into-dragged-field
- Date: 2026-12-30
- Bump: minor

## Added
- `ControlActingRunBeganEvent` and `ControlActingRunEndedEvent` (`Control/ControlRunEvents.h`) come around every run of a control method that is not described `quiet`, for a module that holds state no call may see.

## Changed
- A control call that acts finds the scene without the values of an open drag in the viewport, and the drag shows them again after the call. An undo no longer leaves half a drag in the scene, and undoing the drag no longer takes back what the client wrote.
- A drag of the node gizmo that ends inside a client's call keeps what the call wrote.
- An app's control method that only reads is described `quiet`; otherwise it reads the scene without the open drag.
