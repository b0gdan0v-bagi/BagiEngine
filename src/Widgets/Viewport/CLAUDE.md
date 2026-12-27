# Widgets/Viewport

## The shot of `viewport_screenshot`

A call that names a camera (`position` and `target`, or `node` with `view`) or `ui: false` gets a picture of its own (`ViewportShot.{h,cpp}`), the parameters in `.claude/rules/control-editor-api.md`.

- **The screen must not see it.** It is drawn into a target of its own before the Viewport's pass, so the pass that follows leaves layouts, the pointer's view and the picture's history as the person sees them.
- **The scene is not changed:** no node, no camera component, no dirty mark, no undo step. The differences are `Scene::ShotOverride`, set for that one `Draw()`: the 3D eye (the camera's post steps without depth of field, a camera in the scene not needed, a history cut on both sides), the framed rect of a 2D node, and the screen canvases hidden.
- **Values, not nodes:** what is framed is read when the call is handled, so the camera does not follow a node that moves later.
