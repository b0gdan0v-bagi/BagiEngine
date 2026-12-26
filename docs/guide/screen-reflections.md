# Reflections: wet roads and polished floors

You will turn on screen-space reflections in a 3D scene, make a surface smooth enough to reflect, tune the reflection and know what it cannot show. Without them a smooth surface reflects only the sky: a lamp beside a wet road leaves no streak in it.

You need a 3D scene with a camera, and a GPU window: 3D is drawn only by the Vulkan, the SDL GPU, the WebGPU and the WebGL renderers.

## Turn them on

The setting is on the camera. Select the node with the `Camera3DComponent` and set two fields in the inspector:

- **Tonemap** (`tonemap`): anything but `None`. The reflections are taken from the picture before the tonemap, and with `None` there is no such picture.
- **Screen Reflection Strength** (`screenReflectionStrength`): 1 shows the whole reflection, 0.5 half of it, 0 is off, which is the default.

In the scene file the same camera looks like this:

<!-- illustration: a camera with the reflections on, to be typed into a scene of your own -->
```xml
<component type="Camera3DComponent" tonemap="Aces" screenReflectionStrength="1" />
```

Off, they cost nothing: nothing is made for them and nothing more is drawn.

## Make a surface reflect

A surface reflects by its **roughness** alone. There is no switch per object. It reflects when all of this is true:

- it is a mesh or a model, not terrain;
- it is opaque, not see-through;
- it is drawn with the engine's surface material, not with a shader of its own;
- it does not move its vertices by a skeleton;
- it is smoother than `screenReflectionMaxRoughness` (0.4).

The roughness of a material is 1 unless the material says otherwise, so nothing reflects by accident. Set `roughnessFactor` in a material file, or give the material a metallic-roughness map: its green channel is the roughness, so one road can hold mirror puddles and matte asphalt.

A metal tints what it reflects with its colour. A surface that is not a metal, such as water or lacquer, reflects little when you look straight at it and much when you look along it. So look at a wet road from low down.

## Tune it

| Field | What it does |
|-------|--------------|
| `screenReflectionStrength` | how much of the reflection replaces the sky, 0 to 1 |
| `screenReflectionMaxRoughness` | a rougher surface shows the sky alone; a little below it the reflection fades out |
| `screenReflectionMaxDistance` | how far along the reflected direction the engine looks, in world units |
| `screenReflectionThickness` | how thick things are taken to be, in world units |

The camera sees only the front of a thing, so the engine has to guess what is behind it. That guess is `screenReflectionThickness`. Raise it when a reflection of a thick thing has holes. Lower it when a thin thing drags a smear behind it.

A rougher surface blurs what it reflects, and so does a longer way to the thing. So a post is sharp where it stands on the floor and a far lamp spreads.

## Quality levels

The reflections are for strong devices. The quality levels `low` and `medium` turn them off, and Android, iOS and the web start at `medium`:

<!-- source: config/RenderQualityConfig.xml -->
```xml
<medium shadowCascades="2" shadowDistance="60" shadowResolution="1024" bloomLevels="4" renderScale="0.8" anisotropy="4" ambientOcclusionQuality="Low" screenReflections="false" />
```

An app that wants them there ships its own `config/RenderQualityConfig.xml` without that attribute. See [Where the data lives](where-the-data-lives.md) for how an app's file takes the place of the engine's.

## What it costs

The reflective surfaces are drawn a second time, and each of their pixels walks along its reflected direction on screen. So the price grows with the part of the picture that reflects: a small polished vase is cheap, a mirror floor over the whole screen is not. Besides that there are a few passes over the whole picture that blur it for the rough surfaces, and the memory for a picture and a half more.

## What it cannot show

The engine knows only what the camera sees. So:

- What is off screen, behind the camera or hidden behind a nearer thing is not reflected. The surface shows the sky there, and the reflection fades toward the edges of the screen instead of ending in a line.
- The underside of a thing that the camera sees from above is not there to reflect.
- See-through things and particles are not in the reflections. They lie over them.
- Terrain, skinned characters, instance fields (grass, rocks) and materials with their own shader are seen **in** reflections, and show none themselves.
- On a rough surface the inside of a reflection blurs, but its outline stays sharp.
- A very thin thing, far along the surface, may be reflected in bands.
- A [decal](decals.md) on a reflective surface does not change what the surface reflects: paint on a puddle is as shiny as the puddle.
- With temporal anti-aliasing, the reflection of a moving thing may trail a little.
