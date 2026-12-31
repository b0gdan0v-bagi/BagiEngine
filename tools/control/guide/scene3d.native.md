## Ground from nothing: height map and weight map
<!-- keywords: make terrain, terrain from nothing, height map, weight map, hills, landscape, paint ground -->

No file of the person's is needed. Pick the tile once (here 64 x 64 m, heights 0 to 20): every call and the component take these numbers.

1. `asset_make(kind="heightmap", name="<name>", size=129)`: `assets/terrain/<name>.r16`, flat at the lowest height.
2. `terrain_edit(path="assets/terrain/<name>.r16", tile_size={"x": 64, "y": 64}, min_height=0, max_height=20, ops=[{"op": "level", "height": 3}, {"op": "noise", "amplitude": 1.5, "wavelength": 20}, {"op": "hill", "x": 14, "z": -10, "radius": 12, "height": 7}, {"op": "flat", "x": 0, "z": 0, "radius": 6, "height": 3}])`. Level first: what goes below `min_height` is cut off.
3. A picture per ground: `asset_import` of the person's, else plain colours: `asset_make(kind="square", name="<name>_grass", color="#4a7a3a")`, `asset_make(kind="square", name="<name>_rock", color="#7a7a72")`, `asset_make(kind="square", name="<name>_sand", color="#c8b078")`, `asset_make(kind="square", name="<name>_road", color="#55504a")`.
4. `terrain_paint(path="assets/terrain/<name>_weights.png", height_map="assets/terrain/<name>.r16", tile_size={"x": 64, "y": 64}, min_height=0, max_height=20, rules=[{"layer": 1, "where": "slope", "from": 20, "to": 35}, {"layer": 2, "where": "height", "from": 6, "to": 9}, {"layer": 3, "where": "road", "points": [{"x": -32, "z": 0}, {"x": 32, "z": 0}], "width": 4}])`: layer 0 is everywhere else.

Change the shape with `terrain_edit` again (`undo=true` takes one back), then paint again with `replace=true`. Next: its material and node.

## Ground from nothing: material, node, walker
<!-- keywords: terrain material, walk on terrain, terrain collider, character on terrain, ground node -->

After the height map and weight map:

1. `doc_open(path="assets/terrain/<name>.material.xml", create="material", of="Terrain")`; its `id` is the `document` below.
2. `doc_put(document=..., path="textures", value={"weightMap": {"texturePath": "assets/terrain/<name>_weights.png"}, "layer0": {"texturePath": "assets/textures/<name>_grass.png", "wrapU": "Repeat", "wrapV": "Repeat"}, "layer1": {"texturePath": "assets/textures/<name>_rock.png", "wrapU": "Repeat", "wrapV": "Repeat"}, "layer2": {"texturePath": "assets/textures/<name>_sand.png", "wrapU": "Repeat", "wrapV": "Repeat"}, "layer3": {"texturePath": "assets/textures/<name>_road.png", "wrapU": "Repeat", "wrapV": "Repeat"}})`, then `doc_save(document=...)`.
3. One node needs `PhysicsWorld3DComponent`: if `scene_find(component="PhysicsWorld3DComponent")` lists none, `scene_add_node(name="World", components=[{"type": "PhysicsWorld3DComponent"}])`.
4. The view, before the ground (else a warning): `scene_add_node(name="Camera", components=[{"type": "TransformComponent", "y": 14, "z": 26, "rotation": "-28,0,0"}, {"type": "Camera3DComponent"}])` and `scene_add_node(name="Sun", components=[{"type": "TransformComponent", "rotation": "-50,30,0"}, {"type": "DirectionalLightComponent"}])`.
5. `scene_add_node(name="Ground", components=[{"type": "TransformComponent"}, {"type": "TerrainComponent", "heightMap": "assets/terrain/<name>.r16", "size": {"x": 64, "y": 64}, "minHeight": 0, "maxHeight": 20, "material": {"materialPath": "assets/terrain/<name>.material.xml"}}, {"type": "RigidBodyComponent", "bodyType": "Static"}, {"type": "TerrainColliderComponent"}])`
6. A walker above the ground: `scene_add_node(name="Hero", components=[{"type": "TransformComponent", "y": 8}, {"type": "CharacterControllerComponent"}, {"type": "CapsuleColliderComponent", "radius": 0.3, "height": 1.8}])`.

`scene_save` keeps the scene; a script places things with `GetHeightAt(x, z)` of the `TerrainComponent`.

## Ground from nothing: hide the repeat
<!-- keywords: terrain repeats, tiling, texture repeat, detile, variation -->

For a ground whose pictures show as a grid, after its material:

1. `doc_open(path="assets/terrain/<name>.material.xml")`; its `id` is the `document` below.
2. `doc_put(document=..., path="parameters.repeats", value={"x": 16, "y": 16, "z": 16, "w": 16})`: whole numbers, for tiles that meet.
3. `doc_put(document=..., path="parameters.detile", value={"x": 6, "y": 6, "z": 6, "w": 6})`: for each layer the side in metres of a cell, one to two repeats of it (tile size / repeats); 0 is off.
4. `doc_put(document=..., path="parameters.variation", value={"x": 0.3, "y": 0.3, "z": 0.3, "w": 0.3})`: lighter and darker ground, 0 to 1.
5. `doc_save(document=...)`.

## Finding what makes a 3D scene heavy
<!-- keywords: heavy scene, slow 3d, frame_costs, too many triangles, draw calls, shadow cost, optimize -->

While the scene is shown in the Viewport (`play()` first for what only the running app spawns):

1. `frame_costs(limit=10)`: the heaviest sources with their nodes. `drawn: false` carries a `note` with what to change first.
2. Many `triangles` of one model with `levels: 1`: give it levels (topic `scene3d`, "Levels of detail for a heavy model"), then `frame_costs` again.
3. Many `drawCalls`: `frame_costs(sort="drawCalls")`. Copies of one mesh or model with one material are drawn together, so give the look-alikes one material.
4. Large `shadowTriangles`: on the `DirectionalLightComponent` lower `shadowCascades` or `shadowDistance` with `scene_set` (`castShadow` false takes the shadow map away) and compare.
5. A phone draws less than the desktop: `render_quality_preview(platform="android")`, then `screenshot()` and `frame_costs` again; `render_quality_preview(level="off")` ends it.
6. The models have levels and the phone's level still draws too many triangles: `doc_open(path="config/RenderQualityConfig.xml")`, `doc_set(document="config:RenderQualityConfig", path="medium.modelLodSkip", value=1)` (or `low`), `doc_save(document="config:RenderQualityConfig")`, which writes the project's own file. The editor reads it at start, so ask the person to restart it, then preview again.
7. One model still draws too many triangles at a distance and its levels came with the file (or the file changed since they were made): `model_make_lods(path=path, replace=true)`, with the `.glb` that `frame_costs` names, makes the engine's own in their place; its `warnings` say what it removed.
8. A level thins a field that something else is placed by (colliders of your own): `scene_set(node="Field", component="ModelScatterComponent", path="thinByQuality", value=false)` keeps its copies at every level.

## Replace a model and look at it from three sides
<!-- keywords: replace model, swap model, new model version, compare model, previous version, three sides -->

`assets/models/<name>.glb` is shown by a node of the scene, `<node>`. No node is added and no file is deleted.

1. `model_check(source="assets/models/<name>.glb")`: note whether `levels` has more than one entry.
2. `asset_import(source="<file>", folder="assets/models", name="<name>", replace=true)`: what names the path takes the new model. On `needs_consent` ask the person, then repeat with `person_agreed=true`. Keep the answer's `restorePoint` and `written`.
3. Only if the old model had levels and `model.levels` of the new one has one entry: `model_make_lods(path="assets/models/<name>.glb")`.
4. Look from three sides: `viewport_screenshot(node="<node>", view="front", ui=false)`, `viewport_screenshot(node="<node>", view="left", ui=false)`, `viewport_screenshot(node="<node>", view="top", ui=false)`.
5. An animated model: `play(paused=true)`, `viewport_screenshot(node="<node>", frames=8, every=6, ui=false)`, `stop()`. Not while `status` says `Play`: the person is playing.
6. To go back: `scene_save()` if you changed the scene, then `project_restore(point=restorePoint, paths=written)`. Without a `restorePoint` there is no history: git or the person's copy is the way back.
