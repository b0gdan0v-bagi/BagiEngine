# Headless runs do not paint the frames nobody looks at

- Version: 1.12.0
- Entry: headless-step-without-drawing
- Date: 2026-12-23
- Bump: minor

## Added
- The flag `--draw-steps`: a headless run on the manual clock paints every stepped frame, for a benchmark of the software renderer.
- `IRenderer::SetPictureSkipped()`: a renderer backend may leave out the picture of the next frame; the default draws every frame.

## Changed
- A headless run on the manual clock updates and lays out a stepped frame but does not rasterise it, so long scenarios run much faster. A `screenshot` still draws its own frame.
