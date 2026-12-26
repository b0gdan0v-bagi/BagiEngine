## Ground from nothing: height map and weight map
<!-- keywords: make terrain, terrain from nothing, height map, weight map, hills, landscape, paint ground -->

No file of the person's is needed. Pick the tile once (here 64 x 64 m, heights 0 to 20): every call and the component take these numbers.

1. `asset_make(kind="heightmap", name="<name>", size=129)`: `assets/terrain/<name>.r16`, flat at the lowest height.
2. `terrain_edit(path="assets/terrain/<name>.r16", tile_size={"x": 64, "y": 64}, min_height=0, max_height=20, ops=[{"op": "level", "height": 3}, {"op": "noise", "amplitude": 1.5, "wavelength": 20}, {"op": "hill", "x": 14, "z": -10, "radius": 12, "height": 7}, {"op": "flat", "x": 0, "z": 0, "radius": 6, "height": 3}])`. Level first: what goes below `min_height` is cut off.
3. A picture per ground, as grass, rock, sand and road: `asset_import` of the person's, else a plain colour: `asset_make(kind="square", name="grass", color="#4a7a3a")`.
4. `terrain_paint(path="assets/terrain/<name>_weights.png", height_map="assets/terrain/<name>.r16", tile_size={"x": 64, "y": 64}, min_height=0, max_height=20, rules=[{"layer": 1, "where": "slope", "from": 20, "to": 35}, {"layer": 2, "where": "height", "from": 6, "to": 9}, {"layer": 3, "where": "road", "points": [{"x": -32, "z": 0}, {"x": 32, "z": 0}], "width": 4}])`: layer 0 is everywhere else.

Change the shape with `terrain_edit` again (`undo=true` takes one back), then paint again with `replace=true`. Next: its material and node.

## Ground from nothing: material, node, walker
<!-- keywords: terrain material, walk on terrain, terrain collider, character on terrain, ground node -->

After the height map and weight map:

1. `doc_open(path="assets/terrain/<name>.material.xml", create="material", of="Terrain")`; its `id` is the `document` below.
2. `doc_put(document=..., path="textures.weightMap", value={"texturePath": "assets/terrain/<name>_weights.png"})`, then `textures.layer0` to `textures.layer3` with `{"texturePath": ..., "wrapU": "Repeat", "wrapV": "Repeat"}`, and `doc_save(document=...)`.
3. One node of the scene has `PhysicsWorld3DComponent` (`scene_find(component="PhysicsWorld3DComponent")`, else add it).
4. `scene_add_node(name="Ground", components=[{"type": "TransformComponent"}, {"type": "TerrainComponent", "heightMap": "assets/terrain/<name>.r16", "size": {"x": 64, "y": 64}, "minHeight": 0, "maxHeight": 20, "material": {"materialPath": "assets/terrain/<name>.material.xml"}}, {"type": "RigidBodyComponent", "bodyType": "Static"}, {"type": "TerrainColliderComponent"}])`
5. Who walks, started above the ground: `scene_add_node(name="Hero", components=[{"type": "TransformComponent", "y": 8}, {"type": "CharacterControllerComponent"}, {"type": "CapsuleColliderComponent", "radius": 0.3, "height": 1.8}])`. A camera and a light are needed to see it (the first recipe of this topic).

`scene_save` keeps the scene. A script places things on the ground with `GetHeightAt(x, z)` of the `TerrainComponent`. `play`, then `viewport_screenshot` or `screenshot` to look.
