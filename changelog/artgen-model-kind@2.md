# Art generation: no 3D models: no model kind, providers or cleanup into an engine-ready .glb

- Version: 0.53.2
- Entry: artgen-model-kind
- Merge: 2
- Date: 2026-12-18
- Bump: patch

## Added
- Art generation cleans a generated or stock 3D model into an engine-ready `.glb` through Blender: decimation, kept texture maps, joints and influences, export. The preset has a `cleanup` key, `artgen.py clean` runs it by hand, and a stock model is cleaned before its Accept (`--clean`).
- The artgen service keeps the raw file, the cleaned file and the check result of a model.
