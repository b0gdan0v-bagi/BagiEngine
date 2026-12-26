# Art generation: one pipeline of the engine makes art for every project

- Version: 1.65.0
- Entry: artgen-engine-pipeline
- Date: 2026-12-26
- Bump: minor

## Added
- The pipeline `artgen` of the engine's repository makes images, sounds and 3D models on the machine labelled `comfyui`, for a project whose checkout is not there. The run names the project it is for.
- `artgen.py order` writes an order with the project's own presets, workflows and reference pictures; it travels as the text of a todo entry of the area `artgen` with the tag `engine`.
- After the picking the run packs `picked.zip`, the picked files with their provenance, for `asset_import` in any project; `artgen.py accept --ci-run` takes the picks into an app.

## Changed
- The `artgen` pipeline of an app's own repository goes on working; an app may drop it and order from the engine.
