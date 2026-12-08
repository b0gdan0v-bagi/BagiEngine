# The sources of BagiStress

The app, its flags, scenes, control API and the two measuring modes: `tools/stress/CLAUDE.md`. Here: the scene `sprites` with the loads on top of it, the scene `ui`, a browser's page, and the 3D scenes `cube`, `cubes` and `crowd`.

## The `sprites` scene

`SpriteField` (pure) places sprite `i` of `count`: position, size, spin and the cell of the atlas depend on the index alone (`StressRandom.h`: a draw of `BECore::Rng` keyed by index and property, never `std::rand` or the `std::` distributions: the numbers must not differ between standard libraries), so a bigger count keeps the first sprites where they are. The atlas and the blend mode are what a batcher sees: by default consecutive sprites share them (`count / atlases` per atlas, `kBlendRunLength` per blend mode: the way a game sorts), `--stress-interleave` changes both on every sprite (the worst case). So the runs depend on the count, and a count change re-applies atlas and blend mode to the kept nodes (once, not per frame).

`StressSpritesComponent` makes `count` child nodes of its node (`TransformComponent` + `RectComponent` + `SpriteRendererComponent`, one shared name) when `StressState::Version()` moved: it appends at the tail or removes from the tail, never rebuilds. The atlases are made once at the first update with `IRenderer::CreateTexture` (`SpriteField::MakeAtlasPixels`; the renderer can be missing at `OnAttached`) and handed to the sprites with `SetTexture`; at `ApplicationCleanUpEvent` it waits for the GPU and lets go of them before the renderer dies. Without a load that moves the field, a steady frame only adds `spin * deltaTime` to the degrees of each transform through cached pointers. One `IRenderer` call per sprite, which is what the renderer's batcher gathers; `--stress-no-batching` turns the batcher off at the first update of `StressRunComponent` (the comparison of a GPU backend with and without it).

## Loads

A load is a flag of this scene, not a scene of its own: they combine, and the control API and the scene file do not change. `StressSettings::load` holds them, and the line of a run carries a key for each, so two lines say whether they measured the same thing. Without a flag the field is the plain one.

- **Sprite size** (`--stress-sprite-size=S`, key `spriteSize`): every sprite is a square of side `S`, still placed inside the field. Large sprites overlap many deep, so the load is overdraw: the GPU's fill (`gpuMs`) grows with `count * S^2` while the CPU side stays that of the count.
- **World** (`--stress-world=W`, key `world`): the field is `W` x `W` views. `count` stays the count of the whole field, so about `count / W^2` sprites are on screen. The engine has no 2D camera, so the app emulates one: `CameraOffset` goes to and fro over the field and each frame every sprite's position is its place in the field minus that offset. The shift is therefore part of `updateMs`. A world of one view writes no position, so the plain run pays nothing for the load.
- **Churn** (`--stress-churn=K`, key `churn`): every update removes the `K` oldest sprites (all of them when `K` exceeds the count) and appends `K` new ones, so the count stays; sprite `i` of the field is then `Place` of a serial that the churn moves on. All are removed before the new ones are made, so the pools hand the same blocks out again and a steady churn frame allocates nothing. What it costs: the node and component pools; `SceneNode::RemoveChild`, which searches the flat child list from its tail and shifts what follows (the oldest child is the worst case of both); the update list's removal scan; and a full draw list rebuild. Each sprite node gets a child `Life` with a `StressLifeComponent`, so the update list churns as the draw list does; a child and not a fourth component, because a node keeps three without a heap block. The draw list therefore holds two nodes per sprite. Compare `K` with 1 for the price of spawning, 1 with 0 for the price of rebuilding at all.
- **Mix** (`--stress-mix`, key `mix`): `count` stays the count of the objects, and `MixKindOf` makes `kMixSpriteParts` of `kMixParts` of them sprites and the rest texts, hexagons (`StressShapeComponent`) and looping particle emitters on the atlases; `MixLayerOf` puts each node on one of `kMixLayers` layers, so every layer holds all kinds in scene order. Only the sprites spin, follow the atlas runs and are covered by culling: the others draw themselves, off screen too. What breaks a batch: a text's glyphs are quads of the font atlas, so they batch only with neighbouring texts, and a `DrawGeometry` (a shape, an emitter) is gathered like a quad, so only another texture or blend mode breaks at it; a backend that draws geometry at once (the headless one, `.claude/rules/rendering-module.md`, "Batching") submits what is open instead. An emitter's live particles stay where they were born, so in a world larger than the view they do not follow the emulated camera. A steady mixed frame allocates nothing; a mixed churn frame does (the text and the particle pools are made per spawn, and neither component is pooled), and an emitter connects to two event channels when it is attached, which searches their listeners.

## The `ui` scene

`UiField` (pure) lays N labels on a grid and picks their texts, both from the index and the count alone. The columns follow the aspect of the view and `kUiCellAspect` (a label is a sentence, so a cell stays wide whatever the count), the font size follows the row (14..28), and the grid always fits the view. The text of label `i` is a view of a static table: the even labels are English sentences, the odd ones Russian, from pools of 16 each (so the glyph atlas stays small), every 8th is a `{#stress.label.<k>}` key of `config/UIStrings.xml` (the labels a language switch rewords) and the 5th and the 8th of every eight name a `{count}` or `{last}` variable. `{last}` (the index of the last label) stands where a per-label `{index}` would: `UIVars` are global, so one value cannot be a label's own index.

`StressUiComponent` sits on the node `Field` beside its `UICanvasComponent` (`Screen`, `ScaleWithScreen` 1920 x 1080, no elements in the file) and adds `UIElement` + `UITextComponent` children of the canvas root when `StressState::Version()` moved: append or remove at the tail, and a count change gives every kept label its cell again, because the grid changes with the count. One `Invalidate()` per change, the variables set with the count (an equal value re-expands nothing). A language change is one `UIStrings::SetLanguage`: the strings' own version rewords the key labels at the next draw, no label is touched. A steady frame does nothing in the component; the cost is the canvas's layout cache, the text layout cache and the glyph quads, which is what the scene measures. The text is `wrap="false"` with the default ellipsis: a cell that is too small shows less, and the layout validator would report such findings, which is expected for a stress field and never asserted.

## The `cube` scene

The XML example of the engine's 3D components (`src/Modules/BECore/Scene/Spatial/CLAUDE.md`): a camera, a light with a shadow, a rounded box with a face material, a floor plane, and 2D nodes over them. `config/SceneConfig.xml` places all of it; `StressCubeComponent` only turns the cube's node from the game clock.

- **No 3D** (the SDL renderers: a headless run, a page whose overlay names one): the engine's one `LOG_ERROR` and the 2D alone. The smoke expects that line and the QA monkey stays off the scene.

## The `cubes` scene

The 3D load: `count` cubes over a floor, `count + 1` instances of one mesh and (but the floor) one texture, each with a tint and a model matrix. A frame is three instanced draws (everything into the shadow map; the cubes and the floor apart into the picture), so the load is the vertices and the per-instance data, not the draw calls. `--stress-no-shadow` leaves the map and its draw out. There is no 2D node, so the draw counters of a run are the 3D draws alone.

- **`CubeField` (pure)** stands the cubes on a square grid inside a fixed square of the floor: the cubes shrink as the count grows, and camera, light and shadow radius stay, so every cube is always in the picture and the count changes the instances, not what is looked at.
- **Two stages of a run:** `StressCubesComponent` writes the model matrices in the scene update (`updateMs`) and records the passes in `OnDraw()` (`drawMs`). The instances are made again only when the state's version moved or the stage let go of them; a steady update allocates nothing.
- **No 3D** (as the scene `cube`): one `LOG_ERROR` per renderer, and nothing drawn: there is no 2D.
- **Lifetimes** are `StressStage3D`'s (the `Renderer3D`, the scene, the mesh, the checker and the one error): what was made belongs to the renderer of that `GetId()`; it goes, after `WaitIdle()`, for another renderer, with the component, and on `ApplicationCleanUpEvent`, which comes before the renderer's own `Destroy()`. The instances go with it, so the component fills an empty scene again.

## The `crowd` scene

The animated load, made of what a game would use: each character is a node with a `TransformComponent`, a `ModelRendererComponent` and an `AnimatorComponent` (`src/Modules/BECore/Scene/Spatial/CLAUDE.md`), so a run pays their update and their draw. All show one file, `assets/models/crowd_figure.glb` (the engine's own, written by `tests/BECore/ModelData/make_sample_glb.py`), so the crowd is one instanced draw per pass and the floor another. Camera, light and floor are in `SceneConfig.xml`.

- **`CrowdField` (pure)** is to the characters what `CubeField` is to the cubes. The clip, its start and speed, and the wave over the upper body depend on the index alone, so the crowd is out of step and a bigger count keeps what the first ones play.
- **Two stages of a run:** `updateMs` is the animators (clips, blends, joint matrices); `drawMs` the instances, the joint block and the two passes. `StressCrowdComponent` only makes and removes nodes, when the state's version moved.
- A frame holds the joint matrices of every character in one block of limited size (`Renderer/Gpu/GpuValidation.cpp`): above it the crowd is not drawn and the renderer says so. The ramp's budget ends far below.
- **No 3D:** the one `LOG_ERROR` of the engine's 3D system, and nothing drawn; the animators still run.

## In a browser's page

A page has no command line, no stdout a phone can show and nothing to quit to (`StressPage`).

- The flags are the `stress-*` parameters of the address. The app reads them, not `web/shell.html`: no game's page changes, and an address cannot pass an engine flag.
- Where a desktop run quits (its line, or the refusal of a 3D scene) the page goes on and shows the text over itself with the user agent, which names the device. A wrong flag is shown the same way: it would otherwise leave a scene that never measures.
- `Present` on a page can wait out the refresh, so `cpu` of a light scene is already a whole interval: devices are compared with the measure `frame`.

