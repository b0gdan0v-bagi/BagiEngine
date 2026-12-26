# Editor: a level laid out in Blender becomes a scene

- Version: 1.19.0
- Entry: blender-scene-import
- Date: 2026-12-23
- Bump: minor

## Added
- The control method and MCP tool `scene_import_layout`: makes a layout `.glb` of `assets/layouts/` into scene nodes with their models, camera and lights, as one undo step. Importing it again updates the nodes by name, keeps what was added in the editor and removes nothing; the answer lists what was skipped and kept.
- `tools/artgen/model3d/blender_level.py`: exports a level from Blender, each piece once as a model and the places as a layout file (guide: `docs/guide/blender-level.md`).
- `ReadGlbLayout` reads the nodes, camera and lights of a layout `.glb`.
