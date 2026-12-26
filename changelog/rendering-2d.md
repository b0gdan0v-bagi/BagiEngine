# 2D: a movable camera that scrolls and zooms a scene

- Version: 1.2.0
- Entry: rendering-2d
- Date: 2026-12-22
- Bump: minor

## Added
- `Camera2DComponent`: the place of its node is the scene point shown at the center of the view, `_zoom` magnifies about it. Drawing, pointer input and hit tests of the scene go through it; `World` canvases follow it, `Screen` and `SceneView` canvases stay where they are.
- `Scene::GetCameraTransform()` and `Scene::SetCamera2DIgnored()`; the editor shows a scene without its camera in Edit.
- `ViewTransform::Camera()`, `Compose()` and `RasterScale()`; `TextRenderer::Draw()` takes an optional `layoutScale`.

## Changed
- `Scene::GetViewTransform()` and `ScreenToSceneX/Y()` include the 2D camera. A scene without a camera maps as before.
- Text under a camera zoom is rasterized at fixed zoom steps and shrunk to the exact zoom, so a smooth zoom makes few font atlases.
