# Art generation: the editor cannot order art from the owner's GPU machine and get it back

- Version: 1.71.0
- Entry: artgen-provider-ci
- Date: 2026-12-26
- Bump: minor

## Added
- "My GPU machine" in the Generate panel: the editor orders pictures, sounds and 3D models from a server that passes them to a machine with ComfyUI, with no Python on this computer, follows the queue and the progress, cancels, and accepts the result into the project. The downloaded editor has the panel for it too. No server implements the API yet (`src/Widgets/ArtGen/Gpu/CLAUDE.md`, "The server's API"); a run from a source picture (mode `source`) is refused there.
- The editor's MCP server serves `artgen_state`, `artgen_generate`, `artgen_cancel` and `artgen_accept`, with the guide topic `art`.
- `artgen_generate` and `artgen_enqueue` take `provider` (`gpu` or `comfyui`: where a comfyui preset runs); `artgen_state` answers `target` and `gpu`.
