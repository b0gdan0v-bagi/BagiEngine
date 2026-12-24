# Plants in the wind

You will build a small field of plants that sway in the wind and let the sunlight through their leaves, see what in a model and in a scene makes them do it, set what the far plants look like, and learn how to make such a plant of your own.

You need the build from [Run the demo](run-the-demo.md), and a GPU window: 3D is drawn only by the Vulkan, the SDL GPU, the WebGPU and the WebGL renderers.

## Build the field

<!-- command -->
```bash
cmake --build --preset macos-debug --target BagiDemo
python3 docs/guide/scripts/vegetation.py
```

The script copies `docs/guide/examples/vegetation/` into a new temporary folder and writes a small plant model there. It then starts the demo without a window, adds the wind, sets the numbers this page is about, and saves. It ends with the folder it made and the command that opens it:

<!-- illustration: what the script printed on the writer's machine; the folder and the path differ on your computer -->
```
The field is in /var/folders/.../bagi-vegetation-dyc29w5w; to see it sway, open it and press Play:
  ".../build/macos-debug/bin/BagiDemo" --catalog --editor --content-overlay=/var/folders/.../bagi-vegetation-dyc29w5w
```

Run that command and press **Play**. The plants lean downwind and swing, each in its own time, and their shadows move with them. The two stones stand still.

## What bends

The copies of a `ModelScatterComponent` bend. A model or a mesh that sits on a node of its own does not, so for one plant that sways, give the component a list of one place in `places`.

Height decides what bends. A point moves the more the higher it is above the **origin of the model**: the foot stays and the top leans most. So make a plant with its origin at the root, on the ground. There is no vertex colour to paint. A plant with its origin in its middle would hold its lower half still and swing only the upper one.

In Blender the origin of the exported file is the origin of the world, so put the foot of the plant at (0, 0, 0), growing up along +Z. The origin point of the object does not matter.

All the meshes of one file bend as one plant, so a trunk and its crown stay together.

## Make the leaves

A leaf is a flat card with a picture of leaves on it, and the alpha of the picture is their outline. Two settings of its material make it a leaf:

- **Alpha mode Mask.** Pixels below the cutoff are not drawn, in the picture and in the shadow, so the shadow has the outline of the leaf.
- **Double-sided.** The card is seen from both sides, each lit from its own.

In Blender, put a Math node set to **Round** between the Alpha output of the picture and the Alpha input of the Principled BSDF: the export then says Mask. An Alpha wired straight in exports as Blend: the card is then drawn see-through, and its shadow is a solid rectangle. Switch **Backface Culling** off in the material: the export then says double-sided. Export as glTF Binary (`.glb`) and put the file into the `models` folder under the assets of your content.

The script writes its plant in code, so the repository holds no binary file for it: a thin stalk from the ground up, and two crossed cards of leaves. These are its two materials:

<!-- source: docs/guide/scripts/vegetation.py -->
```python
"materials": [
    {"name": "Stalk", "pbrMetallicRoughness": {**rough, "baseColorFactor": [0.12, 0.2, 0.05, 1.0]}},
    {"name": "Leaves", "alphaMode": "MASK", "doubleSided": True, "pbrMetallicRoughness": {**rough, "baseColorTexture": {"index": 0}}},
],
```

## The field

The plants are one node of the scene:

<!-- source: docs/guide/examples/vegetation/config/SceneConfig.xml -->
```xml
<node name="Grass">
  <components>
    <component type="TransformComponent" />
    <component type="ModelScatterComponent" spacing="0.6" seed="3" minScale="0.7" maxScale="1.2" maxTurn="180">
      <models>
        <item model="assets/models/guide_plant.glb" />
      </models>
      <area x="5" y="4" />
    </component>
  </components>
</node>
```

One candidate grows in every square of side `spacing` of the `area`, which lies flat: its `y` is the depth, along Z. Each copy gets its own size and turn from the `seed`, so the same file always gives the same field.

## Add the wind

The wind is a component of its own, `WindComponent`, on a node that needs no place. A scene has one wind: the first enabled and shown one counts. In the editor, press **Add Node** in the hierarchy, then **Add Component** in the inspector and pick `WindComponent`. The script does the same through the control API:

<!-- source: docs/guide/scripts/vegetation.py -->
```python
session.call("scene_add_node", {"name": "Wind"})
session.call("scene_add_component", {"node": "Wind", "type": "WindComponent"})
session.call("scene_set", {"node": "Wind", "component": "WindComponent", "path": "yawDegrees", "value": 20})
```

Its fields:

- `yawDegrees` is where it blows: 0 toward +X, a positive angle turns toward -Z.
- `strength` is how hard. 0 stops it.
- `gusts`, 0 to 1, is how much of the strength the gusts add and take away. `gustSize` is the distance from one gust to the next, and `gustSpeed` how fast they travel downwind.
- `swayFrequency` is how many times a second each plant swings on its own.

The wind runs on the app's time: Play moves it and a pause holds it. In the editor the wind stands until Play: the plants keep one pose while you edit. A test that steps the app by hand therefore gets the same picture on every run.

## Bend and light through the leaves

The wind moves nothing until a field says how much it gives way:

<!-- source: docs/guide/scripts/vegetation.py -->
```python
session.call("scene_set", {"node": "Grass", "component": "ModelScatterComponent", "path": "bend", "value": 0.15})
session.call("scene_set", {"node": "Grass", "component": "ModelScatterComponent", "path": "translucency", "value": 0.6})
```

In the editor, select `Grass` and open its `ModelScatterComponent`: `bend` and `translucency` are the last of its fields.

- `bend`, 0 to 1, is how far the top of a plant leans in a wind of strength 1, as a share of its height. At 0.15 a plant one metre high leans about 15 centimetres. Gusts and the swing add to that and take from it.
- `translucency`, 0 to 1, is how much of the sun passes through the leaves, so that the side turned away from it is lit from behind. It goes to the parts that are double-sided or cut out: the stalk stays opaque. A lamp does not shine through.

The sun of the example stands behind the plants, so you see the difference: set `translucency` to 0 and the leaves go dark.

## Stones stand still

`bend` and `translucency` belong to a whole field. What must not bend, such as rocks, goes into a field of its own and keeps both at 0, which is the default:

<!-- source: docs/guide/examples/vegetation/config/SceneConfig.xml -->
```xml
<node name="Rocks">
  <components>
    <component type="TransformComponent" y="0.15" />
    <component type="ModelScatterComponent">
      <models>
        <item model="assets/models/demo_crystal.glb" />
      </models>
...
    </component>
  </components>
</node>
```

## Far away

A plant that covers a few pixels does not need all its leaves. Three settings cut that work. All of them change over a fine pattern of pixels: for a moment some pixels show the old look and the rest the new one, so nothing pops.

**Levels of detail in the model.** A `.glb` can carry coarser copies of a node with the glTF extension `MSFT_lod`. `MSFT_screencoverage`, in the node's `extras`, says at which size each takes over: the share of the picture's height that the model covers. Each copy of a field picks its level by its own size on screen. A model on a node of its own changes levels the same way. The engine does not make the coarse levels for you, and the plant of this page has none.

**The flat picture.** Below the size `flatSize`, a copy is drawn as two crossed flat cards with a picture of the model on them. The engine takes the picture itself, from two sides, the first time the field is drawn. At 0.05, the default, a copy lower than a twentieth of the picture's height is flat. 0 turns it off. With a flat picture the coarsest level lasts down to `flatSize`, whatever the last value of `MSFT_screencoverage` says.

**The draw distance.** `drawDistance` is in metres from the camera. Near it the copies fade out, and none is drawn past it. 0, the default, is no limit.

<!-- source: docs/guide/scripts/vegetation.py -->
```python
session.call("scene_set", {"node": "Grass", "component": "ModelScatterComponent", "path": "flatSize", "value": 0.08})
session.call("scene_set", {"node": "Grass", "component": "ModelScatterComponent", "path": "drawDistance", "value": 40})
```

Both can be changed while the app runs. The example is too small to show them: its whole field stands a few metres from the camera. Set `flatSize` to 1 to see the flat plants up close, and `drawDistance` to 6 to see the far half of the field go.

What does not change this way:

- A model on a node of its own has no flat picture and no draw distance.
- A model renderer whose material has a shader of its own switches from one level to the next at once.
- The flat picture holds the colour of the model and no light: it is lit as two upright planes, not as every leaf.

## When it does not look right

- **Nothing moves.** The scene needs a `WindComponent` with a `strength` above 0, and the field a `bend` above 0.
- **Only the top of a plant moves, or nothing of it.** The origin of the model is above its foot.
- **The leaves are whole rectangles.** The alpha mode of their material is not Mask.
- **A leaf is gone when seen from one side.** Its material is not double-sided.
- **Far leaves look thinner.** The smaller copies of a picture that are used far away average its alpha, so less of it passes the cutoff. A higher `flatSize` hands those plants to the flat picture sooner, which keeps more of them.
- **Plants turn flat too near the camera.** Lower `flatSize`.
- **Far plants are gone.** They are past `drawDistance`. Or `flatSize` is 0 and the last value of `MSFT_screencoverage` is above 0, which fades the model to nothing.
- **A far plant seen from above is a cross.** The flat picture stands on two upright planes. For a camera that looks straight down, set `flatSize` to 0.
- **A field never turns flat.** A model with no height or no width has no flat picture. The log says why.
- **Nothing is drawn at all.** A run without a window draws no 3D.

The contracts behind this page are in `src/Modules/BECore/Scene/Spatial/CLAUDE.md` and in the part on wind of `.claude/rules/rendering-module.md`.
