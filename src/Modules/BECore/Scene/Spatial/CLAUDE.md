# 3D in a scene

These components put 3D into the same scene graph as the 2D, and `SceneSpatialSystem` (a `SceneSystem` they register with) draws them through `Renderer3D` (`.claude/rules/rendering-module.md`, "Generic GPU interface and 3D"). `IComponent::IsSpatial()` is true for them, for the pointer targets of "Pointer targets" and, in a scene with a 3D physics world, for `RigidBodyComponent`, `ColliderComponent` and `RopeComponent`.

| Component | What it takes from its node |
|-----------|------------------------------|
| `MeshRendererComponent` | A `Box`, a `RoundedBox`, a `Sphere` or a `Plane` built at `size`, centered on the origin, placed by the world matrix. The face is the +Y side of a box and has its own material when `faceMaterial` is set; a sphere fills `size` (an ellipsoid when the sides differ) and has no face; a plane lies in XZ, faces +Y and takes `material` |
| `ModelRendererComponent` | The model of a `.glb` (`model`; `Model/CLAUDE.md`) in the pose it holds ("The pose of a model"), placed by the world matrix. `exactBounds` culls its skinned meshes by the box of the pose they have, not by the box of every pose of the model (`Model/CLAUDE.md`, "Boxes for picking") |
| `TerrainComponent` | A tile of ground about the node's position; turn and scale are not read (`Terrain/CLAUDE.md`) |
| `ModelScatterComponent` | Many copies of one or several models placed in the node's space by data, not by nodes ("Scattered models") |
| `Camera3DComponent` | Stands at the node and looks along its -Z with its +Y up. The size of a scale does not matter, a negative one mirrors the axis |
| `DirectionalLightComponent` | The light travels along the node's -Z; the shadow box is centered on the node. With `shadowCascades` above 0 the shadow instead follows the camera up to `shadowDistance`, and the node's place is not read (`rendering-module.md`, "Shadow of the directional light"). The ambient light is a field of it too |
| `PointLightComponent` | A lamp at the node that shines to every side. `range` is in world units, whatever the node's scale |
| `SpotLightComponent` | As the point light, in a cone along the node's -Z; its angles are of the whole cone, in degrees |
| `ParticleEmitter3DComponent` | A particle effect born at the node, its cone along the node's +Y, drawn as billboards (`Particles/CLAUDE.md`, "The component") |
| `EnvironmentComponent` | Nothing: it is not placed. It is the sky, the light from it and the fog of the scene ("The pass") |
| `WindComponent` | Nothing: it is not placed. It is the wind of the scene ("The pass") |
| `DecalComponent` | A box of `size` under the world matrix that projects a material along its -Y onto what lies inside it ("Decals") |
| `BoneAttachmentComponent` | Draws nothing, is not spatial and writes the node's transform instead ("Following a joint") |

## The pose of a model

`ModelRendererComponent` is the skeleton of what it shows. `SetPose()` is the only way to move it. The model is loaded on the main thread at the attach and on `OnPropertyWritten()`; code that writes `model` calls `ReloadModel()`. An empty name shows nothing, and so does a file that does not load. After a reload of a changed file (`Model/CLAUDE.md`) the pose is at rest again.

## Scattered models

`ModelScatterComponent` draws copies that are not nodes: its `places`, else one candidate per `spacing` cell of `area`, thinned by the red of `densityMap` (`ScatterPlacement.h`).

- **A seed gives one field.** Each number is a function of (seed, candidate index): the same fields give the same bits on every platform, and an edit of the map moves no copy that stays.
- **Placed once** (`ScatterSets`): an instance buffer per primitive of each level of a model, in the rest pose, drawn and culled by groups (`InstanceSet`); skinned primitives are left out. Placed again when a field it is placed from changes (`OnPropertyWritten()`; code calls `Rebuild()`), the node's world matrix changes, a model reloads or the renderer goes.
- **Levels of detail** (`MSFT_lod`): every level holds all the copies, and the GPU keeps of each the level its own size on screen asks for (`InstanceSet::fade`). The sphere is that of the drawn (not skinned) parts of level 0 of the whole model, so the parts of a copy change at one distance. A quality level's `modelLodSkip` is applied to the sets at every `Fill()`: nothing is placed again, and the sphere stays that of level 0.
- **A heavy model with no levels** (`kHeavyScatterTriangles`) is a warning on `models` and one log line per model at the placing, both naming `model_make_lods` (`Model/CLAUDE.md`, "Making levels"). The warning is of loaded models: a node file that is in no scene gets none.
- **Flat picture** (`flatSize`; 0: none): below that screen size a card of two crossed planes stands for a copy, and the levels of the meshes end there instead of at the last size of the file. It is baked (`Model/CLAUDE.md`, "Flat picture") at the first placing that needs it, once per model and scene, and kept while a field draws the model; its textures go after `WaitIdle()`. A model it refuses is one warning and draws as with 0.
- `density`, `thinByQuality` (false: no `instanceDensity` of a level lowers the copies), `shadowDistance`, `drawDistance`, `flatSize` and `receiveDecals` are read at every draw (a `flatSize` that becomes 0, or stops being it, places again). A hidden one keeps its buffers.
- **In the wind** (`bend`) what bends is the height above the model's **origin**, over all its parts: a plant stays one, and is modelled with its origin at the root. `translucency` goes to its two-sided and cut-out parts.
- The copies take no point or spot light, are not picked and have no collision.

## Decals

`DecalComponent` fills a `Decal` of `Scene3D::decals` while it takes part ("The pass"); how one is drawn and what it reads of a material: `rendering-module.md`, "Decals".

- **A side of `size` at or below 0 draws nothing** (a `ReportProblems()` error); a node scale mirrors or flattens the box. A material file with a shader of its own is a warning: the decal is the lit surface.
- **Who takes them** is `receiveDecals` of the renderer, the terrain or the scatter, read at every draw. On for all but `ModelScatterComponent`, so that a mark on the ground does not paint the plants beside it.
- Decals draw nothing by themselves (a scene with only decals has no 3D pass) and are not picked.

## The animator

`AnimatorComponent` plays the clips of the `ModelRendererComponent` of its node over a `ModelAnimator` (`Model/CLAUDE.md`, "Playing"): a base clip, `layers` over it with a mask, `events`, root motion (off by default).

```xml
<component type="AnimatorComponent" clip="walk">
  <layers><item name="upper" clip="wave"><joints><item value="spine"/></joints></item></layers>
  <events><item clip="walk" time="0.25" event="step"/></events>
</component>
```

- **The fields are what plays.** `Play()`, `Stop()` and `SetLayerWeight()` write them, so a swapped model goes on with them, and a save of the scene keeps what code chose. A write by name (`OnPropertyWritten()`, `scene_set`) cross-fades over `fade`.
- The renderer and its model are looked up at each use, so their order on the node does not matter. A clip, node or layer name that is not there is one error and changes nothing.
- **Game time** (`SceneUpdateEvent`): a pause, and the editor's Edit, show the model still. It asks for frames only while something moves; a held `DecorativeLoop` does not advance.
- **Events** are `AnimationEvents::AnimationClipEvent`, sent after the pose and the node are written: a handler may call `Play()` or remove the component or the node, which ends the sending.
- **Root motion** moves the node's `TransformComponent` through its own turn and scale; without one the model walks on the spot.

## Following a joint

`BoneAttachmentComponent` moves its node onto a joint of a model, for what a hand holds and for colliders that follow bones. The joint is `joint`, a node of the model of the `ModelRendererComponent` of the node at `node` (a path from the scene root), in its pose; `offset` and `rotation` are in its space. Place and turn are written into the node's `TransformComponent`, under any parent; its scale stays. A `node` or `joint` that names nothing is one error and leaves the node where it is, and so is a `node` at or below the component's own.

- **After the animators**, by the global `SceneUpdateEvent` of the active scene (`BoneAttachmentSystem`), so nothing follows while the scenes are edited. The attachments follow in the order they were attached; one that reads a joint of a model a later one carries is a frame behind.
- **Physics reads it a frame later:** the steps of a frame run before its animators. A kinematic body goes on a **child** of the node: a body whose own transform is written is teleported and pushes nothing by its speed, one whose parent moved is driven there (`Physics/CLAUDE.md`, "A step").
- **Ropes are met in the same frame,** a pin that holds by an attached node as much as an attachment to a joint a rope drives (`Physics/Jolt/Rope/CLAUDE.md`).
- What it writes is composed with the floats of `BECore`, so it is **not bit-equal across platforms**, and neither is what a body or a rope takes from it.

## Coordinates

One `TransformComponent` places both kinds. 3D reads its world matrix: right-handed, **Y up**, in world units that no view size or fit scales; the camera decides how large they look. 2D reads the XY projection of the same numbers with **y down**, in view units. So make a node one or the other: a 3D node under a 2D parent inherits positions meant as pixels. A node without a transform stands where the nearest one above it does. On a node with a `RectComponent` the matrix is that of its box ("Transform hierarchy" in `Scene/CLAUDE.md`): the origin of the mesh is the box's top left corner.

## The pass

- `Scene::Draw()` runs the system before the 2D draws, and only when a spatial component made it: a 2D scene asks the renderer nothing.
- It covers the **whole output**, not the scene's view (the camera's aspect is the output's), over the frame's clear colour. **Every 2D layer, negative ones too, is over it.**
- Takes part: enabled, on a node that is visible and not hidden by the editor, up to the root. The first such camera and directional light in registration order (the order of the file at a load, then of adding) are used; code switches with `SetEnabled()`. No camera: no 3D pass and one warning. No directional light: the defaults of `Scene3D`.
- Every decal that takes part goes to `Scene3D::decals`, and every point and spot light to `Scene3D::localLights`, in registration order; `Renderer3D` chooses the ones the picture and each instance get (`.claude/rules/rendering-module.md`, "Local lights").
- **The environment** is the first shown `EnvironmentComponent` (registration order, as the camera and the sun): `Scene3D::environment` (the sky as light and as the background; `Renderer/Environment/CLAUDE.md`) and `Scene3D::fog`, both filled after the "nothing to draw" return (no instance, instance set or billboard), so such a scene loads nothing. `environment` and `blendEnvironment` (a second sky to mix in) name **sources** (`.hdr`, `.skybox.xml`), of which the cooked `.env` is read when one changes; the other fields, `blendWeight` too, are read at every frame. The fog fields work with an empty path, and `fogEnabled` false is a density of 0.
- **The wind** is the first shown `WindComponent`: `Scene3D::wind` from its fields and the app's total time; it stands in a pause and while the scenes are edited. It bends the instance sets that name a sway (`rendering-module.md`, "Wind"). Only while it moves one does it ask for frames, as a decorative loop, and while those are held it keeps its time (`WindClock`).
- Meshes, then models, each in registration order, drawn as `InstanceBatches` groups them. Translucent ones (a tint alpha below 255) are **not sorted by distance**.
- **Particle emitters** that take part and have a live particle each give a `BillboardGroup`, built in `Fill()` into the emitter's own memory; a scene of emitters alone draws. The component's `lit` (off by default, and not the effect's: 2D has no light) is the group's. How they are lit and sorted, also among the translucent meshes: `rendering-module.md`, "Billboards".
- **The tonemap is the camera's** (`Camera3DComponent::_tonemap` and `_exposure`, copied into `Scene3D::post`), and so are the bloom and the LDR steps, each off by default and run only with a tonemap; `None` draws straight into the output, and the 2D scene and the UI are never tonemapped (`.claude/rules/rendering-module.md`, "Post chain").
- **Depth of field** is the camera's too (the `dof*` fields to `Scene3D::post.depthOfField`; needs a tonemap). A `dofFocusNode` gives the focus distance at every fill.
- **Temporal anti-aliasing is the camera's** too (`_taa`, `_taaSharpness` to `Scene3D::post.taa`; needs a tonemap; `rendering-module.md`, "Temporal anti-aliasing"). The moment of a picture is the game frame, so a held frame is drawn the same. Another view camera, or `CutHistory()` after a teleport, is a cut; an origin shift is none. Mesh and model instances have a `motionId` from their renderer's `GetMotionOwner()`; terrain and scattered copies have none. `Draw()` asks for frames while a new moment would refine a still picture, so none in a pause.
- **Motion blur is the camera's** too (`_motionBlurStrength`, `_motionBlurMaxLength` to `Scene3D::post.motionBlur`; needs a tonemap; `rendering-module.md`, "Motion blur"). A moment's time is the game time divided by the time scale, so the streak is that of the speed seen on screen and slow motion blurs little.
- **Ambient occlusion is the camera's** too (`Camera3DComponent::_ambientOcclusion*` to `Scene3D::ambientOcclusion`), off at a strength of 0; it needs no tonemap (`rendering-module.md`, "Ambient occlusion").
- **Screen-space reflections are the camera's** too (`Camera3DComponent::_screenReflection*` to `Scene3D::screenReflections`), off at a strength of 0; they need a tonemap (`rendering-module.md`, "Screen-space reflections").
- **The quality level** lowers the filled `Scene3D` as the last step of `Fill()`, never a component (`rendering-module.md`, "Quality levels"); `renderScale`, which no component names, starts each fill at 1. Asset previews are not limited.

## Picking

`SceneSpatialSystem::PickAt()` answers what is nearest to the camera under a point of the output, a shown mesh or model renderer or a 3D shape on a node that draws nothing, from the components as they are at the call: it needs no GPU device, so it works where nothing 3D is drawn (headless, the browser). It takes the camera and the output of "The pass", the output being that of the last `Draw()`, so a scene that never drew hits nothing.

What is hit is what the picture shows:

- The oriented box of the mesh. A rounded box and a sphere are met at their round shape, not at their segments; a plane is a rectangle hit from the side that is drawn (+Y, the other one under a mirroring scale).
- A model, in the pose it holds, to the precision of a box per joint (`Model/ModelPickBounds.h`; `SpatialBoxes.h`): of the vertices each joint of a skin moves, and of each primitive a node moves as a whole. So a hit can miss the skin where it blends between two joints, or catch the air beside it, and a flat primitive is hit from both sides.
- Only a point between the near and the far plane: a box the near plane cuts is not hit where its front is cut away.
- Not a size that draws nothing, nor a matrix with no inverse (a scale of 0). Textures and tint alpha are not read.
- Of two at one depth, a mesh before a model, then the first registered; a renderer before a bare shape.

**3D shapes of a system** (`SceneSystem::FindPickShape()`: the colliders of a 3D physics world) stand for what is drawn:

- A renderer whose node has a solid shape that takes part is hit where the ray enters **the shape**, not its boxes; `SpatialHit::component` stays the renderer. A sensor, or a shape that takes no part, leaves the boxes.
- A shape on a node with no enabled mesh or model renderer is hit itself. `SpatialPickKind::Pointer` (targets, `scene_click`) takes it only where its node has its own enabled `PointerTarget3DComponent`, an authored click zone: an invisible wall covers nothing in an app. `SpatialPickKind::Editor` takes every one, and a sensor only where nothing else is hit.
## Pointer targets

`PointerTarget3DComponent` is the `PointerTargetComponent` of 3D: the same callbacks, press and hover (`Input/CLAUDE.md`, "The walk"); an app derives from it. `Clickable3DComponent` (`actionName`) emits an action on a press and takes nothing while the name is empty.

- It is asked after every 2D handler, whatever its 2D layer, since all of them are drawn over the 3D. No 2D clip or shape applies to it, and a 2D quad without a target does not stop a click.
- The target of a mesh or model is the first enabled one on its node or above, so one target serves a tile built of several meshes.
- **Every shown mesh and model covers what is behind it,** with a target or without: a target holds a point only where the nearest one is its own.
- One pick per event: `FindTargetAt()` keeps its answer under `UIInput::GetDispatchSerial()` for the other targets of the dispatch, and drops it when a mesh or model renderer, a camera or a target joins or leaves. What a callback only moves, or does to a shape, is seen from the next event.

## Materials

`material` and `faceMaterial` are a tint over a texture, named as a sprite renderer names one: a `spriteId` of the `TextureLibrary` (its source rect is what the part shows, so the sprites of an atlas stay one draw) or else a `texturePath`. A tint is read at every draw.

A `materialPath` draws with a material file (`Renderer/Material/CLAUDE.md`), so one file serves many differently tinted objects:

- **A part of a `MeshRendererComponent`:** its tint multiplies the material's, and its sprite or texture, when set, replaces `baseColor`. A face with a material of its own takes nothing from the body's.
- **`ModelRendererComponent`:** every primitive is drawn with it. Tint, alpha cutoff, sides and factors are the material's and not the model's; a primitive keeps its own base colour and maps where the material names none (`OverrideMaterials()`). A material's `baseColor` that is a sprite part drops the model's maps: one `uvRect` serves all.
- A file that does not load leaves what was there.

Textures and material files are loaded at the attach and on `OnPropertyWritten()`; code that writes one calls `ReloadTextures()`, on a model renderer `ReloadModel()`.

## What it holds on the renderer

- Meshes are shared by `SpatialMeshKey`: equal shapes are one instanced draw per part and texture. The key is compared with the fields at every draw (the generic inspector writes past any setter), so changing `size`, `radius` or `segments` builds a mesh: animate the node's scale instead.
- Models: one `ModelRenderData` per `ModelResource` and scene, so the nodes of one file upload it once and are one instanced draw per primitive, in as many poses; scattered copies share it. It is made by the first draw that shows the model, which also decodes its images (a large one is a hitch there), unless `PrepareModel()` made it ahead. A refusal is kept and reported once.
- A hidden renderer keeps its mesh or model; one that no component has a use for and nobody prepares goes after `WaitIdle()`. Everything goes the same way for another renderer, with the scene and on a reset of the whole device.
- A renderer without 3D (the SDL renderers) or a failing `Render()` is one `LOG_ERROR` per renderer and reason, and the 2D draws go on; the missing device behind a headless window is Info. A log line is not seen by who drives the app (`log_since` holds no Info), so `MakeUndrawn3DNote()` says it in the answers of `play` and of the two pictures.
