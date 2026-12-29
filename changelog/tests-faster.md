# The tests of the panels and the shaders take less time

- Version: 1.107.0
- Entry: tests-faster
- Date: 2026-12-29
- Bump: minor

## Added
- `RoomServerSettings::handshakeTimeout`: how long a client has to complete the handshake (5 s, as before).

## Changed
- Tests of panels find a control through ImGui's item index, tests of the shader cook compile only where the compile is checked, and allocation cases stop before the work they cannot check without the tracker.
