# Device reset: a game's texture handler must run before the backend remakes its textures, held only by subscription order

- Version: 0.45.13
- Entry: engine-device-reset-order
- Date: 2026-12-09
- Bump: patch

## Added
- `RenderEvents::DeviceRestoredEvent` (with `targetsOnly`): phase 2 of a device reset, sent by the renderer backend after it made its own textures again; make again here what was dropped on `DeviceResetEvent`. Adapt: a game that makes a texture again after a reset moves that to this event.

## Changed
- `DeviceResetEvent` is phase 1, sent by the renderer backend itself before it destroys its handles: drop every handle of `IRenderer::CreateTexture()` you keep and make none. The order among listeners no longer matters. Adapt: a handler that only drops its textures needs nothing; one that relied on the backend being subscribed first may drop that reasoning.
