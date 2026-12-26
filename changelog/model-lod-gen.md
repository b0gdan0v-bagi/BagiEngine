# Models: levels of detail for any model, made in the editor

- Version: 1.57.0
- Entry: model-lod-gen
- Date: 2026-12-26
- Bump: minor

## Added
- `model_make_lods` writes levels of detail into a `.glb` of the app and removes them again; the model's window has the same as buttons. Cut-out cards, such as leaves, are thinned so that a crown keeps its area.
- `--make-model-lods` of an engine program does it from the command line.
- `model_check` lists the triangles and the screen size of each level.
- A model that art generation cleans gets three levels; `lods` in a preset's `cleanup` changes that.
- A scattered field of a model over 5000 triangles with no levels says so.
