# Decals

You will lay a mark on a floor or a wall of a 3D scene, say what takes it, order two marks that overlap, and keep a mark from smearing or from being drawn far away. A decal is what you use for road markings, cracks, stains, posters and signs: a picture that lies **on** what is there and is lit like it.

You need the build from [Run the demo](run-the-demo.md), a 3D scene (a camera and something to mark), and a GPU window: 3D is drawn only by the Vulkan, the SDL GPU, the WebGPU and the WebGL renderers.

## See them in the demo

<!-- command -->
```bash
cmake --build --preset macos-debug --target BagiDemo
build/macos-debug/bin/BagiDemo --terrain
```

The scene has a road across two tiles of land. On the road are a crossing, three arrows, cracks and patches of oil. On the ground are more stains and a round sticker. The balls lie on the sticker and stay clean, since they take no decal. All of them are nodes below the node `Decals`. Their pictures are written by `tools/demo/assets/make_decals.py`.

## Add one

A decal is a node with a `TransformComponent` and a `DecalComponent`. This is the crossing of the demo:

<!-- source: tools/demo/config/SceneConfig.xml -->
```xml
<node name="Crossing">
  <components>
    <component type="TransformComponent" x="-2" y="3.65" z="-0.81">
      <rotation x="0" y="-0.192" z="0" w="0.9814" />
    </component>
    <component type="DecalComponent">
      <size x="2.4" y="0.8" z="3.2" />
      <material materialPath="assets/decals/paint.material.xml" texturePath="assets/decals/crossing.png" />
    </component>
  </components>
</node>
```

The component is a **box** about the node. Whatever surface lies inside the box gets the picture:

- `size` `x` and `z` are how wide and how long the mark is. `size` `y` is how far the box reaches, half above the node and half below.
- The picture is thrown along the box's own **-Y**, downward. So a node with no turn marks a floor, and the picture lies on it as it would on a `Plane` of the same size.
- Put the node **on** the surface. A box that does not reach the surface draws nothing.

For a wall, turn the node so that its +Y points out of the wall. In the inspector, a `rotation` of 90 degrees about X marks a wall that faces +Z.

The picture is named as a mesh renderer names one: a sprite of the Sprite Library (`spriteId`) or an image file (`texturePath`), with a `tint`. The alpha of the picture is the shape of the mark. Many decals of one picture or one material file are drawn together, so reuse them.

## What takes a decal

Meshes, models and terrain take decals. Each has a field **Receive Decals** (`receiveDecals`), on by default. Switch it off for what must stay clean: a character who walks over the mark, water, a ball.

The copies of a `ModelScatterComponent` start with it **off**, so that a mark on the ground does not paint the grass beside it.

A see-through surface and a particle never take a decal, with the field on or off.

## Two that overlap

`order` says which lies on top: the higher number wins. Give two decals that overlap different numbers. Between two of the same number the engine chooses, to draw fewer times.

## Fade by angle

A box does not only reach the floor: it may reach the side of a step or a post too, and there the picture would smear into stripes. So the mark fades as the surface turns away from the box's +Y. It is whole up to `angleFadeStart` (60 degrees) and gone from `angleFadeEnd` (80 degrees).

## Fade by distance

`drawDistance` is how far from the camera the mark is drawn, in metres; 0, the default, is no limit. Over the last `fadeRange` metres before it the mark fades out, so it does not pop. Set a distance on small marks: a crack that is a few pixels wide is not worth drawing.

## Dirt, cracks and light

A material file (`materialPath`) gives a decal more than a picture: a normal map, roughness and metal, and the **blend**.

- `Alpha`, the default, lays the picture over the surface and lights it: paint, a poster, a road marking.
- `Multiply` darkens what is under it and adds no light of its own, so the surface keeps its shading: dirt, a crack, a burn.
- `Add` brightens what is under it, with no light: a glow.

The cracks of the demo are one file, which every crack of the scene names:

<!-- source: tools/demo/assets/decals/crack.material.xml -->
```xml
<Material blend="Multiply">
  <parameters>
    <item name="roughnessFactor" x="0.9"/>
  </parameters>
  <textures>
    <item name="baseColor" texturePath="assets/decals/crack.png"/>
  </textures>
</Material>
```

A shader of the material's own is not used: a decal is always drawn as the lit surface. What a decal does not read either is the material's emission, occlusion and translucency.

## What to expect

- Under a lit decal a smooth mesh can show its **facets**: the direction of the surface is taken from the depth of the picture, not from the mesh. The surface's own normal map is not under the decal either.
- A thing that **moves** slides under a decal that stands still. Switch `receiveDecals` off for it.
- A decal is not picked by a click in the editor, and the editor draws no box for it. Select it in the hierarchy.
- A scene with decals and nothing that takes them shows nothing of them.
