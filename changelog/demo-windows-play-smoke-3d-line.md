# Tests: the Windows play smoke of the demo waits for the game's lines, not for a second

- Version: 1.83.1
- Entry: demo-windows-play-smoke-3d-line
- Date: 2026-12-27
- Bump: patch

## Changed
- `BagiDemoWindowsPlaySmoke` reads the game's stderr and closes the window once the expected lines are there. The start without a Vulkan driver requires the Error `cannot draw in 3D` of the demo's 3D start scene; any other Warning or Error still fails it.
