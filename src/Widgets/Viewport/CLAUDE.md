# Widgets/Viewport

## The shot of `viewport_screenshot`

A call that names a camera (`position` and `target`, or `node` with `view`) or `ui: false` gets a picture of its own (`ViewportShot.{h,cpp}`), the parameters in `.claude/rules/control-editor-api.md`.

- **The screen must not see it.** It is drawn into a target of its own before the Viewport's pass, so the pass that follows leaves layouts, the pointer's view and the picture's history as the person sees them.
- **The scene is not changed:** no node, no camera component, no dirty mark, no undo step. The differences are `Scene::ShotOverride`, set for that one `Draw()`: the 3D eye (the camera's post steps without depth of field, a camera in the scene not needed, a history cut on both sides), the framed rect of a 2D node, and the screen canvases hidden.
- **Values, not nodes:** what is framed is read when the call is handled, so the camera does not follow a node that moves later.

## What interrupts a drag

The drags are the node gizmo's and the body drag (`ViewportGizmos`), a collider handle and a rope pin (`ViewportColliderGizmos`), a canvas element (`ViewportUIGizmos`) and the rubber band (`ViewportBoxSelect`).

- **A lost pointer.** With the window's focus ImGui drops the mouse position and reads every button up in the same frame. A drag then ends with the last value it showed (the release the person sees), the rubber band selects nothing, and a press that had not moved is neither a click nor the start of a drag. A new drag takes its pointer through `FollowPointer` and never an invalid one.
- **A switch of the active scene** ends a drag as a `Cancel` with the start values given back in the scene left (`FindDragScene`), while the program's `SceneManager` still has it loaded. A scene that is gone is neither written nor told.
- **A removal and a Play** get the values back before they are kept: `SceneNodeRemovingEvent` comes before the history copies the node for the undo and `ScenesWillCaptureEvent` before a Play captures the scenes. The four edit sessions (gizmo, collider, rope, element) subscribe to both and to `SceneStructureEditedEvent` themselves, so a new kind of drag subscribes to the three.

## A strip

`frames` makes the call ask the slot once a picture (`ViewportControl.cpp`) and join them (`ViewportSheet.{h,cpp}`).

- The shot is read once at the start of the call, so the camera stands still while the thing moves.
- Between two pictures the app advances `every` frames: a held app (paused or on the manual clock) is stepped, a running one also advances in the frame that takes the picture.
- The call may outlive the widget, so before it asks the slot again it looks at `ViewportCaptureSlot::GetLife()`.
