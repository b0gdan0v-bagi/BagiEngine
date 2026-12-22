# 3D in a scene

These components put 3D into the same scene graph as the 2D, and `SceneSpatialSystem` (a `SceneSystem` they register with) draws them through `Renderer3D` (`.claude/rules/rendering-module.md`, "Generic GPU interface and 3D"). `IComponent::IsSpatial()` is true for them, and for the pointer targets of "Pointer targets".

| Component | What it takes from its node |
|-----------|------------------------------|
| `MeshRendererComponent` | A `Box`, a `RoundedBox` or a `Plane` built at `size`, centered on the origin, placed by the world matrix. The face is the +Y side of a box and has its own material when `faceMaterial` is set; a plane lies in XZ, faces +Y and takes `material` |
| `ModelRendererComponent` | The model of a `.glb` (`model`; `Model/CLAUDE.md`) in the pose it holds ("The pose of a model"), placed by the world matrix. `exactBounds` culls its skinned meshes by the box of the pose they have, not by the box of every pose of the model (`Model/CLAUDE.md`, "Boxes for picking") |
| `Camera3DComponent` | Stands at the node and looks along its -Z with its +Y up. The size of a scale does not matter, a negative one mirrors the axis |
| `DirectionalLightComponent` | The light travels along the node's -Z; the shadow box is centered on the node. With `shadowCascades` above 0 the shadow instead follows the camera up to `shadowDistance`, and the node's place is not read (`rendering-module.md`, "Shadow of the directional light"). The ambient light is a field of it too |
| `PointLightComponent` | A lamp at the node that shines to every side. `range` is in world units, whatever the node's scale |
| `SpotLightComponent` | As the point light, in a cone along the node's -Z; its angles are of the whole cone, in degrees |
| `ParticleEmitter3DComponent` | A particle effect born at the node, its cone along the node's +Y, drawn as billboards (`Particles/CLAUDE.md`, "The component") |
| `EnvironmentComponent` | Nothing: it is not placed. It is the sky, the light from it and the fog of the scene ("The pass") |
| `BoneAttachmentComponent` | Draws nothing, is not spatial and writes the node's transform instead ("Following a joint") |

## The pose of a model

`ModelRendererComponent` is the skeleton of what it shows: it holds a `ModelPose` of its model and what the pose gives, the matrix of every node and the palette of every skin, at rest after a load. `SetPose()` is the only way to move it. The model is loaded on the main thread at the attach and on `OnPropertyWritten()`; code that writes `model` calls `ReloadModel()`. An empty name shows nothing, and so does a file that does not load. After a reload of a changed file (`Model/CLAUDE.md`) the pose is at rest again.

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
- Every point and spot light that takes part goes to `Scene3D::localLights`, in registration order; `Renderer3D` chooses the ones the picture and each instance get (`.claude/rules/rendering-module.md`, "Local lights"). `FindLights()`, which previews take, is the sun and the ambient alone.
- **The environment** is the first shown `EnvironmentComponent` (registration order, as the camera and the sun): `Scene3D::environment` (the sky as light and as the background; `Renderer/Environment/CLAUDE.md`) and `Scene3D::fog`, both filled after the "nothing to draw" return (no instance and no billboard), so such a scene loads nothing. Its `environment` field is the virtual path of the **source** (`.hdr` or `.skybox.xml`): `LoadEnvironmentTexture()` reads the `.env` that `BagiTextureCook` made beside it (the source is never read), and the intensity, the yaw in degrees, `showSky` and `skyIntensity` are the component's, read at every frame, so an edit needs no reload. The fog fields work with an empty path (fog and no image), and `fogEnabled` false is a density of 0. A missing or refused `.env` is one error that names the cook and the scene draws with the flat ambient of the sun (the fog still applies), and is not tried again until the path changes. As the colour table, the loaded texture is the system's: loaded once per path, again after a device reset, never on a renderer with no GPU device; the old one is let go after `WaitIdle()` when the path changes, not while no component is shown.
- Meshes, then models, each in registration order, drawn as `InstanceBatches` groups them. Translucent ones (a tint alpha below 255) are **not sorted by distance**.
- **Particle emitters** that take part and have a live particle each give a `BillboardGroup`, built in `Fill()` into the emitter's own memory; a scene of emitters alone draws. The component's `lit` (off by default, and not the effect's: 2D has no light) is the group's: the particles then take the sun, the sky or ambient and the local lights filled here, and the fog covers them either way. The groups span that memory: they are good until the next update, and go with a removed emitter. How they are sorted, also among the translucent meshes: `rendering-module.md`, "Billboards".
- A model with levels of detail draws the one its size seen from the camera asks for, or nothing, in the shadow map too (`Model/CLAUDE.md`, "On the GPU"); picking goes by level 0 whatever is drawn.
- What a box puts outside the view or the light's box is not drawn there (`Renderer3D`; `SetCullingEnabled()`).
- **The tonemap is the camera's** (`Camera3DComponent::_tonemap` and `_exposure`, copied into `Scene3D::post`): `None` (the default, also for a file that lacks the fields) draws the pass straight into the output; `Aces` and `Agx` draw it into a float target and then tonemap it over the whole output (`.claude/rules/rendering-module.md`, "Colour formats" and "Post chain"). The 2D scene and the UI come after the tonemap in their own pass, so they are never tonemapped, and what the output held before the 3D pass is replaced by the tonemapped picture. A device without the float format, or an exposure not above 0, takes the straight path with one warning. The bloom is the camera's too (`_bloomStrength`, 0 is off, `_bloomThreshold`, `_bloomKnee`, `_bloomLevels`): a halo of what is brighter than the threshold, added into the float target before the curve, so it runs only with a tonemap and the float format; with `None` or without the format it is ignored, and a bloom the chain cannot make is one warning and the tonemap alone. A value out of range is clamped by the chain, not refused at load. The LDR steps are the camera's too (`_vignetteStrength` and `_vignetteRadius`, `_lutTexture` and `_lutStrength`, `_fxaa`), each off by default and free when off; they run after the curve, on the 8-bit picture, in the order grade (the table and the vignette in one pass) then FXAA, and only with a tonemap and the float format, as the bloom does. `_lutTexture` is the virtual path of a PNG or JPEG strip: N slices of N x N colours side by side, N x N wide and N high (N from 2 to 64; slice = blue, column = red, row from the top = green). The camera holds only the path: `SceneSpatialSystem` loads the strip as a data texture (`LoadLutTexture`, so the lookup is exact for a table linear in the display values), once per path and again after a device reset (never on a renderer with no GPU device, which draws nothing in 3D and reports that once), and puts it into `Scene3D::post.ldr.grade.lut`; a path it cannot load or a picture that is no strip is one error and no grading, while the other steps run.
- **What the steps cost:** a step that is off costs nothing (no target, no pass), and with `None` the straight path is as before. A step that is on adds full-screen passes: at 1920 x 1080 on an M4 Pro the GPU time of the whole chain with all five steps is about half a millisecond on Vulkan (tonemap 0.04 ms, with the bloom 0.29, with FXAA 0.17, with the table 0.10, with the vignette 0.08, the table and the vignette together 0.12), several times the GPU time of a light scene's own frame (0.17 ms at 200 cubes), so a camera takes only the steps the picture needs. The figures and the machine are in `.claude/rules/rendering-module.md`, "What the steps cost"; measure another GPU or output size with `python3 tools/perf/stress_post.py --exe <BagiStress>` (`BagiStress --stress-post=tonemap,bloom,...|all`, `tools/stress/src/Stress/CLAUDE.md`).

## Picking

`SceneSpatialSystem::PickAt()` answers what is nearest to the camera under a point of the output, a shown mesh or model renderer or a 3D shape on a node that draws nothing, from the components as they are at the call: it needs no GPU device, so it works where nothing 3D is drawn (headless, the browser). It takes the camera and the output of "The pass", the output being that of the last `Draw()`, so a scene that never drew hits nothing.

What is hit is what the picture shows, to the precision of a box:

- The oriented box of the mesh. A rounded box is its whole box (the corners the rounding takes off are hit); a plane is a rectangle hit from the side that is drawn (+Y, the other one under a mirroring scale).
- A model, in the pose it holds, to the precision of a box per joint (`Model/ModelPickBounds.h`; `SpatialBoxes.h`): of the vertices each joint of a skin moves, and of each primitive a node moves as a whole. So a hit can miss the skin where it blends between two joints, or catch the air beside it, and a flat primitive is hit from both sides.
- Only a point between the near and the far plane: a box the near plane cuts is not hit where its front is cut away.
- Not a size that draws nothing, nor a matrix with no inverse (a scale of 0). Textures and tint alpha are not read.
- Of two at one depth, a mesh before a model, then the first registered; a renderer before a bare shape.

**3D shapes of a system** (`SceneSystem::FindPickShape()`: the colliders of a 3D physics world) stand for what is drawn:

- A renderer whose node has a solid shape that takes part is hit where the ray enters **the shape**, not its boxes; `SpatialHit::component` stays the renderer. A sensor, or a shape that takes no part, leaves the boxes.
- A shape on a node with no enabled mesh or model renderer is hit itself. `SpatialPickKind::Pointer` (targets, `scene_click`) takes it only where its node has its own enabled `PointerTarget3DComponent`, an authored click zone: an invisible wall covers nothing in an app. `SpatialPickKind::Editor` takes every one, and a sensor only where nothing else is hit.
- `ScenePick::PickAt()` (the editor viewport's click and rubber-band start, `scene_pick`) asks the Editor kind where no 2D candidate is.

## Pointer targets

`PointerTarget3DComponent` is the `PointerTargetComponent` of 3D: the same callbacks, press and hover (`Input/CLAUDE.md`, "The walk"); an app derives from it. `Clickable3DComponent` (`actionName`) emits an action on a press and takes nothing while the name is empty.

- It is asked after every 2D handler, whatever its 2D layer, since all of them are drawn over the 3D. No 2D clip or shape applies to it, and a 2D quad without a target does not stop a click.
- The target of a mesh or model is the first enabled one on its node or above, so one target serves a tile built of several meshes.
- **Every shown mesh and model covers what is behind it,** with a target or without: a target holds a point only where the nearest one is its own.
- One pick per event: `FindTargetAt()` keeps its answer under `UIInput::GetDispatchSerial()` for the other targets of the dispatch, and drops it when a mesh or model renderer, a camera or a target joins or leaves. What a callback only moves, or does to a shape, is seen from the next event.
- A script clicks a node by name with `scene_click` (`SceneClickControl.h`; `.claude/rules/control-scene-api.md`).

## Materials

`material` and `faceMaterial` are a tint over a texture, named as a sprite renderer names one: a `spriteId` of the `TextureLibrary` (its source rect is what the part shows, so the sprites of an atlas stay one draw) or else a `texturePath`. A tint is read at every draw.

A `materialPath` draws with a material file (`Renderer/Material/CLAUDE.md`), so one file serves many differently tinted objects:

- **A part of a `MeshRendererComponent`:** its tint multiplies the material's, and its sprite or texture, when set, replaces `baseColor`. A face with a material of its own takes nothing from the body's.
- **`ModelRendererComponent`:** every primitive is drawn with it. Tint, alpha cutoff, sides and factors are the material's and not the model's; a primitive keeps its own base colour and maps where the material names none (`OverrideMaterials()`). A material's `baseColor` that is a sprite part drops the model's maps: one `uvRect` serves all.
- A file that does not load leaves what was there.

Textures and material files are loaded at the attach and on `OnPropertyWritten()`; code that writes one calls `ReloadTextures()`, on a model renderer `ReloadModel()`.

`content_validate` reports a size that draws nothing (`ReportProblems()`) and, as for every `drawer(sprite)` field, an unknown sprite. An `EnvironmentComponent` whose `.env` is missing or is not a file of the cook is an `Error` on `environment` that names the cook (the check looks the file up in the checked content's file system, `ComponentProblems::GetFiles()`; a `.env` older than its source is not seen: the cook reports it), and so is an intensity, sky intensity or fog density that is negative or not a number.

## Moving a node

An app tweens a 3D node through its `TransformComponent` on `CoreManager::GetTweens()` (game time): `Start<Vec3>` with `SetPosition` / `SetScale`, `Start<Quat>` with `SetRotation`. The setter holds the component by `IntrusivePtr` (`Animation/CLAUDE.md`).

## What it holds on the renderer

- Meshes are shared by `SpatialMeshKey`: equal shapes are one instanced draw per part and texture. The key is compared with the fields at every draw (the generic inspector writes past any setter), so changing `size` or `radius` builds a mesh: animate the node's scale instead.
- Models: one `ModelRenderData` per `ModelResource` and scene, so the nodes of one file upload it once and are one instanced draw per primitive, in as many poses. It is made by the first draw that shows the model, which also decodes its images: a large one is a hitch there. A refusal is kept and reported once.
- A hidden renderer keeps its mesh or model; one no component has a use for goes after `WaitIdle()`. Everything goes the same way for another renderer, with the scene, on `ApplicationCleanUpEvent` and on a `RenderEvents::DeviceResetEvent` of the whole device; the next draw makes it again.
- A renderer without 3D (the SDL renderers, as in headless runs) or a failing `Render()` is one `LOG_ERROR` per renderer and reason; the 2D draws go on. A log line is not seen by who drives the app, so `MakeUndrawn3DNote()` says it in the answers of `play` and of the two pictures.
- A steady `Fill()` allocates nothing.
