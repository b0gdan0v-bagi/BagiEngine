# Agent tools: a model is imported unchecked; no tool runs ImportGlb on a .glb and says what it holds

- Version: 0.53.4
- Entry: asset-import-model-check
- Date: 2026-12-18
- Bump: patch

## Added
- A read-only control method and agent tool `model_check` runs the importer's check on a `.glb` and answers what it holds (meshes, materials, counts, warnings) without writing anything.

## Changed
- `asset_import` runs the same check on a model: a refused model is `unsupported_asset` and nothing is written, an accepted one answers its model counts and warnings.
