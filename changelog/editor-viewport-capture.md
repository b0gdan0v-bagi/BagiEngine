# Editor: the viewport saved as a PNG by a button and F9

- Version: 0.42.3
- Entry: editor-viewport-capture
- Date: 2026-12-07
- Bump: patch

## Added
- The viewport toolbar's capture button and F9 (command `viewport.capture`) save the picture of the scene pass, without the editor UI, at the target's own size, as an opaque PNG named `viewport-YYYYMMDD-HHMMSS.png`; a toast and a log line say where. A visible editor window writes into "Bagi Captures" under Pictures, every other run into `captures` under the editor's user folder. Adapt: nothing.
- `IRenderer::RequestTargetCapture(target, callback)` reads a render target back once, from `Present()`, on SDL, SDL GPU and Vulkan; it shares the one pending request with `RequestCapture()` (`PendingCapture`). Adapt: a game's own renderer backend that can read a target back overrides it; the default answers with an error.
