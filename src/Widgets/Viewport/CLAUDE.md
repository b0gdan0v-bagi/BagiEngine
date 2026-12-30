# Widgets/Viewport

## The toolbar and the pass

- The toolbar over the image is the panel asset `ViewportToolbarPanel` (a `Bar`, drawn by the widget through `PanelBarsRegistry`), and its model owns the choices. The widget reads them through `ViewportToolbarRegistry` right after the bar is drawn, so a choice applies in the same frame, and publishes back the camera and the canvases of its pass. With no model there is no toolbar and every choice is its default.
- The simulated safe area, a device's or a custom size (the target is exactly that size, shown scaled down to fit) and a forced view variant hold for the Viewport's own pass alone. The mouse is mapped back through the zoom (`ViewportFrame`).
- While the scenes are edited the item boards of the active scene stand in their preview; it ends with the editing or with the widget. A selected board or zone node has its zones and slots outlined (`ViewportZoneGizmos`), a selected emitter its area, cone and reach.

## Input

- The image is the hit area of an item with an id, and its mouse is the game's input as the window's (`ViewportPointer`). The input mode says whether a press goes to the game or to the editor as `ViewportEditClickEvent`; Alt flips it for one click. While the scenes are edited the mode is Edit whatever the toolbar says.
- A mouse's edit click is sent at the press, unless a gizmo holds it back: a press on the selection, a handle or an element's body may become a drag, and is then a click only at a release that never moved. A finger's is sent at the release, so a pan that starts on a node selects nothing.
- In Edit the image has an editor camera, a drag on empty ground draws a rubber band, and the gizmo moves, turns and scales the selection; under the Collider tool the handles of the primary node's colliders take its place. The selected canvas element has its handles and anchor widget (`ViewportUIGizmos`).
- Before nodes are replaced (`ScenesWillRestoreEvent`) the drags end and everything kept of the scene is let go. A press the game holds is followed to its release unless a Stop replaces the nodes.

## Keyboard and cursor capture

- While a field of the scene holds the text focus and the window is focused, ImGui does not capture the keyboard, the window takes no keyboard navigation and the Viewport reads no key of its own; `UITextInput` is told where the target lies on the window, for the input method.
- The gizmo's bare keys and F are read by the widget, also while the Scene Editor has the focus, because a pick leaves it there; the tool and space keys go to the toolbar's model, which runs its commands. Delete and Backspace on the focused window ask the editor to delete the selection.
- A cursor capture the game asks for needs a left click on the image while the Play input mode is in effect. Escape, a pause, a lost focus, the Edit mode and an image that is not on the screen take that leave back. While the cursor is captured ImGui gets no mouse and the Viewport forwards none.

## A document with a tool, remote mode, capture

- While an app document with a tool is open and the mode is Edit, the Viewport is the document's (`ViewportDocumentMode`): no gizmo, rubber band, edit click, selection outline or content drop; F resets the camera; one finger is the tool's and two are the camera's; the tool's presses, as the window's focus, make the document the undo target; a badge in the bottom-left corner closes it.
- In remote mode the window is `RemoteViewportView`'s: the attached program's picture, on which a click selects. No scene pass, no input to a game, no drag.
- `viewport.capture` saves the target of the next scene pass, so it holds what the game and a document's tool draw and nothing the editor draws over the image.

## The shot of `viewport_screenshot`

A call that names a camera (`position` and `target`, or `node` with `view`) or `ui: false` gets a picture of its own (`ViewportShot.{h,cpp}`), the parameters in `.claude/rules/control-editor-api.md`.

- **The screen must not see it.** It is drawn into a target of its own before the Viewport's pass, so the pass that follows leaves layouts, the pointer's view and the picture's history as the person sees them.
- **The scene is not changed:** no node, no camera component, no dirty mark, no undo step. The differences are `Scene::ShotOverride`, set for that one `Draw()`: the 3D eye (the camera's post steps without depth of field, a camera in the scene not needed, a history cut on both sides), the framed rect of a 2D node, and the screen canvases hidden.
- **Values, not nodes:** what is framed is read when the call is handled, so the camera does not follow a node that moves later.

## What interrupts a drag

The drags are the node gizmo's and the body drag (`ViewportGizmos`), a collider handle and a rope pin (`ViewportColliderGizmos`), a canvas element (`ViewportUIGizmos`) and the rubber band (`ViewportBoxSelect`).

- **A lost pointer.** With the window's focus ImGui drops the mouse position and reads every button up in the same frame. A drag then ends with the last value it showed (the release the person sees), the rubber band selects nothing, and a press that had not moved is neither a click nor the start of a drag. A new drag takes its pointer through `FollowPointer` and never an invalid one.
- **A switch of the active scene** ends a drag as a `Cancel` with the start values given back in the scene left (`FindDragScene`), while the program's `SceneManager` still has it loaded. A scene that is gone is neither written nor told.
- **An undo or a redo** leaves a drag going: how its step then starts, `../SceneEditor/CLAUDE.md`, "Undo and redo".
- **A control client's call** leaves a drag going. One that the call itself ends (it removes a dragged node) gives nothing back: the recorder of the drags has done so ahead of the call (`ViewportDragsHeldBackEvent`), and what differs since is what the call wrote.
- **A removal and a Play** get the values back before they are kept: `SceneNodeRemovingEvent` comes before the history copies the node for the undo, `SceneComponentRemovingEvent` before it copies a component, and `ScenesWillCaptureEvent` before a Play captures the scenes. The four edit sessions (gizmo, collider, rope, element) subscribe to the three and to `SceneStructureEditedEvent` themselves, so a new kind of drag subscribes to the four.

## A strip

`frames` makes the call ask the slot once a picture (`ViewportControl.cpp`) and join them (`ViewportSheet.{h,cpp}`).

- The shot is read once at the start of the call, so the camera stands still while the thing moves.
- Between two pictures the app advances `every` frames: a held app (paused or on the manual clock) is stepped, a running one also advances in the frame that takes the picture.
- The call may outlive the widget, so before it asks the slot again it looks at `ViewportCaptureSlot::GetLife()`.
