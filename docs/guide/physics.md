# Physics: bodies, colliders and a pile of objects

You will run the demo's two physics scenes, one in 2D and one in 3D, and pour objects into them with a click and with a script. Then you will read how a ball is written (a body and a collider on one node), put a **hull** collider on a model and a **mesh** collider under it in a scene of your own, see what the world did, and read how the hose of a hookah hangs from a hand as a rope. Every block below is an excerpt of a real file: the demo's content and code, the example folder `docs/guide/examples/physics/`, or the script this page owns, `docs/guide/scripts/physics.py`, which asserts what the page says.

You need the build from [Run the demo](run-the-demo.md).

## Run the two scenes

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo --physics
build/macos-debug/bin/BagiDemo --physics3d
```

The first opens a field of 2D physics: slanted planks, pegs, a turning windmill, a pendulum and a hanging chain. The second opens a 3D field: a terrain of low hills with a ramp up to a shelf at the back, four walls and a camera above. At one side a figure of jointed parts hangs by a rope from a gallows: it swings, and objects that reach it push it. In both, **a click on the field pours a portion of objects** at the point you pressed, and the button on the panel pours one at a fixed place. The objects drop one at a time, and past a limit the oldest one goes. The dropdown at the top left switches between all the scenes of the demo, these two included.

The 3D scene pours balls, crates, capsules and crystals. The demo's ball and capsule are models; their colliders are the exact sphere and capsule, and do not read the model, so the picture and the shape are two separate things that you keep equal by hand. The crystal is a model too, and its collider is made from that model. A ball of your own can be a model, or a `MeshRendererComponent` whose `shape` is `Sphere`.

**3D is drawn only by the Vulkan, the SDL GPU, the WebGPU and the WebGL renderers.** A headless app draws no 3D at all: the 3D scene still runs there, and the log says once, in an Info line, that it cannot draw in 3D. Only the physics debug draw shows there ([below](#what-a-scene-shows-on-a-screen-with-no-3d)).

## A ball is a body and a collider

A node falls and bumps when it has two components: a `RigidBodyComponent` (it moves) and a collider (its shape). This is the ball of the 2D scene:

<!-- source: tools/demo/config/nodes/DemoBall.xml -->
```xml
<component type="TransformComponent" x="0" y="0" />
<component type="RectComponent" width="24" height="24" />
<component type="SpriteRendererComponent" spriteId="DemoOrb" />
<component type="RigidBodyComponent" />
<component type="SphereColliderComponent" radius="10.125" restitution="0.3" />
```

The sprite is only the picture. The body decides how the node moves, and the collider decides what it bumps into and how it bounces: `restitution` is the bounce, from 0 (none) to 1. The 2D numbers are in scene units, with Y down, like everything else in a 2D scene.

The ball of the 3D scene is the same two components, in metres with Y up:

<!-- source: tools/demo/config/nodes/DemoBall3D.xml -->
```xml
<component type="RigidBodyComponent" />
<component type="SphereColliderComponent" radius="0.35" restitution="0.4" />
```

The other shapes are written the same way. The shapes of a 3D scene are a sphere, a box, a capsule, and the two shapes made from a model that come below:

<!-- source: tools/demo/config/nodes/DemoCrate3D.xml -->
```xml
<component type="BoxColliderComponent" restitution="0.1">
  <size x="0.7" y="0.7" z="0.7" />
</component>
```

<!-- source: tools/demo/config/nodes/DemoPill3D.xml -->
```xml
<component type="CapsuleColliderComponent" radius="0.25" height="1" axis="Y" restitution="0.2" />
```

A scene also needs a world to step the bodies: a node with a `PhysicsWorld2DComponent`, or in 3D a `PhysicsWorld3DComponent`. The same body and collider components serve both worlds; a scene that has a 2D world component is simulated in 2D only, so give a scene one kind.

## Pour with a click

The click is a few lines in the demo's own component. In 3D the pointer gives a ray from the camera through the pixel; the field cuts it with the plane of the ground and **floors the point to whole metres**:

<!-- source: tools/demo/src/Demo/Components/DemoPhysics3DFieldComponent.cpp -->
```cpp
const Ray3 ray = eye->MakeRay(ndc, output.x / output.y);
...
const Vec3 hit = ray.PointAt((_groundHeight - ray.origin.y) / ray.direction.y);
return Vec2{std::floor(hit.x), std::floor(hit.z)};
```

Whole numbers are on purpose. The same steps must give the same bits on every machine, and a start place that came out of a calculation could differ by one bit between platforms. The objects of a portion start a metre apart and over the point, so none starts inside another.

## Pour from Python

The control API presses the same button and the same field. Start the demo in 3D over the control API, press the button and step the app:

<!-- source: docs/guide/scripts/physics.py -->
```python
session.launch(exe=str(exe), extra=["--physics3d"])
...
press = session.call("ui_click", {"name": PORTION_3D})
...
session.step(FRAMES_OF_A_PORTION, FRAME_SECONDS)
objects = objects_of(session, FIELD_3D, "Demo")
```

The app runs on a manual clock, so it moves only when you call `step`. A portion of twelve takes about seventy frames to drop. Several objects have the same name, so the script asks `scene_tree` for their `id` numbers and reads each one's position by id.

A press on the field is also a call: `scene_click` presses the picture of a node as a mouse would, and the field answers with a portion.

<!-- source: docs/guide/scripts/physics.py -->
```python
taken = session.call("scene_click", {"node": FIELD_3D})
```

## See what the world did

`physics_pause` stops the physics apart from the app and answers with a report of the world; `physics_step` then steps the paused world once. The editor's Physics panel shows the same numbers.

<!-- source: docs/guide/scripts/physics.py -->
```python
report = session.call("physics_pause", {"paused": True})
print("world:", report)
assert report["built"] and report["paused"]
assert report["bodies"] == SCENE_BODIES_3D + PORTION_3D_SIZE
assert report["contacts"] > 0
```

A run of the script printed this on the writer's machine:

<!-- illustration: the answer of the control API on one run; the numbers change with the machine and the frame count -->
```text
world: {'awakeBodies': 14, 'bodies': 28, 'built': True, 'contacts': 27, 'paused': True, 'stepMs': 0.697292, 'steps': 558}
```

`bodies` is every body of the world: the sixteen the scene starts with (the terrain, four walls, the gallows and the ten parts of the figure) and the twelve poured. `awakeBodies` is how many still move: a body that lies still goes to sleep, so after a few seconds most of the pile does not count, while the swinging figure still does. `contacts` is how many pairs of solid shapes touch now (in 2D, the pairs the engine tracks, touching or only close). `steps` counts the steps the world made, and `stepMs` is the time of the last one. The script also checks that every object came to rest above the terrain and not under it.

## Make a hull and a mesh from a model

A box, a sphere and a capsule are made from a few numbers. A model is made from its points, and there are two shapes for it:

- A **hull** (`ConvexHullColliderComponent`) wraps the model in the smallest convex solid, as if it were shrink-wrapped. It is solid and cheap, and it can sit on any body, moving ones too. A crystal or a rock is a good hull. A hollow or concave model is filled in, unless it has collision parts (below): a bowl as one hull is a lump.
- A **mesh** (`MeshColliderComponent`) is the triangles of the model themselves, hollow and concave, for ground and scenery. A mesh has no mass, so it goes on a **Static or Kinematic** body only, never a moving one, and it cannot be a sensor.

A model can bring **collision parts**: nodes of the `.glb` whose name starts with `UCX_`, each the mesh of one convex piece. The hull collider then builds one hull for each part, and they collide as one collider, so a bowl stays hollow and a chair keeps the room between its legs. A part is never drawn, and the mesh collider leaves it out. You can make the parts by hand in Blender, or the model cleanup makes them for you. It needs Blender installed:

<!-- command -->
```bash
python3 tools/artgen/artgen.py clean tools/demo/assets/models/demo_crystal.glb --out $HOME/crystal-with-parts.glb
```

`--collision-parts` says how many parts it may make at most (`0` for none). A file that already has `UCX_` nodes keeps them as they are.

Both read the model **at rest**: the file's own nodes are applied, and an animation moves nothing of the shape. The scale of the nodes is baked into the shape. A mesh is **one-sided**: a triangle holds what is on the side it faces, and a body that gets behind it passes through, so the triangles of a floor must face up. A model that does not load, or has nothing to build a shape from, gives no shape and one error in the log. A mesh also reports its contacts one triangle at a time: a ball that rolls over an edge ends one touch and begins another with the same collider.

The example scene of this page has a terrain, a crystal and a ball. The models are the demo's own, so copy both next to the scene and start the demo on the folder:

<!-- command -->
```bash
mkdir -p $HOME/bagi-physics/assets/models
cp -r docs/guide/examples/physics/config $HOME/bagi-physics/
cp tools/demo/assets/models/demo_crystal.glb tools/demo/assets/models/demo_terrain.glb $HOME/bagi-physics/assets/models/
build/macos-debug/bin/BagiDemo --catalog --content-overlay=$HOME/bagi-physics
```

The crystal falls and lies on the terrain, and the ball lands on the ramp, rolls down it and **off the near edge**: the example has no wall, so the ball falls for ever. Add four boxes with a `BoxColliderComponent`, as the demo's `Walls` do, when you want it kept.

The ground is the terrain model drawn and collided as the same triangles, on one node:

<!-- source: docs/guide/examples/physics/config/SceneConfig.xml -->
```xml
<component type="TransformComponent" />
<component type="ModelRendererComponent" model="assets/models/demo_terrain.glb" />
<component type="RigidBodyComponent" bodyType="Static" />
<component type="MeshColliderComponent" />
```

The collider names no model, so it takes the one of the `ModelRendererComponent` on its own node. That is the usual way: a node that already shows a model needs two more components to become solid. This is the crystal. It showed its model before; the body and the hull are what was added:

<!-- source: docs/guide/examples/physics/config/SceneConfig.xml -->
```xml
<component type="TransformComponent" x="-2" y="3" z="2" />
<component type="ModelRendererComponent" model="assets/models/demo_crystal.glb" />
<component type="RigidBodyComponent" />
<component type="ConvexHullColliderComponent" restitution="0.2" />
```

To make a node of your own solid the same way, write those two components next to its model. A mesh needs `bodyType="Static"` on the body, as the terrain has it.

The demo's crystal, the one the field pours, is written the same way, with a scale that the hull takes from the node:

<!-- source: tools/demo/config/nodes/DemoCrystal3D.xml -->
```xml
<component type="TransformComponent" scaleX="0.8" scaleY="0.8" scaleZ="0.8" />
<component type="ModelRendererComponent" model="assets/models/demo_crystal.glb" />
<component type="RigidBodyComponent" />
<component type="ConvexHullColliderComponent" restitution="0.2" />
```

### What a spawned hull costs

The shape of a hull is built from the model's points the first time a body needs it, in the step that makes the body, on the main thread. A big model is a hitch there. The shape is then kept, one for each model and scale, and every crystal of the same model and scale uses it, so a hundred crystals poured one after another cost one build. If the last crystal leaves the scene and a new one comes later, the shape is built again; a crystal that replaces another while some are still in the scene builds nothing.

## Hang a rope

Start the demo with no flag. It opens on `DemoShowcase`: four people at a table, and a hookah between two of them. Its hose is a rope, simulated while you watch, and the two smokers pass the mouthpiece to each other.

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo
```

A `RopeComponent` is a chain of points between two **pins**. It works in 3D only, so the scene needs a `PhysicsWorld3DComponent`. This is the rope of the hose, cut after its first joints:

<!-- source: tools/demo/config/SceneConfig.xml -->
```xml
<component type="RopeComponent" radius="0.012" damping="8" stiffness="0" friction="0.2" switchSeconds="0.375">
  <start node="Hookah" clamp="true">
    <offset x="-0.0267" y="0.34" z="0.0138" />
    <rotation x="0.780612" y="-0.441564" z="-0.441564" w="0.026209" />
  </start>
  <end node="PlayerEast" joint="hand.R" clamp="true">
    <offset x="0.010266" y="0.007499" z="-0.090471" />
    <rotation x="-0.505008" y="0.037234" z="-0.063406" w="-0.859977" />
  </end>
  <joints>
    <item value="hose.00" />
    <item value="hose.01" />
...
```

- **A pin names a node** by its path from the scene root, and `offset` is a point in the space of what holds. An empty path leaves that end free.
- **`joint` holds the end by a joint of the model** on that node. Here it is a hand, so the hose goes where the animation carries the hand.
- **`clamp` holds a direction too.** The rope leaves the pin one way, turned by `rotation`, and does not swing about it like a string on a nail.
- **`joints` makes the rope visible.** They are joints of the model on the rope's own node, from the start to the end. The rope takes its segment lengths from the model at rest and moves those joints, so you see the skinned hose. Give that model `exactBounds="true"`, or it can vanish when it swings out. A rope with no `joints` has `segments` points and draws nothing by itself.

### Hand an end on

Write another pin into a hanging rope and its end goes there over `switchSeconds`, without a jump. In C++ that is `SetEnd`, or `SetPin` with a time of its own. The showcase names the moment in the clip of the player who takes the hose:

<!-- source: tools/demo/config/SceneConfig.xml -->
```xml
<component type="AnimatorComponent" clip="Share">
  <events>
    <item clip="Share" time="6.958" event="takeHose" />
  </events>
</component>
```

A small component of the demo on the hookah hears the event, finds the pin of the player whose animator sent it, and writes it:

<!-- source: tools/demo/src/Demo/Components/DemoHoseHandOverComponent.cpp -->
```cpp
for (const RopePin& hand : _hands) {
    const auto node = FindSceneNodeByPath(GetScene().GetRootNode(), hand.node, segmentBuffer);
    if (node && *node == e.node) {
        rope->SetEnd(hand);
        return;
    }
}
```

### Colliders that follow bones

A rope lies on the colliders of static and kinematic bodies. It pushes nothing, and it passes through dynamic bodies. The table and the floor of the showcase are boxes on static bodies. An arm moves, so its capsule must follow a joint. A `BoneAttachmentComponent` puts its node on the joint in every frame, and the kinematic body goes on a **child** of that node:

<!-- source: tools/demo/config/SceneConfig.xml -->
```xml
<node name="EastForearm">
  <components>
    <component type="TransformComponent" />
    <component type="BoneAttachmentComponent" node="PlayerEast" joint="forearm.R" />
  </components>
  <children>
    <node name="Capsule">
      <components>
        <component type="TransformComponent" />
        <component type="RigidBodyComponent" bodyType="Kinematic" />
        <component type="CapsuleColliderComponent" axis="Y" radius="0.03" height="0.26">
          <offset x="0" y="0.11" z="0" />
        </component>
      </components>
    </node>
  </children>
</node>
```

The child is the reason it works. A body whose own transform is written is teleported; a body whose parent moved is driven there. A rope that starts inside a collider comes out on the nearest side, which may be the wrong one, so place your pins to lay it clear. The physics debug draw shows each rope as its segments, with rings for its radius.

## What a scene shows on a screen with no 3D

A scene with a mesh or a model asks the renderer to draw 3D. On a renderer that has none (a headless app, the software renderer) the engine logs one line for the scene, "cannot draw in 3D", and draws nothing of it. In a headless app the line is Info; behind a window it is an error. The physics does not care: the bodies fall and bump, the control API reads them, and the click still picks a node.

The one thing you can still see is the physics debug draw. Switch it on with the control method `physics_debug_draw`, or with `Physics` under `Overlays` in the editor's viewport. It draws the colliders, where they touch and, once the world has stepped, the joints between bodies, as lines over the scene, seen through the scene's camera. It does so on every renderer, over the meshes where there are any.

The script of this page runs headless for that reason.

## What you did

You ran the 2D and the 3D physics scenes and poured objects into them with a click, a button and the control API; read a ball as a body and a collider, in 2D and in 3D; made a node that showed a model solid with a hull, and a terrain with a mesh; read the world's report of what it holds and what touches; and saw how a rope is pinned to a node and to a hand, handed on, and kept out of a table and an arm.

Next: [Back to the guide's index](README.md)
