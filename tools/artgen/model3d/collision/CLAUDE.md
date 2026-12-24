# Collision parts of a model

The cleanup (`../blender_clean.py`) gives a model the simplified shape the engine collides with: objects named `UCX_<name>_<NN>`, one convex part each, without material, parent or skin, `<name>` from the file. The engine takes them as collision parts and never draws them (`src/Modules/BECore/Model/CLAUDE.md`, "Collision parts"). `collision_names.py` (no `bpy`) says what a part is for every script of `model3d/`.

## The contract of `blender_collision.py`

- **At rest:** parts are taken from the drawn meshes as the written file places them without a clip: the bind pose of a skin, the node's rest transform. A part is static and follows no bone and no animated node. An imported object holds the values of the first clip, so the parts are measured on a second import of the export without its animations.
- **Parts somebody made stay.** A file with a `UCX_` mesh keeps those as they came (not decimated, not counted as the model's triangles or bounds) and gets no other, whatever the number asked for.
- **A part is a hull** that covers the surface of its piece, so a solid's inside may have a gap no query can reach from outside. One thinner than the engine could take is not written (it refuses a whole collider for one flat hull); a model without volume gets none, and the report's `collision.reason` says why.
- **One input and one Blender version give one answer:** nothing is random.

## The algorithm

- **Empty space** is a grid of cell centres reached from outside without crossing the surface. It needs no watertight mesh and no consistent solid: holes smaller than a cell are closed, and the cap of a cut lies inside the solid, so it never counts against a part.
- **Waste** of a hull is the empty cells it fills, weighted by their distance to the surface. The unweighted volume prefers slicing a ring into slabs, each of which still covers the hole.
- **Split:** the piece with the most waste is cut by an axis plane until no hull reaches farther than the threshold into empty space, to more pieces than asked: a ring or a cup gains nothing from its first cut. Cuts through coordinates that many vertices share are tried, so a step or a wall is cut exactly.
- **Merge:** pieces whose joint hull stays within the threshold are joined, then the cheapest pairs down to the number asked. So a budget smaller than the shape needs fills part of a hollow.
- A hull is reduced to the vertex budget by keeping the points farthest out, so a part is never larger than its piece.
- **No cut loses geometry:** one that would leave a side too thin to be written is not made, so a concave model of a few centimetres or with thin walls keeps fuller parts instead of gaps.

No library (CoACD, V-HACD): `mathutils` and the numpy Blender ships. The hull is its own: `bmesh.ops.convex_hull` returns broken hulls for points that nearly coincide.

## The other scripts

`views` and a batch scene hide parts and leave them out of bounds and triangle counts. The rig neither weighs nor binds them and writes them back where they were. A publish's budget warnings do not count them. A level export makes no place of a loose one (it names it): a part belongs to the collection of its piece.

## Settings

`collision` of `../export_settings.json`: `parts` (the most; 0 makes none, 1 one hull), `vertices` (of one part) and `concavity` (the threshold, a share of the model's longest side). A preset's `cleanup.collisionParts` and `--collision-parts` of `artgen.py clean` and `stock --clean` replace `parts`. The report's `collision`: `parts`, `vertices` (all parts), `kept` (they came with the file).
