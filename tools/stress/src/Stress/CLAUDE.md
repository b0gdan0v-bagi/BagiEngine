# The sources of BagiStress

The app, its flags, control API and the two measuring modes: `tools/stress/CLAUDE.md`. Here: each scene and a browser's page; the contract of a component is on its class.

## The `sprites` scene

`SpriteField` derives sprite `i` from its index alone (never `std::rand` or the `std::` distributions, whose numbers differ between standard libraries), so a bigger count keeps the first sprites where they are.

- **What a batcher sees** is the atlas and the blend mode. By default consecutive sprites share them, the way an app sorts; `--stress-interleave` changes both on every sprite (the worst case).
- **One `IRenderer` call per sprite** for the batcher to gather; `--stress-no-batching` turns the batcher off, the comparison of a GPU backend with and without it.
- **The atlases** are made at the first update (the renderer can be missing at `OnAttached`) and let go of at `ApplicationCleanUpEvent`, after waiting for the GPU, before the renderer dies.

## Loads

A load is a flag of this scene, not a scene of its own: they combine, and the control API and the scene file do not change. The line of a run carries a key for each, so two lines say whether they measured the same thing.

- **Sprite size** (`--stress-sprite-size=S`, key `spriteSize`): every sprite is a square of side `S`. Large sprites overlap many deep, so the load is overdraw: `gpuMs` grows with `count * S^2` while the CPU side stays that of the count.
- **World** (`--stress-world=W`, key `world`; `cubes` takes it too): the field is `W` x `W` views and `count` stays the count of the whole field, so about `count / W^2` sprites are on screen. The engine has no 2D camera, so the app emulates one that goes to and fro, moving every sprite each frame: the shift is part of `updateMs`. A plain run writes no position.
- **Churn** (`--stress-churn=K`, key `churn`): every update removes the `K` oldest sprites (all when `K` exceeds the count) and appends `K` new ones. All are removed before the new ones are made, so the pools hand the same blocks out again and a steady churn frame allocates nothing. It costs the node and component pools, `SceneNode::RemoveChild` (the oldest child is its worst case), the update list's removal scan and a full draw list rebuild. Each sprite node gets a child `Life` with a `StressLifeComponent`, so the update list churns as the draw list does (a node keeps only three components without a heap block), and the draw list holds two nodes per sprite. Compare `K` with 1 for the price of spawning, 1 with 0 for the price of rebuilding at all.
- **Mix** (`--stress-mix`, key `mix`): `count` stays the count of objects, part of them sprites and the rest texts, hexagons and looping particle emitters, over several node layers. Only the sprites spin, follow the atlas runs and are culled: the others draw themselves, off screen too. A text batches only with neighbouring texts (its glyphs are quads of the font atlas); a shape's or emitter's `DrawGeometry` is gathered like a quad, except on a backend that draws geometry at once (`.claude/rules/rendering-module.md`, "Batching"). Live particles stay where they were born, so in a larger world they do not follow the emulated camera. A steady mixed frame allocates nothing; a mixed churn frame does (text and particle pools are made per spawn, and neither component is pooled), and an emitter's attach searches the listeners of two event channels.

## The `entities` scene

`count` nodes with a transform and a looping tween each: the scene draws nothing and costs the update of the nodes and the tweens. The reflected flag `markers` makes them visible; only the demo's copy sets it, so the benchmarks draw nothing.

- **A shrink resets the tail's `ScopedTween`s before the nodes go** (`Animation/CLAUDE.md`), so the tween count drops with the count.
- **The tweens loop, none is restarted from `onComplete`,** which would move it to the tail of the walk: the walk stays in node order, so an old field should cost what a young one does (benchmark `stress-entities-aging`).
- **The tweens run on the global `TweenManager`, not on the scene:** they keep running when another scene is shown, so `set_scene` in one run leaves the entities' tweens in the next scene's measure.

## The `ui` scene

A grid of `count` labels that always fits the canvas's view, some of them `{#key}` strings (which a language switch rewords) or with a variable; `{last}` stands where a per-label `{index}` would, since `UIVars` are global. A steady frame does nothing in the component: what the scene measures is the canvas's layout cache, the text layout cache and the glyph quads. A small cell ends in an ellipsis, so layout validator findings are expected and never asserted.

## The `physics` scene

`count` balls in a box, in Box2D. They shrink as the count grows and `unitsPerMeter` follows the radius, so Box2D never works at sizes it is not made for.

- **A change of `StressState::Version()` rebuilds every ball,** unlike the other scenes: the size depends on the count, and a measured state should not depend on its history. The world is built with `--stress-physics-threads`.
- **Shaken** (`--stress-physics-mode=shaken`, the default): the worst case. The balls never sleep, and each fixed step drives the kinematic box to the next place of a closed path (a place, not a speed, so nothing drifts), by less than a radius, with thick walls, so no ball passes one.
- **Settled** (`--stress-physics-mode=settled`): the best case, everything asleep, the balls at rest in short columns on shelves, none touching. Box2D sleeps by island, so each column is its own: the shelves are shapes of the static body of `Field`, which links no islands, while a kinematic body would link all that touches it.
- **Ready to measure** (`StressContext::IsReadyToMeasure()`), which a rebuild takes back: shaken after `kShakenReadySteps`, settled once no body is awake or after `kSettledReadySteps` (without a warning: `awakeBodies` says it). Only the physics scenes are ever not ready.
- **The keys of a run's line** are 0 without a physics world, except `physicsMode`, the flag's value. `physicsThreads` is what the built world runs with, not what the flag asked. `stepMs` is the library's own time of a frame's last step (no value when none ran, as `gpuMs`); the engine's sync and transform writes are in `updateMs` and `workMs`. `contacts` are the pairs Box2D tracks, touching or only close. `awakeBodies` counts the balls and the kinematic box, never the static `Field`. A sample joins the physics read in a frame with that frame's `FrameStats`, which come one update later.
- **Churn** (`--stress-churn=K`): every fixed step, not every frame (so no ball goes before the world has seen it), and only once ready (the pile must settle), the `K` oldest balls are removed and as many made, each at rest where its predecessor was. All removals come first, and a steady churn frame allocates nothing, neither in the engine nor in Box2D (`Physics/CLAUDE.md`, "Hooks").

## The `physics3d` scene

The same load in Jolt: `count` objects in a box, shrinking as the count grows while the box and the world's scale stay in metres. The rules of `physics` hold (rebuild at every version change, ready to measure, churn, the keys); the differences:

- **Shapes:** `--stress-physics-shape=sphere|box|capsule|hull|mixed`.
- **Floor** (`--stress-physics-floor=box|mesh`): `mesh` adds a one-sided `MeshColliderComponent` wave over the box slab, which stays as a net under it, and lays objects and shelves higher. The models are written by `assets/make_physics_models.py` and committed.
- **Shaken** moves the box slower than the 2D path: it has no lid, and a faster floor threw the pile out. **Settled** stands each layer on a static shelf.
- **Churn** of hulls cooks nothing again in steady state: removals and makes fall in one sync pass (`Physics/Jolt/CLAUDE.md`).
- **It draws nothing** unless the reflected field `meshes` is set (only the demo's copy sets it): a physics benchmark measures the world, and a run that draws 3D refuses to measure where there is none.
- The keys `physicsShape` and `physicsFloor` are the flags' values in every scene.

## The `cube` scene

The XML example of the engine's 3D components (`src/Modules/BECore/Scene/Spatial/CLAUDE.md`); the component only turns the cube.

- **No 3D** (the SDL renderers: a headless run, a page whose overlay names one): one line of the engine, Info in a headless run, else an Error, and the 2D alone. The smoke expects that line and the QA monkey stays off the scene.

## The `cubes` scene

The 3D load: `count` cubes over a floor, instances of one mesh, in three instanced draws (everything into the shadow map; the cubes and the floor apart into the picture): the load is vertices and per-instance data, not draw calls. With no 2D node, a run's draw counters are the 3D draws alone.

- **The cubes shrink as the count grows** while camera, light and shadow radius stay, so every cube is always in the picture and the count changes the instances, not what is looked at. `--stress-world=W` is the exception, the culling load: field and floor are `W` times wider under the same camera and light box.
- `--stress-no-shadow` leaves the shadow map out; `--stress-no-culling` (the crowd's too; key `culling`) draws what is out of view.
- **The quality level** limits this scene as it does a component's (`rendering-module.md`, "Quality levels"): the scene is its own, so the component calls `ApplyRenderQuality()` and builds again when the level changes.
- **Post chain** (`--stress-post=<steps>`, key `post`; the crowd's too): a comma list of `tonemap`, `bloom`, `fxaa`, `lut`, `vignette`, `dof` (depth of field, a lens that leaves most of the picture blurred, so its passes do their work), `taa` (temporal anti-aliasing), `motionblur` (the motion blur, its shutter open far longer than a camera's, so what turns and walks streaks by several pixels; `motion` is the view), `ssr` (screen-space reflections) or `all` puts those steps on the 3D camera with fixed settings (`StressPost.h`), and any step turns the tonemap on. `depth`, `normals` or `motion`, one at a time and not part of `all`, shows in the picture's place that view of the lit pass's depth or of the motion vectors. The line of a fixed run says `post` and `outputWidth` / `outputHeight` (a step costs per pixel). Cost: `tools/perf/stress_post.py`, `rendering-module.md` "What the steps cost".
- **Reflections** (`ssr`) need a surface smooth enough to reflect: the floor of `cubes` is made so while the step is on, and `tonemap+ssr` against `tonemap` is the cost of one floor's reflections. The other 3D scenes have none, so the step costs them nothing there.
- **Decals** (`--stress-decals=n`, key `decals`): `n` boxes in a square grid on the floor, textured and plain in turn, so two draws. They keep their size, so a large count reaches past the view and what is out of it is culled; a decal costs the pixels it covers, so compare `gpuMs`. No key holds the number drawn: `primitives` grows by one for each. Cost: `rendering-module.md`, "Decals".
- **Ambient occlusion** (`--stress-ao=<quality>`, key `ao`; the crowd's, the vegetation's and the terrain's too, on their cameras): a flag apart from the post steps, needing no tonemap, with a fixed strength and radius (`StressPost.h`). The quality level limits it as it does the steps.
- **Two stages of a run:** the model matrices are `updateMs`, the recording of the passes `drawMs`. A steady update allocates nothing.
- **No 3D** (as `cube`): one line per renderer and nothing drawn.
- **Lifetimes** are `StressStage3D`'s: what was made belongs to one renderer and goes, after `WaitIdle()`, for another, with the component and on `ApplicationCleanUpEvent`, before the renderer's `Destroy()`; the instances go too, so the component fills an empty scene again.

## The `crowd` scene

The animated load, made of what an app would use, so a run pays the update and the draw of real components. All characters show `assets/models/crowd_figure.glb` (`tests/BECore/ModelData/make_sample_glb.py`; BagiDemo ships a byte copy), so the crowd is one instanced draw per pass and the floor another. What a character plays depends on its index alone, so a bigger count keeps what the first ones play.

- **Levels of detail** (`--stress-lod`, key `lod`): the same figure, skin and clips from `crowd_figure_lod.glb` (the demo has no copy), with lower levels and never dropped (`src/Modules/BECore/Model/CLAUDE.md`): `triangles` says what they save, `drawMs` what choosing them costs.
- **Two stages of a run:** `updateMs` is the animators (clips, blends, joint matrices); `drawMs` the instances, the joint block and the two passes.
- The joint matrices of all characters share one block of limited size (`Renderer/Gpu/GpuValidation.cpp`): above it the crowd is not drawn and the renderer says so.
- **No 3D** (as `cube`): the one line of the engine's 3D system, and nothing drawn; the animators still run.

## The `vegetation` scene

The load of the engine's scattered models and its wind, made of real `ModelScatterComponent`s as an app's field is. `VegetationField` derives plant `i` from its index alone, and the field's size is fixed: the count changes how close the plants stand, never how far they reach.

- **The camera stands over one edge** of the field, so every count has meshes close by, flat pictures further out, the fade of grass and flowers and the trees beyond it in one picture. A small count may have no tree.
- **A run counts draws of what is in view:** the groups of a field are culled, so `primitives` is below what the count alone would give. `--stress-no-culling`, `--stress-no-shadow` and `--stress-post` act as in `cubes`.
- **The wind** is the scene file's `WindComponent` and moves in the shaders: the picture changes with the game clock while a steady frame does nothing in the component.
- **The models** (`assets/models/vegetation_*.glb`, written by `assets/make_vegetation_models.py`) are copied into BagiDemo.
- **No 3D** (as `cube`): the engine's one line, and nothing drawn.

## The `terrain` scene

The load of the engine's terrain (`src/Modules/BECore/Terrain/CLAUDE.md`): real `TerrainComponent`s over `SetHeights()`, so chunk selection, culling and the chunk meshes are what an app pays. `TerrainField` derives the ground of a tile from its place alone, as one seeded function over the scene, so neighbours agree along their borders and a road goes on from tile to tile.

- **The field grows away from the camera and sideways** with the count, which therefore changes how much is far off (coarse levels, culled chunks, beyond the shadows) more than what is near.
- **The component builds at most `kMaxTerrainTiles`** and the state still says the asked count, so a ramp's number past it measures no more load.
- **The camera stands still**, so `drawCalls` and `primitives` of a run repeat: a chunk in view is one draw in each pass. A chunk's mesh is made the first time it is seen, within the warm-up.
- **Layers** (`--stress-terrain-layers=off|plain|detiled`, key `terrainLayers`): `off` (the default, what the benchmarks run) is a plain tint with no material file; `plain` gives the tiles the four-layer `Terrain` material, `detiled` the same with `detile` and `variation`, so `gpuMs` of the two says what hiding the repeat costs. The patterns of the layers make the repeat plain to see. The road's strip is drawn alike in all three. Materials and pictures are written by `assets/make_stress_terrain.py` and committed.
- **No 3D** (as `cube`): the engine's one line, and nothing drawn.

## The `ride` scene

The load of a streamed world (`src/Modules/BECore/Scene/Streaming/CLAUDE.md`): `StressRideComponent` gives the `WorldStreamingComponent` beside it a square grid of pieces (`RideField`) and moves the camera over them, so tiles are read, put in, drawn at new levels and dropped all the time. It looks for long frames: read `workMsMax` and `workMsP99`, not the median.

- **Every piece is one node file,** `nodes/StressRideTile` with `terrain/stress_ride.r16`, both written by `assets/make_stress_terrain.py`. The opposite borders of the tile agree after the road's bed is cut too, or the world would have steps. The main thread pays for each copy what it would for a tile of its own; only the height map, read once and then cached, costs less than a world of files would.
- **The camera moves a distance per frame, not per second,** so a slow machine and a fast one bring the same tiles in the same number of frames. What differs is how many frames a tile takes to come, which on the real clock depends on the machine.
- **Measure on the real clock.** On the manual clock the streaming shows every wanted piece in the update that wants it, which is another path.
- **The camera waits for the world:** it stands at the start until nothing is pending, which is also when the scene is ready to measure. Any change of the state starts the ride again; the tiles that are held stay, so a ride after another one starts with more of them than the first.
- **The count is the size of the world,** up to `kMaxRideTiles`; how many tiles are shown follows from the load distance of the scene file, so a count that gives a path longer than the run changes little.
- **No 3D** (as `cube`): the engine's one line, and nothing drawn.

## In a browser's page

A page has no command line, no stdout a phone can show and nothing to quit to (`StressPage`).

- The flags are the `stress-*` parameters of the address, read by the app and not by `web/shell.html`: no app's page changes, and an address cannot pass an engine flag.
- Where a desktop run quits (its line, or the refusal of a 3D scene) the page shows the text over itself with the user agent, which names the device; a wrong flag too, or the scene would never measure.
- `Present` on a page can wait out the refresh, so `cpu` of a light scene is already a whole interval: devices are compared with the measure `frame`.
