# Editor for agents: a project of data and scripts alone is built and checked by the guide's recipes

- Version: 1.59.0
- Entry: data-only-acceptance
- Date: 2026-12-26
- Bump: minor

## Added
- The ctest `BagiPlayerDataOnly` makes a project without C++ through the editor's MCP tools, by the recipes of the guide, and plays it. `BagiPlayerDataOnlySealed` (extended) does the same in the packaged editor.

## Changed
- The recipe of bindings calls `ui.SetVarInt` for a number and names the action the button recipe sends, so the two work together.
- The recipe of 3D ground places the camera and the sun first and names the layer pictures after the ground.
