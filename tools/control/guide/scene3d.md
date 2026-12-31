# 3D in a scene

3D components go on nodes of the same scene as the 2D ones, each node with a `TransformComponent` (`scene_add_node` makes an empty node). `describe_type(name)` gives the fields.

## 3D axes, units and the camera
<!-- keywords: 3d, camera, axes, coordinates, rotation, pivot, perspective -->

- Right-handed, **Y up**, in world units, not pixels. 2D reads the same transform with y down, so make a node one or the other: no 3D node under a 2D parent, no `RectComponent` on it. 2D and UI are drawn over all the 3D.
- A headless run draws no 3D: `status` says `draws3D: false` and the pictures come with a `note`. Check values and `scene_click` then, not the picture.
- Without a shown `Camera3DComponent` nothing 3D is drawn. It looks along its node's -Z with +Y up, so an unturned camera at `z` 10 sees the origin. `fovYDegrees` is the vertical angle.
- `scene_set` and `scene_put` take `rotation` in degrees: "x,y,z", the inspector's angles (positive x tips the view up, positive y turns it left, z rolls), or a number about Z. A camera looking 30 degrees down at the origin: `y` 5, `z` 8.66, `rotation` "-30,0,0". `scene_get` shows the quaternion.
- To turn about a point, make an empty node there (the pivot), put the camera below it and turn the pivot.

## 3D light and shadow
<!-- keywords: light, shadow, sun, lamp, point light, spot light, ambient -->

- `DirectionalLightComponent` is the sun: its light travels along its node's -Z, so turn the node down (`rotation` "-50,0,0"). `color`, `intensity`; `ambientColor` and `ambientIntensity` light the sides it does not reach.
- Shadows are off until `castShadow` is true. They cover `shadowRadius` world units around the sun's node, so put that node in the middle of what you show.
- `PointLightComponent` shines all round from its node: `color`, `intensity`, `range` (world units). `SpotLightComponent` is a cone along the node's -Z (`innerAngle`, `outerAngle` in degrees).

## 3D shapes, colour and highlight
<!-- keywords: primitive, ball, sphere, box, floor, highlight, tint, mesh -->

- `MeshRendererComponent`: `shape` is `Box`, `RoundedBox`, `Sphere` or `Plane`; `size.x`, `size.y`, `size.z` in world units, centred on the node. A plane lies flat (x by z), facing up: the floor.
- A ball of diameter 1 is a `Sphere` with `size` 1, 1, 1 (unequal sides make an ellipsoid); `segments` says how smooth it is, `radius` is not read.
- Colour: `material.tint` (`scene_set` takes "255,80,80,255"), which multiplies a texture named beside it. `faceMaterial` is the top side of a box.
- To highlight, change the tint, or put a `PointLightComponent` on a child node close to the thing and raise its `intensity` from 0.
- To animate a size, change the node's scale: a changed `size` builds a new mesh.
- A `.glb` model is a `ModelRendererComponent` (`model`).

## Many copies: grass, rocks, trees
<!-- keywords: scatter, grass, vegetation, density map, wind, leaves, lod, draw distance -->

- One `ModelScatterComponent` places many copies of `.glb` models with no node each: `models` (each a `model` and a `weight`), then `places` written by hand, or else `area` (x by z around the node, `area.y` is z), `spacing`, `seed` and, if wanted, `densityMap` (a PNG: white grows, black stays bare). `minScale`, `maxScale` and `maxTurn` vary them.
- Fill a list with `scene_list_insert` (`path` `models` or `places`), then `scene_set` on `models[0].model`; or write the component whole with `scene_put`.
- `density` (0 to 1) thins the copies while the app runs, `shadowDistance` limits their shadows. The copies take no click and no collision.
- Wind: a node with `WindComponent` (`strength`, `yawDegrees`) is the scene's wind, and `bend` (0 to 1) of a field says how far the top of a copy leans, as a share of its height above the model's **origin**: a plant has its origin at the root. Only copies bend; rocks stay a field of their own with `bend` 0.
- Leaves: cards of glTF alpha mode `MASK`, double-sided; `translucency` (0 to 1) of the field lets the sun through them.
- Far copies: the model's `MSFT_lod` levels (made as "Levels of detail for a heavy model" says) are chosen per copy by its size on screen; below `flatSize` (the share of the picture's height a copy covers, 0: never) a copy is a flat picture of the model on two crossed planes, made by the engine; `drawDistance` (metres, 0: no limit) fades them out. Both are written at any time with `scene_set`. A `ModelRendererComponent` fades between its levels but has neither.

## Levels of detail for a heavy model
<!-- keywords: levels of detail, lod, heavy model, slow frame, forest, trees, flatSize, model_make_lods -->

Before a model of thousands of triangles is placed many times, give it levels, then set `flatSize`:

1. `model_check` of the `.glb`: one entry in `levels` means it has none.
2. `model_make_lods` of it writes them into the app's own file. A refusal says why; one that names `replace` is about levels the file came with, and `replace` true takes them out first.
3. `model_check` again: the `triangles` and `screenSize` of each level.
4. `scene_set` the `flatSize` of the `ModelScatterComponent`.

`screenSize` and `flatSize` are the same measure, the share of the picture's height. In a field the size of the whole model picks a copy's level, and a level that lies wholly below `flatSize` is never drawn: with the default `screenSizes` keep `flatSize` under 0.125, or the coarsest level is lost. A node with its own `ModelRendererComponent` measures each mesh node of the model by itself, and has no `flatSize`.

## Terrain
<!-- keywords: terrain, ground, height map, hills, landscape, road, land -->

- `TerrainComponent` is a tile of ground centred on its node: `size` (metres, x by z), `heightMap` (a `.r16` file: raw little-endian 16-bit, square, 2^m + 1 samples a side, first row the -Z edge) and `minHeight` / `maxHeight` for its 0 and 65535. Only the node's position places it: turn and scale are not read.
- Larger land is several nodes side by side, whose border samples agree.
- `material.materialPath` names a `.material.xml` of the shader `Terrain` (doc_open `create="material"`, `of="Terrain"`): `weightMap` (red, green, blue: layers 1 to 3 over the tile) and `layer0` to `layer3` (tiled, with `wrapU` and `wrapV` `Repeat`).
- A ground whose pictures visibly repeat: `parameters.detile` is for each layer the side in metres of a cell that hides the repeat (0: off; one to two repeats of that layer is a good start, one repeat being the tile's size / `repeats`), `parameters.variation` (0 to 1) makes the ground lighter and darker over tens of metres. Write all four of `x y z w` in each (an unwritten `w` is 1), and keep `repeats` whole where tiles meet.
- Roads: `strips` cuts and fills a bed along `points` (node space, y the height of the road), `width`, `depth` below the line, `shoulder`. Lay the road's own mesh along the same points.
- Heights: a script calls `GetHeightAt(x, z)` of the component with world numbers, nil off the tile. To make things rest on it: `TerrainColliderComponent` and a `Static` `RigidBodyComponent` on the node, in a scene with `PhysicsWorld3DComponent`.

## Decals: marks on floors and walls
<!-- keywords: decal, mark, sticker, stain, crack, road marking, project, bullet hole -->

- A `DecalComponent` is a box about its node that lays `material` onto the meshes, models and terrain inside it, lit like them. `size` (x by z is the picture, y the depth) 1, 0.5, 1 by default; it projects along the node's **-Y**, so an unturned node marks a floor. For a wall turn it so that +Y points out of the wall (`rotation` "90,0,0" for a wall that faces +Z).
- Put the node on the surface: the box reaches half of `size.y` each way. `material.spriteId` or `material.texturePath` with alpha is enough; `material.materialPath` adds a normal map, roughness and the blend (`Multiply` darkens without new light: dirt, cracks).
- `order`: a higher one lies on top. `angleFadeStart` / `angleFadeEnd` (degrees) keep it off the sides of what it hits. `drawDistance` (metres, 0: no limit) and `fadeRange` hide it far away.
- `receiveDecals` false on a renderer keeps decals off it (a character, water); the copies of a `ModelScatterComponent` start with false. See-through surfaces and billboards take none.

## Reflections: wet roads and polished floors
<!-- keywords: reflection, mirror, wet, puddle, polished, screen space, roughness, ssr -->

- On the `Camera3DComponent`: `screenReflectionStrength` 1 turns them on (0 is off), and they need a `tonemap` other than `None`.
- What reflects: opaque meshes and models with the engine's surface material whose roughness is below `screenReflectionMaxRoughness` (0.4). A material file sets `roughnessFactor` (1 by default) or a metallic-roughness map; terrain, skinned models and materials with a shader of their own do not reflect.
- What is reflected is only what the camera sees, the nearest thing at each pixel; elsewhere the surface keeps the sky of the `EnvironmentComponent` (or the ambient colour).
- `screenReflectionMaxDistance` (world units) is the longest ray, `screenReflectionThickness` how thick things are taken to be. The quality levels `low` and `medium` turn the reflections off.

## Clicks on a 3D node
<!-- keywords: click 3d, Clickable3DComponent, press, pick, collider, hit -->

- `Clickable3DComponent` with an `actionName` sends that action (`ActionEvent`) when a mesh or model of its node, or below it, is pressed. An empty name takes nothing.
- Every shown mesh covers what is behind it, with or without a click component; UI and 2D click targets come first.
- A mesh is hit at its shape: a `RoundedBox` misses where its rounding took the corner off. A model is hit at **boxes** (one per joint), so it takes clicks in the air beside it. For an exact shape give its node a solid collider of a static body: `PhysicsWorld3DComponent` on one node of the scene; on the model's node `RigidBodyComponent` (`bodyType` `Static`) and, for a ball, `SphereColliderComponent`. A collider with no body does nothing.

## Solid 3D models
<!-- keywords: collision, collider, hull, mesh collider, UCX, physics, rigid body, concave -->

- One node of the scene has `PhysicsWorld3DComponent`. On the model's node, `RigidBodyComponent` and `ConvexHullColliderComponent`: the collider takes the model of the node's renderer.
- A model with collision parts (nodes named `UCX_*` in the `.glb`, which the art pipeline's cleanup makes) collides as one hull per part, with no field to set. Without them it is one hull, so a hollow is filled in. Parts are never drawn.
- Ground and scenery that never move may use `MeshColliderComponent` instead (`bodyType` `Static`): the drawn triangles, parts left out.

## A character that walks in 3D
<!-- keywords: character controller, third person, walk, jump, hero, CharacterControllerComponent -->

- `CharacterControllerComponent` makes its node a character: it stops at what is solid and pushes dynamic bodies. It needs `PhysicsWorld3DComponent` in the scene, a collider on its node (a `CapsuleColliderComponent`) and no `RigidBodyComponent`; the node is the middle of the capsule.
- `moveVelocity` walks it, in scene units a second (y not used). `maxSlope` (degrees) and `stepHeight` (scene units) say what it climbs; `gravityScale`, `mass` (kg) and `maxPushForce` (N) how it falls, weighs and pushes.
- Walking by the keys, jumping and a camera that stops at walls take scripts: where there are script tools, the topic `scripts` has them (recipes "Third-person hero").

## Dusk: the time of day on one clip
<!-- keywords: dusk, day night, time of day, sunset, sky blend, blendWeight, blendEnvironment -->

`blendEnvironment` of `EnvironmentComponent` names a second sky, `blendWeight` (0 to 1) is its share. A sky is a `.hdr` with its cooked `.env` in the project, both of one size; this editor makes no `.env`, and without skies the rest still changes.

1. scene_add_node(name="Day")
2. scene_put(node="Day", snapshot=...), beside a camera and a floor:

```json
{"children": [
 {"name": "Sun", "components": [{"type": "TransformComponent"}, {"type": "DirectionalLightComponent"}]},
 {"name": "Environment", "components": [{"type": "EnvironmentComponent", "fogEnabled": true}]}]}
```

3. A second scene_put(node="Day", snapshot=...) adds the player, after the nodes its tracks name:

```json
{"components": [{"type": "AnimationPlayerComponent", "clip": {"loop": true, "yoyo": true, "tracks": [
 {"path": "child/Environment/component/EnvironmentComponent/blendWeight", "kind": "Float",
  "keys": [{"time": 0, "value": 0}, {"time": 8, "value": 1}]},
 {"path": "child/Sun/component/TransformComponent/rotation", "kind": "Rotation",
  "keys": [{"time": 0, "value": -60}, {"time": 8, "value": -8, "valueY": -80}]},
 {"path": "child/Sun/component/DirectionalLightComponent/color", "kind": "Color",
  "keys": [{"time": 0, "color": {"r": 255, "g": 244, "b": 230, "a": 255}},
   {"time": 8, "color": {"r": 255, "g": 135, "b": 60, "a": 255}}]}]}}]}
```

4. With the files: scene_set `environment` and `blendEnvironment` on `Day/Environment`.

The fog, the sun's `intensity` and the camera's `exposure` are tracks too. A script sets the time: `self:component("AnimationPlayerComponent"):Seek(seconds)`.

## Turn a 3D camera from a script
<!-- keywords: turn camera, orbit, rotate, script, luau, quaternion -->

Attach this to the pivot node (the camera is below it). `bagi.turn` makes the `rotation`; `vector.create(x, y, z)` written to it takes the three angles:

```lua
local Orbit = { speed = 30, angle = 0 }   -- degrees a second, about Y

function Orbit:start()
    self.place = self:component("TransformComponent")
end

function Orbit:update(dt)
    self.angle += self.speed * dt
    self.place.rotation = bagi.turn.about(vector.create(0, 1, 0), self.angle)
end

return Orbit
```

A positive angle moves the camera so that its view turns to the left.
