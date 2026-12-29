# The four GPU backends share their target, texture and ImGui code

- Version: 1.92.9
- Entry: backend-copies
- Merge: 2
- Date: 2026-12-29
- Bump: patch

## Changed
- `IRenderer::GetOutputWidth()` and `GetOutputHeight()` give the size of the back buffer from the start of the renderer to `Destroy()` in every GPU backend. Vulkan gave 0 until the first frame.
- WebGL: when the browser takes the context, a pending and a new capture are answered with an error, and the loss is logged once.
- WebGL logs a target call inside a pass of the device once instead of at every call.
