# Terrain (BECore)

Large ground as height maps: `HeightField` (the samples and the queries), `TerrainStrips` (beds for roads), `TerrainShaping` and `TerrainPainting` (what writes a height map and a weight map), `TerrainGeometry` (chunk meshes and their levels of detail), `TerrainComponent` (a tile on a node, registered with `SceneSpatialSystem`), `TerrainSets` (the chunk meshes of a scene's tiles), `TerrainChunkBuild` (the ground and the meshes made on a pool thread).

## A tile

- **One node, one tile:** its own height map, size and material, loaded and dropped with the node. Land larger than a tile is several nodes side by side; their border samples have to agree, nothing stitches them.
- **Placement:** the node's world position is the middle of the tile and the height 0 of its samples. A turn or a scale is not read (a `ReportProblems()` warning): queries stay a subtraction.
- **Height map** (`heightMap`): raw little-endian 16-bit samples, no header, square, 2^m + 1 a side (`.r16`; git has to treat it as binary). A sample of 0 is `minHeight`, 65535 is `maxHeight`. The first row is the -Z edge, each row runs from -X to +X, so an image with its top toward -Z lines up with it.
- **Loaded ahead:** `CollectAssets()` names the texture, the material file and a `.r16` height map, so a streamed piece reads them before it goes in and a web page downloads them. The attach takes the height map from the resource cache when it is there (`HeightMapResource`), else reads the file and stores nothing, so a tile outside streaming reads a rewritten file again. A height map under another name is only read at the attach.
- **Generated ground:** `SetHeights()` takes metres instead of a file, not saved, over the same `size`.
- **A rewritten file** is not watched: whoever writes a `.r16` calls `ReloadTerrainHeightMaps()` with the loaded scenes and the path as `heightMap` spells it. The call drops the cached `HeightMapResource` and the tiles read the file, so a writer evicts nothing itself. Generated ground stays.

## Streamed tiles

- **A tile is made ready before it goes in** (`PrepareAttach()`, asked by world streaming and, for an app that makes its nodes itself, by `PrepareSubtree()` of `Scene/NodePreparation.h`): its heights with the strips, its chunks and, where there is a camera and a GPU device, the meshes of the levels the camera asks for from where the tile will stand, uploaded. So its attach and its first draw make none of them on the main thread. The shape of its collider is made ahead too ("Collider").
- **The height map has to be in the resource cache** (or the ground to be `SetHeights()`'), else the attach does all the work itself.
- **The attach takes only what it would make now:** a field of the ground written since, a height map dropped from the cache (`ReloadTerrainHeightMaps()`) or other `SetHeights()` end the preparation, and the attach makes the ground anew. A new renderer or device takes the uploaded meshes alone.
- **Who cannot wait pays at the attach:** `LoadNow()`, the manual clock and a node nobody prepared.
- **The cost grows with the square of the side** (the samples, not the metres). Keep a streamed tile at 257 samples a side or below and cut larger land into more tiles: from 513 the shape alone can take most of a frame at 60 fps on a desktop PC (the benchmark `terrain-tile`, `.claude/rules/perf-project.md`), which a tile nobody prepared, a change of the ground in play and a single-thread build, where a shape is one slice, still pay.
- `nodesPerFrame` does not spread the work of one tile: it is one node.

## The surface

A cell is two triangles split along the diagonal from (x, z) to (x + 1, z + 1), as Jolt's `HeightFieldShape` splits it. Drawing, height queries and the collider read one `HeightField`, so they are one surface; arithmetic that another platform must repeat bit for bit stays in `HeightField.cpp` and `TerrainStrips.cpp` (no floating-point contraction).

`FindTerrainHeight(scene, x, z)` and `FindTerrainNormal` answer from the first enabled tile that covers the point; a hidden one answers too. `GetRevision()` moves when what is built from the samples is stale; a move of the node is no revision.

## Collider

`TerrainColliderComponent` (`Physics` module) on the tile's node makes a Jolt `HeightFieldShape` of the samples the tile is drawn with, on the node's or an ancestor's **static** `RigidBodyComponent`, in a 3D world only.

- It stands where the tile is drawn: turns and scales of the body and the nodes are taken out, the collider's `offset` is not read.
- A change of the terrain (its `GetRevision()`, a switch off, another component in its place) remakes the shape at the next step. A ground that is disabled or empty gives no shape and no error of the collider's.
- It cannot be a `sensor` or the shape of a character.
- **The shape of a prepared tile is made ahead** (`TerrainColliderComponent::PrepareAttach()`, `TerrainShapeBuild3D`) once its ground is there, in a scene with a 3D world, and the first step takes it if it is of the very `TerrainHeights` the tile has and for the scale of the world. Else the step makes it itself, also after any later change: a shape that came some steps later would make the physics depend on the speed of the machine. Both call `MakeTerrainShape3D()`, so the bits are the same.
- **Only the builder of the world may be given the shape made ahead** (`SetTerrainAhead()`): a builder writes the name of its collider into the shape, and the preview of the debug draw and the pick, which has none, would take it off the live one.

## Strips

`strips` are lines in the node's space that roads or paths lie along (`points`, `width`, `depth`, `shoulder`). The samples are reshaped from the file's (or `SetHeights()`') own at every change, so editing a strip leaves no trace of the old one. In the bed the ground is the line's height at its nearest point minus `depth`, cut and filled; over `shoulder` it blends back. A later strip wins, and a bed wins over any shoulder.

- The bed is wider than `width` by the diagonal of a cell on each side, so every triangle under the road has all its corners in it.
- **`depth` has to exceed the rise of the road over that diagonal**, or a corner uphill of a point stands above the road there.
- A coarse vertex takes the lowest bed sample within one stride of it, so no level of detail rises through a road.
- A road near the border of two tiles is listed in both where its bed or shoulder reaches the border: each tile shapes its own samples only, and the border samples have to agree. A coarse vertex likewise sees only its own tile's bed (below, "Levels of detail").

## Shaping

`ShapeTerrain()` takes the bytes of a `.r16` and returns the new ones; it reads no file and no scene. The tile's `size`, `minHeight` and `maxHeight` come with the bytes, since the file holds none of them: with other values the same operation gives other ground.

- **Units** are the tile's own metres, as a strip's points: x and z from its middle, heights above its node.
- The operations run in order on heights in metres; only the final height is clamped to the range and counted in `clipped`, so a step may leave the range and a later one bring it back.
- A sample no operation changed keeps its bytes. A parameter out of its domain refuses the whole call.
- **Neighbour tiles** agree on their border only if each operation gives them the same height there: `noise` with the world (x, z) of each tile's middle as its offsets, a `hill`, `flat` or `road` with its place moved into each tile's metres.
- A road bed in the file stays where it is; `strips` of the component are the road that may still move.

## Painting

`PaintTerrain()` makes the RGBA of a weight map from a height field and rules, over the tile as the height map lies (top row -Z, pixel centres inside the edges). The tile starts as layer 0 and each rule paints one layer over what is there, so the order matters and the weights of a pixel add up to one. `slope` is in degrees from level, `height` in metres above the node, both a smooth ramp from `from` to `to`, which may run downwards.

## Levels of detail

A chunk of `chunkCells` cells is culled and takes a level on its own: level l takes every 2^l-th sample, up to one quad. Cracks between chunks of different levels are closed by **skirts** (walls under the four sides), not by stitched indices, so no chunk or tile knows its neighbour. A skirt reaches twice as far down as any level of the chunk's edges leaves the full-resolution line, and no less than what the strips of the tile cut.

A wall keeps the normal of the ground above it and takes that ground's shadow, else the ground it hangs from would shadow it and show as dark slivers. A `Vertex3D` has no free channel, so the normal of a wall's foot is longer than unit and its length carries the way up (`kWallFootNormalLength`): the lit vertex stage (`Lit3D.slang`) makes it unit and raises the shadow lookup, and an app's own vertex shader that draws terrain normalizes the normal. The thin shadow left beside a chunk or tile border is another thing: a step between two levels shades the lower ground, the shadow of what is drawn.

A skirt is not enough between two tiles: a bed lowers coarse vertices of its own tile only, and the neighbour stays higher. So a side on the tile's border with a lowered vertex also carries a **wall up to the full-resolution line**, facing into the tile. With it, tiles of the same `chunkCells` whose border samples agree show no crack at any two levels.

## Drawing

`SceneSpatialSystem` draws a tile as one instance per chunk, so shadows, fog, environment and culling are those of any mesh. `lodDistance` is measured from the camera to the box of a chunk's samples.

- A mesh is made at the first use of a chunk at a level and kept until the tile leaves or its ground changes (`TerrainSets`). Letting go of them waits for nothing: the GPU device keeps a released buffer for the frames that read it (`IGpuBuffer`).
- **While the app plays, a draw does not wait for meshes:** they are made on the pool (`TerrainChunkBuild`) and uploaded a bounded number of bytes a frame, the nearest first. A chunk that takes another level keeps the nearest one it has until then. A tile whose ground changed keeps all its old chunks and goes over in one frame, since chunks of two grounds side by side have gaps no skirt closes; a ground that changes at every frame shows each time a build is through. So the picture may be a few frames behind `GetHeightField()` and the collider. A chunk with no mesh at all is made in the draw: a hole is worse than a long frame.
- **Everything is made in the draw** on the manual clock, while the scenes are edited and for a shot with an eye of its own (`SceneSpatialSystem::FindGroundWaitFrame()`): a replay must not depend on the speed of the machine, and a screenshot after an edit shows the edit.
- **The samples a tile is drawn with are never written again** (`TerrainHeights`): a change makes another object, so a pool thread reads the one it was given.
- `material` is that of a mesh renderer (`Scene/Spatial/CLAUDE.md`, "Materials"); u and v run from 0 to 1 over the whole tile.
- A terrain tile is picked only where it has a collider, as a shape that draws nothing: without a click target of its own it covers none behind it.

### Layered material

`material.materialPath` names a file of the stock `Terrain` family (`Renderer/Material/CLAUDE.md`):

```xml
<Material shader="Terrain">
  <parameters>
    <item name="repeats" x="32" y="24" z="24" w="8"/>
    <item name="tint0" x="0.9" y="1" z="0.8"/>
    <item name="roughness" x="1" y="0.9" z="0.8" w="0.6"/>
  </parameters>
  <textures>
    <item name="weightMap" texturePath="assets/terrain/weights.png"/>
    <item name="layer0" texturePath="assets/terrain/grass.png" wrapU="Repeat" wrapV="Repeat"/>
    <item name="layer1" texturePath="assets/terrain/dirt.png" wrapU="Repeat" wrapV="Repeat"/>
    <item name="layer2" texturePath="assets/terrain/rock.png" wrapU="Repeat" wrapV="Repeat"/>
    <item name="layer3" texturePath="assets/terrain/sand.png" wrapU="Repeat" wrapV="Repeat"/>
  </textures>
</Material>
```

The weight map lies over the tile as the height map does: its top row is the -Z edge.

