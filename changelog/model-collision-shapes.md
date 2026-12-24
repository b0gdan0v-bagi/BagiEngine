# Models bring their collision shape

- Version: 1.28.0
- Entry: model-collision-shapes
- Date: 2026-12-24
- Bump: minor

## Added
- A model can bring collision parts: nodes of the `.glb` whose name starts with `UCX_`, each one convex piece. `ConvexHullColliderComponent` builds a hull per part, and contacts and sensors report them as one collider, so a bowl stays hollow.
- `artgen.py clean` makes the parts of a model; `--collision-parts` says how many at most, `0` for none. A model cleaned before has none until it is cleaned again.
- `--check-model`, `model_check`, `asset_import` and `artgen_accept` answer the count, `collisionParts`.

## Changed
- Experimental: a mesh node named `UCX_*` is no longer drawn and is left out of the mesh collider and of the vertex count. A model that used such a name for a visible part needs the node renamed.
